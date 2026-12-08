/*
 * suite_tls.c - the universal secure module (Schannel TLS client).
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 *
 * See suite_tls.h for the contract. Navigator 2.1, 2026-11-30
 * (docs/2026-11-30_NAVIGATOR_21_GEMINI_SECURE_PHASE2.md).
 *
 * The shape is the standard SSPI client: AcquireCredentialsHandle with
 * SCH_CREDENTIALS (TLS 1.2 and TLS 1.3 only, manual validation, no default
 * client certificate), the InitializeSecurityContext loop, then
 * EncryptMessage / DecryptMessage over a receive buffer that keeps any
 * EXTRA bytes Schannel did not consume. TLS 1.3 servers send messages
 * after the handshake (a NewSessionTicket, a KeyUpdate); Schannel reports
 * them from DecryptMessage as SEC_I_RENEGOTIATE, and they go back through
 * InitializeSecurityContext. SEC_I_CONTEXT_EXPIRED from DecryptMessage is
 * the server's close_notify, the only clean end of data.
 */
#define SECURITY_WIN32
#include "suite_tls.h"

#include <ws2tcpip.h>
#include <security.h>
/* SCH_CREDENTIALS and TLS_PARAMETERS (Windows 10 1809 and later) are
 * declared only under SCHANNEL_USE_BLACKLISTS, which needs UNICODE_STRING
 * from subauth.h first: the same pair Microsoft's own samples use. */
#define SCHANNEL_USE_BLACKLISTS
#include <subauth.h>
#include <schannel.h>
#include <wincrypt.h>

/* The SSL chain-policy check flags (fdwChecks), from wininet.h, defined
 * here so this unit does not pull WinINet in. */
#ifndef SECURITY_FLAG_IGNORE_REVOCATION
#define SECURITY_FLAG_IGNORE_REVOCATION         0x00000080
#endif
#ifndef SECURITY_FLAG_IGNORE_UNKNOWN_CA
#define SECURITY_FLAG_IGNORE_UNKNOWN_CA         0x00000100
#endif
#ifndef SECURITY_FLAG_IGNORE_WRONG_USAGE
#define SECURITY_FLAG_IGNORE_WRONG_USAGE        0x00000200
#endif
#ifndef SECURITY_FLAG_IGNORE_CERT_DATE_INVALID
#define SECURITY_FLAG_IGNORE_CERT_DATE_INVALID  0x00002000
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TLS_IN_CAP   (64 * 1024 + 1024)   /* > the largest TLS record */

struct suite_tls {
    SOCKET         s;
    BOOL           own_socket;          /* close it in suite_tls_close   */
    /* Navigator 2.1 identities (docs/2026-11-30_NAVIGATOR_21_GEMINI_CLIENTCERT_PHASE2.md):
     * an optional client certificate, TLS 1.3 only, and the early trust
     * check that keeps the certificate from a server not yet accepted. */
    PCCERT_CONTEXT client_cert;         /* the identity                        */
    PCCERT_CONTEXT creds_cert;          /* what the credentials hold            */
    BOOL           tls13_only;
    BOOL           allow_tls12_unchecked; /* see early_check                    */
    unsigned char *hs_raw;              /* every byte received during the handshake */
    int            hs_len;              /* (identity connections only)          */
    PCCERT_CONTEXT pending_cert;        /* a certificate for gather_peer to use */
    BYTE           early_sha[32];       /* the certificate the early check saw  */
    suite_tls_verify_fn verify;
    void          *verify_ctx;
    BOOL           peer_checked;        /* the verify callback accepted   */
    char           host[256];
    int            port;
    char           why[512];
    CredHandle     cred;
    CtxtHandle     ctx;
    BOOL           have_cred, have_ctx;
    SecPkgContext_StreamSizes sizes;
    char          *in;                   /* received, not yet decrypted  */
    int            in_len;
    char          *plain;                /* decrypted, not yet returned  */
    int            plain_off, plain_len, plain_cap;
    volatile LONG *cancel;
    volatile LONG  aborted;
    BOOL           got_close;            /* close_notify received        */
    BOOL           sent_close;
    DWORD          timeout_ms;
    PCCERT_CONTEXT cert;
    suite_tls_peer peer;
};

static void set_err(char *err, size_t cap, const char *fmt, const char *a)
{
    if (err && cap) _snprintf(err, cap - 1, fmt, a ? a : ""), err[cap - 1] = 0;
}

const char *suite_tls_strerror(int code)
{
    switch (code) {
    case SUITE_TLS_OK:          return "OK";
    case SUITE_TLS_E_DNS:       return "the server's name could not be found";
    case SUITE_TLS_E_CONNECT:   return "no connection could be made";
    case SUITE_TLS_E_TIMEOUT:   return "the server did not answer in time";
    case SUITE_TLS_E_HANDSHAKE: return "a secure connection could not be set up";
    case SUITE_TLS_E_REJECTED:  return "the server's certificate was refused";
    case SUITE_TLS_E_IO:        return "the connection failed";
    case SUITE_TLS_E_TRUNCATED: return "the connection was cut before the end";
    case SUITE_TLS_E_CANCELLED: return "stopped";
    case SUITE_TLS_E_SYSTEM:    return "Windows secure connections are unavailable";
    }
    return "unknown error";
}

void suite_tls_hex(const BYTE *b, int n, char *out, size_t cap)
{
    static const char hx[] = "0123456789abcdef";
    size_t o = 0;
    int i;
    for (i = 0; i < n && o + 2 < cap; i++) {
        out[o++] = hx[b[i] >> 4];
        out[o++] = hx[b[i] & 15];
    }
    if (cap) out[o < cap ? o : cap - 1] = 0;
}

void suite_tls_filetime_iso(const FILETIME *ft, char *out, size_t cap)
{
    SYSTEMTIME st;
    if (!FileTimeToSystemTime(ft, &st)) { if (cap) out[0] = 0; return; }
    _snprintf(out, cap - 1, "%04u-%02u-%02uT%02u:%02u:%02uZ",
              st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    out[cap - 1] = 0;
}

static BOOL cancelled(suite_tls *t)
{
    return t->aborted || (t->cancel && *t->cancel);
}

/* ------------------------------------------------------------------ */
/* Socket I/O with the timeout and the cancel flag.                    */
/* ------------------------------------------------------------------ */

/* Wait until s is readable (or writable). 1 ready, 0 timeout, -1 cancel. */
static int wait_sock(suite_tls *t, BOOL for_write)
{
    DWORD waited = 0;
    while (waited < t->timeout_ms) {
        fd_set fs, fx; struct timeval tv; int r;
        if (cancelled(t)) return -1;
        FD_ZERO(&fs); FD_SET(t->s, &fs);
        /* Windows reports a FAILED non-blocking connect in the exception
         * set, not the write set: without it a refused connection would
         * wait out the whole timeout. The caller reads SO_ERROR. */
        FD_ZERO(&fx); FD_SET(t->s, &fx);
        tv.tv_sec = 0; tv.tv_usec = 200 * 1000;
        r = select(0, for_write ? NULL : &fs, for_write ? &fs : NULL, for_write ? &fx : NULL, &tv);
        if (r > 0) return 1;
        if (r < 0) return cancelled(t) ? -1 : 1;   /* let recv report it */
        waited += 200;
    }
    return 0;
}

static int send_all(suite_tls *t, const char *p, int n)
{
    while (n > 0) {
        int w = wait_sock(t, TRUE), k;
        if (w < 0) return SUITE_TLS_E_CANCELLED;
        if (w == 0) return SUITE_TLS_E_TIMEOUT;
        k = send(t->s, p, n, 0);
        if (k == SOCKET_ERROR) {
            if (WSAGetLastError() == WSAEWOULDBLOCK) continue;
            return cancelled(t) ? SUITE_TLS_E_CANCELLED : SUITE_TLS_E_IO;
        }
        p += k; n -= k;
    }
    return SUITE_TLS_OK;
}

/* Append received bytes to t->in. > 0 got bytes, 0 TCP EOF, < 0 error. */
static int recv_more(suite_tls *t)
{
    int w, k;
    if (t->in_len >= TLS_IN_CAP) return SUITE_TLS_E_IO;
    w = wait_sock(t, FALSE);
    if (w < 0) return SUITE_TLS_E_CANCELLED;
    if (w == 0) return SUITE_TLS_E_TIMEOUT;
    k = recv(t->s, t->in + t->in_len, TLS_IN_CAP - t->in_len, 0);
    if (k == SOCKET_ERROR) {
        if (WSAGetLastError() == WSAEWOULDBLOCK) return recv_more(t);
        return cancelled(t) ? SUITE_TLS_E_CANCELLED : SUITE_TLS_E_IO;
    }
    if (k == 0 && cancelled(t)) return SUITE_TLS_E_CANCELLED;
    if (k > 0 && t->hs_raw && t->hs_len + k <= TLS_IN_CAP) {
        memcpy(t->hs_raw + t->hs_len, t->in + t->in_len, k);
        t->hs_len += k;
    }
    t->in_len += k;
    return k;
}

static int tcp_connect(suite_tls *t, const char *host, int port, char *err, size_t cap)
{
    struct addrinfo hints, *res = NULL, *ai;
    char ports[16];
    int rc = SUITE_TLS_E_CONNECT;

    ZeroMemory(&hints, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    _snprintf(ports, sizeof ports, "%d", port); ports[sizeof ports - 1] = 0;
    if (getaddrinfo(host, ports, &hints, &res) != 0 || !res) {
        set_err(err, cap, "The name %s could not be found.", host);
        return SUITE_TLS_E_DNS;
    }
    for (ai = res; ai; ai = ai->ai_next) {
        u_long nb = 1;
        int r;
        t->s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (t->s == INVALID_SOCKET) continue;
        ioctlsocket(t->s, FIONBIO, &nb);
        r = connect(t->s, ai->ai_addr, (int)ai->ai_addrlen);
        if (r == 0 || WSAGetLastError() == WSAEWOULDBLOCK) {
            int w = wait_sock(t, TRUE);
            if (w > 0) {
                int soerr = 0, len = sizeof soerr;
                getsockopt(t->s, SOL_SOCKET, SO_ERROR, (char *)&soerr, &len);
                if (soerr == 0) { rc = SUITE_TLS_OK; break; }
            } else if (w < 0) {
                rc = SUITE_TLS_E_CANCELLED;
                closesocket(t->s); t->s = INVALID_SOCKET;
                break;
            } else {
                rc = SUITE_TLS_E_TIMEOUT;
            }
        }
        closesocket(t->s); t->s = INVALID_SOCKET;
    }
    freeaddrinfo(res);
    if (rc == SUITE_TLS_E_TIMEOUT)
        set_err(err, cap, "%s did not answer in time.", host);
    else if (rc == SUITE_TLS_E_CONNECT)
        set_err(err, cap, "No connection could be made to %s.", host);
    return rc;
}

/* ------------------------------------------------------------------ */
/* The handshake.                                                      */
/* ------------------------------------------------------------------ */

static const DWORD ISC_FLAGS =
    ISC_REQ_SEQUENCE_DETECT | ISC_REQ_REPLAY_DETECT | ISC_REQ_CONFIDENTIALITY |
    ISC_REQ_EXTENDED_ERROR | ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_STREAM |
    ISC_REQ_MANUAL_CRED_VALIDATION | ISC_REQ_USE_SUPPLIED_CREDS;

static int acquire_creds(suite_tls *t)
{
    SCH_CREDENTIALS sc;
    TLS_PARAMETERS tp;
    TimeStamp exp;
    SECURITY_STATUS ss;

    ZeroMemory(&sc, sizeof sc);
    ZeroMemory(&tp, sizeof tp);
    /* Everything below TLS 1.2 is switched off; Schannel offers the
     * system's TLS 1.2 and TLS 1.3. */
    tp.grbitDisabledProtocols = SP_PROT_SSL2_CLIENT | SP_PROT_SSL3_CLIENT |
                                SP_PROT_TLS1_0_CLIENT | SP_PROT_TLS1_1_CLIENT;
    /* An identity connection is TLS 1.3 only unless the caller allowed
     * TLS 1.2: in TLS 1.2 a client certificate crosses the network
     * unencrypted. */
    if (t->tls13_only) tp.grbitDisabledProtocols |= SP_PROT_TLS1_2_CLIENT;
    sc.dwVersion = SCH_CREDENTIALS_VERSION;
    sc.dwFlags = SCH_CRED_MANUAL_CRED_VALIDATION | SCH_CRED_NO_DEFAULT_CREDS |
                 SCH_USE_STRONG_CRYPTO;
    sc.cTlsParameters = 1;
    sc.pTlsParameters = &tp;
    /* The client certificate, when the caller supplied one (its context
     * carries CERT_KEY_PROV_INFO: the persisted key Schannel signs with).
     * SCH_CRED_NO_DEFAULT_CREDS stays: Schannel never picks one itself. */
    if (t->creds_cert) {
        sc.cCreds = 1;
        sc.paCred = &t->creds_cert;
    }
    ss = AcquireCredentialsHandleW(NULL, (SEC_WCHAR *)UNISP_NAME_W,
                                   SECPKG_CRED_OUTBOUND, NULL, &sc, NULL, NULL,
                                   &t->cred, &exp);
    if (ss != SEC_E_OK) return SUITE_TLS_E_SYSTEM;
    t->have_cred = TRUE;
    return SUITE_TLS_OK;
}

/* Send an output token Schannel allocated, then free it. */
static int send_token(suite_tls *t, SecBuffer *b)
{
    int rc = SUITE_TLS_OK;
    if (b->pvBuffer && b->cbBuffer)
        rc = send_all(t, (const char *)b->pvBuffer, (int)b->cbBuffer);
    if (b->pvBuffer) FreeContextBuffer(b->pvBuffer);
    b->pvBuffer = NULL; b->cbBuffer = 0;
    return rc;
}

static int early_check(suite_tls *t);

/* The InitializeSecurityContext loop. On entry t->in may hold bytes
 * already received (a post-handshake message); renegotiating = TRUE then. */
static int handshake_loop(suite_tls *t, const wchar_t *whost, BOOL renegotiating)
{
    BOOL first = !renegotiating;
    for (;;) {
        SecBuffer ib[2], ob[1];
        SecBufferDesc ibd, obd;
        DWORD attrs = 0;
        SECURITY_STATUS ss;
        int rc;

        if (!first && t->in_len == 0) {
            rc = recv_more(t);
            if (rc == 0) return SUITE_TLS_E_HANDSHAKE;
            if (rc < 0) return rc;
        }
        ib[0].BufferType = SECBUFFER_TOKEN; ib[0].pvBuffer = t->in; ib[0].cbBuffer = (ULONG)t->in_len;
        ib[1].BufferType = SECBUFFER_EMPTY; ib[1].pvBuffer = NULL;  ib[1].cbBuffer = 0;
        ibd.ulVersion = SECBUFFER_VERSION; ibd.cBuffers = 2; ibd.pBuffers = ib;
        ob[0].BufferType = SECBUFFER_TOKEN; ob[0].pvBuffer = NULL;  ob[0].cbBuffer = 0;
        obd.ulVersion = SECBUFFER_VERSION; obd.cBuffers = 1; obd.pBuffers = ob;

        ss = InitializeSecurityContextW(&t->cred,
                                        first ? NULL : &t->ctx,
                                        (SEC_WCHAR *)whost, ISC_FLAGS, 0, 0,
                                        first ? NULL : &ibd, 0,
                                        first ? &t->ctx : NULL,
                                        &obd, &attrs, NULL);
        if (first) t->have_ctx = TRUE;
        first = FALSE;


        if (ss == SEC_E_INCOMPLETE_MESSAGE) {
            if (ob[0].pvBuffer) FreeContextBuffer(ob[0].pvBuffer);
            rc = recv_more(t);
            if (rc == 0) return SUITE_TLS_E_HANDSHAKE;
            if (rc < 0) return rc;
            continue;
        }
        /* The trusted-server invariant (identities). A client sends its
         * certificate only AFTER the server's certificate has arrived, and
         * Schannel hands that flight back here as an output token. So, on a
         * connection that carries a client certificate, the trust check runs
         * as soon as the server's certificate is known and BEFORE any token
         * is sent: a refused server never receives the identity. */
        if (t->creds_cert && !t->peer_checked && !FAILED(ss) && ob[0].pvBuffer && ob[0].cbBuffer &&
            t->in_len > 0) {                     /* a reply to the server's flight, not the ClientHello */
            int vr = early_check(t);
            if (vr != SUITE_TLS_OK) {
                FreeContextBuffer(ob[0].pvBuffer);
                return vr;
            }
        }
        if (ss == SEC_E_OK || ss == SEC_I_CONTINUE_NEEDED ||
            ss == SEC_I_INCOMPLETE_CREDENTIALS ||
            (FAILED(ss) && (attrs & ISC_RET_EXTENDED_ERROR))) {
            rc = send_token(t, &ob[0]);          /* also an alert on failure */
            if (rc != SUITE_TLS_OK) return rc;
        } else if (ob[0].pvBuffer) {
            FreeContextBuffer(ob[0].pvBuffer);
        }
        if (FAILED(ss)) return SUITE_TLS_E_HANDSHAKE;

        /* Keep what Schannel did not consume. */
        if (ib[1].BufferType == SECBUFFER_EXTRA && ib[1].cbBuffer > 0) {
            memmove(t->in, t->in + (t->in_len - (int)ib[1].cbBuffer), ib[1].cbBuffer);
            t->in_len = (int)ib[1].cbBuffer;
        } else if (ss != SEC_E_INCOMPLETE_MESSAGE) {
            t->in_len = 0;
        }
        if (ss == SEC_E_OK) return SUITE_TLS_OK;
        /* SEC_I_CONTINUE_NEEDED, SEC_I_INCOMPLETE_CREDENTIALS (a server
         * asking for a client certificate: we offer none and go on). */
    }
}

/* ------------------------------------------------------------------ */
/* The certificate facts.                                              */
/* ------------------------------------------------------------------ */

static void sha256_of(const BYTE *p, DWORD n, BYTE out[32])
{
    DWORD len = 32;
    if (!CryptHashCertificate2(L"SHA256", 0, NULL, p, n, out, &len))
        ZeroMemory(out, 32);
}

static DWORD ssl_policy(PCCERT_CHAIN_CONTEXT chain, const wchar_t *whost, DWORD ignore)
{
    SSL_EXTRA_CERT_CHAIN_POLICY_PARA ssl;
    CERT_CHAIN_POLICY_PARA para;
    CERT_CHAIN_POLICY_STATUS st;
    ZeroMemory(&ssl, sizeof ssl);
    ssl.cbSize = sizeof ssl;
    ssl.dwAuthType = AUTHTYPE_SERVER;
    ssl.fdwChecks = ignore;
    ssl.pwszServerName = (WCHAR *)whost;
    ZeroMemory(&para, sizeof para);
    para.cbSize = sizeof para;
    para.pvExtraPolicyPara = &ssl;
    ZeroMemory(&st, sizeof st);
    st.cbSize = sizeof st;
    if (!CertVerifyCertificateChainPolicy(CERT_CHAIN_POLICY_SSL, chain, &para, &st))
        return (DWORD)CERT_E_CHAINING;
    return st.dwError;
}

static void gather_peer(suite_tls *t, const char *host, int port, const wchar_t *whost)
{
    suite_tls_peer *p = &t->peer;
    PCCERT_CONTEXT c = NULL;
    SecPkgContext_ConnectionInfo ci;
    SecPkgContext_CipherInfo cph;

    if (t->cert) { CertFreeCertificateContext(t->cert); t->cert = NULL; }   /* a second gathering */
    lstrcpynA(p->host, host, sizeof p->host);
    p->port = port;
    p->time_status = SUITE_TLS_TIME_EXPIRED;
    p->ca_status = (DWORD)CERT_E_UNTRUSTEDROOT;

    if (QueryContextAttributesW(&t->ctx, SECPKG_ATTR_CONNECTION_INFO, &ci) == SEC_E_OK) {
        if (ci.dwProtocol & SP_PROT_TLS1_3_CLIENT)      lstrcpyA(p->protocol, "TLS 1.3");
        else if (ci.dwProtocol & SP_PROT_TLS1_2_CLIENT) lstrcpyA(p->protocol, "TLS 1.2");
        else                                            lstrcpyA(p->protocol, "TLS");
    }
    ZeroMemory(&cph, sizeof cph);
    cph.dwVersion = SECPKGCONTEXT_CIPHERINFO_V1;
    if (QueryContextAttributesW(&t->ctx, SECPKG_ATTR_CIPHER_INFO, &cph) == SEC_E_OK)
        WideCharToMultiByte(CP_ACP, 0, cph.szCipherSuite, -1, p->cipher, sizeof p->cipher, NULL, NULL);

    if (t->pending_cert) { c = t->pending_cert; t->pending_cert = NULL; }
    else if (QueryContextAttributesW(&t->ctx, SECPKG_ATTR_REMOTE_CERT_CONTEXT, &c) != SEC_E_OK || !c)
        return;
    t->cert = c;
    p->cert_der = c->pbCertEncoded;
    p->cert_len = c->cbCertEncoded;
    sha256_of(c->pbCertEncoded, c->cbCertEncoded, p->cert_sha256);
    {   /* the SubjectPublicKeyInfo, DER-encoded again (DER is canonical) */
        BYTE *der = NULL; DWORD n = 0;
        if (CryptEncodeObjectEx(X509_ASN_ENCODING, X509_PUBLIC_KEY_INFO,
                                &c->pCertInfo->SubjectPublicKeyInfo,
                                CRYPT_ENCODE_ALLOC_FLAG, NULL, &der, &n) && der) {
            sha256_of(der, n, p->spki_sha256);
            LocalFree(der);
        }
    }
    p->not_before = c->pCertInfo->NotBefore;
    p->not_after  = c->pCertInfo->NotAfter;
    {
        LONG v = CertVerifyTimeValidity(NULL, c->pCertInfo);
        p->time_status = v < 0 ? SUITE_TLS_TIME_NOT_YET : v > 0 ? SUITE_TLS_TIME_EXPIRED : SUITE_TLS_TIME_OK;
    }
    CertNameToStrA(X509_ASN_ENCODING, &c->pCertInfo->Subject, CERT_X500_NAME_STR,
                   p->subject, sizeof p->subject);
    CertNameToStrA(X509_ASN_ENCODING, &c->pCertInfo->Issuer, CERT_X500_NAME_STR,
                   p->issuer, sizeof p->issuer);
    p->self_signed =
        CertCompareCertificateName(X509_ASN_ENCODING, &c->pCertInfo->Issuer, &c->pCertInfo->Subject) &&
        CryptVerifyCertificateSignatureEx(0, X509_ASN_ENCODING,
                                          CRYPT_VERIFY_CERT_SIGN_SUBJECT_CERT, (void *)c,
                                          CRYPT_VERIFY_CERT_SIGN_ISSUER_CERT, (void *)c, 0, NULL);
    {
        /* The chain is built from the local stores only (no network
         * fetch while a page waits). The name check alone: the SSL
         * policy with an unknown CA, bad dates and revocation ignored
         * (CertVerifyCertificateChainPolicy matches wildcards and SANs
         * as Windows' own browsers do). The CA verdict: nothing ignored. */
        CERT_CHAIN_PARA cp;
        PCCERT_CHAIN_CONTEXT chain = NULL;
        ZeroMemory(&cp, sizeof cp);
        cp.cbSize = sizeof cp;
        if (CertGetCertificateChain(NULL, c, NULL, c->hCertStore, &cp,
                                    CERT_CHAIN_CACHE_ONLY_URL_RETRIEVAL, NULL, &chain) && chain) {
            DWORD nm;
            p->chain_status = chain->TrustStatus.dwErrorStatus;
            nm = ssl_policy(chain, whost,
                            SECURITY_FLAG_IGNORE_UNKNOWN_CA | SECURITY_FLAG_IGNORE_CERT_DATE_INVALID |
                            SECURITY_FLAG_IGNORE_REVOCATION | SECURITY_FLAG_IGNORE_WRONG_USAGE);
            p->name_ok = (nm != (DWORD)CERT_E_CN_NO_MATCH);
            p->ca_status = ssl_policy(chain, whost, 0);
            CertFreeCertificateChain(chain);
        }
    }
}

suite_tls_verdict suite_tls_policy_ca(const suite_tls_peer *peer, void *ctx,
                                      char *why, size_t cap)
{
    (void)ctx;
    if (peer->ca_status == 0 && peer->time_status == SUITE_TLS_TIME_OK && peer->name_ok)
        return SUITE_TLS_ACCEPT;
    set_err(why, cap, "The certificate presented by %s is not valid for this site.", peer->host);
    return SUITE_TLS_REJECT;
}

/* ------------------------------------------------------------------ */
/* Setup and teardown.                                                 */
/* ------------------------------------------------------------------ */

/* The early trust check (see handshake_loop): if the server's certificate
 * is known yet, gather the facts and ask the verify callback. Returns
 * SUITE_TLS_OK to go on (accepted, or not known yet: then the pending token
 * cannot hold a client certificate), SUITE_TLS_E_REJECTED to stop. */
/* TLS 1.2 sends the server's hello and certificate UNENCRYPTED. From the
 * handshake bytes received so far: 1 = TLS 1.2 and *out is the server's
 * leaf certificate; -1 = TLS 1.2 but no certificate could be read; 0 = not
 * TLS 1.2 (TLS 1.3) or no ServerHello yet. */
static int raw_tls12_server_cert(const unsigned char *b, int n, PCCERT_CONTEXT *out)
{
    unsigned char *hs;
    int pos = 0, hl = 0, p = 0, tls12 = -1;
    *out = NULL;
    if (n <= 0) return 0;
    hs = (unsigned char *)malloc(n);
    if (!hs) return -1;
    while (pos + 5 <= n) {                           /* records: type, version, length */
        int type = b[pos], len = (b[pos + 3] << 8) | b[pos + 4];
        if (pos + 5 + len > n || type == 20) break;   /* ChangeCipherSpec: encrypted after */
        if (type == 22) { memcpy(hs + hl, b + pos + 5, len); hl += len; }
        pos += 5 + len;
    }
    while (p + 4 <= hl) {                            /* handshake messages */
        int mt = hs[p], ml = (hs[p + 1] << 16) | (hs[p + 2] << 8) | hs[p + 3];
        const unsigned char *m = hs + p + 4;
        if (p + 4 + ml > hl) break;
        if (mt == 2 && ml >= 38) {                    /* ServerHello */
            int q = 2 + 32, sl;
            tls12 = (m[0] == 3 && m[1] == 3);
            sl = m[q];
            q += 1 + sl + 2 + 1;
            if (q + 2 <= ml) {
                int end = q + 2 + ((m[q] << 8) | m[q + 1]);
                q += 2;
                while (q + 4 <= end && q + 4 <= ml) {
                    int et = (m[q] << 8) | m[q + 1], el = (m[q + 2] << 8) | m[q + 3];
                    if (et == 0x002b && el >= 2 && q + 6 <= ml && m[q + 4] == 3 && m[q + 5] == 4) tls12 = 0;
                    q += 4 + el;
                }
            }
            if (tls12 == 0) { free(hs); return 0; }   /* TLS 1.3 */
        }
        if (mt == 11 && tls12 == 1) {                 /* Certificate */
            if (ml >= 6) {
                int cl = (m[3] << 16) | (m[4] << 8) | m[5];
                if (6 + cl <= ml) *out = CertCreateCertificateContext(X509_ASN_ENCODING, m + 6, cl);
            }
            free(hs);
            return *out ? 1 : -1;
        }
        p += 4 + ml;
    }
    free(hs);
    return tls12 == 1 ? -1 : 0;
}

static int early_check(suite_tls *t)
{
    PCCERT_CONTEXT rc = NULL;
    wchar_t whost[256];
    MultiByteToWideChar(CP_UTF8, 0, t->host, -1, whost, 256);
    whost[255] = 0;
    if (QueryContextAttributesW(&t->ctx, SECPKG_ATTR_REMOTE_CERT_CONTEXT, &rc) != SEC_E_OK || !rc) {
        /* Schannel does not show it yet. In TLS 1.2 it shows the server's
         * certificate only AFTER building the client's flight with the
         * client certificate in it (Phase 2 step 1: a refused TLS 1.2 server
         * received it). But in TLS 1.2 the server's certificate came in the
         * clear, so it is read from the handshake bytes and checked here. In
         * TLS 1.3 an unknown certificate means the pending token is a second
         * ClientHello (HelloRetryRequest), which carries no certificate. */
        PCCERT_CONTEXT pc = NULL;
        int r = raw_tls12_server_cert(t->hs_raw, t->hs_len, &pc);
        if (r == 0) return SUITE_TLS_OK;
        if (r < 0) {
            if (t->allow_tls12_unchecked) return SUITE_TLS_OK;
            lstrcpynA(t->why, "The identity was not sent: the server's certificate could not be checked first.", sizeof t->why);
            return SUITE_TLS_E_REJECTED;
        }
        t->pending_cert = pc;                          /* gather_peer takes it */
    } else {
        CertFreeCertificateContext(rc);
    }
    gather_peer(t, t->host, t->port, whost);
    if (!t->cert) return SUITE_TLS_E_REJECTED;
    if (t->verify) {
        t->why[0] = 0;
        if (t->verify(&t->peer, t->verify_ctx, t->why, sizeof t->why) != SUITE_TLS_ACCEPT)
            return SUITE_TLS_E_REJECTED;
    }
    memcpy(t->early_sha, t->peer.cert_sha256, 32);
    t->peer_checked = TRUE;
    return SUITE_TLS_OK;
}

static suite_tls *tls_new(DWORD timeout_ms, volatile LONG *cancel)
{
    suite_tls *t = (suite_tls *)calloc(1, sizeof *t);
    if (!t) return NULL;
    t->s = INVALID_SOCKET;
    t->in = (char *)malloc(TLS_IN_CAP);
    t->plain_cap = TLS_IN_CAP;
    t->plain = (char *)malloc(t->plain_cap);
    t->cancel = cancel;
    t->timeout_ms = timeout_ms ? timeout_ms : 20000;
    if (!t->in || !t->plain) { free(t->in); free(t->plain); free(t); return NULL; }
    return t;
}

static int tls_start(suite_tls *t, const char *host, int port,
                     suite_tls_verify_fn verify, void *vctx,
                     char *err, size_t cap)
{
    wchar_t whost[256];
    int rc;

    MultiByteToWideChar(CP_UTF8, 0, host, -1, whost, 256);
    whost[255] = 0;
    lstrcpynA(t->host, host, sizeof t->host);
    t->port = port;
    t->verify = verify;
    t->verify_ctx = vctx;
    rc = acquire_creds(t);
    if (rc != SUITE_TLS_OK) { set_err(err, cap, "Windows secure connections are unavailable.%s", ""); return rc; }
    rc = handshake_loop(t, whost, FALSE);
    if (rc != SUITE_TLS_OK) {
        if (rc == SUITE_TLS_E_REJECTED)        /* the early check refused the server */
            set_err(err, cap, "%s", t->why[0] ? t->why : "The server's certificate was refused.");
        else if (rc == SUITE_TLS_E_HANDSHAKE)
            set_err(err, cap, "A secure connection to %s could not be set up.", host);
        else if (rc == SUITE_TLS_E_TIMEOUT)
            set_err(err, cap, "%s did not answer in time.", host);
        else if (rc == SUITE_TLS_E_CANCELLED)
            set_err(err, cap, "Stopped.%s", "");
        else
            set_err(err, cap, "The connection to %s failed.", host);
        return rc;
    }
    QueryContextAttributesW(&t->ctx, SECPKG_ATTR_STREAM_SIZES, &t->sizes);
    gather_peer(t, host, port, whost);
    if (!t->cert) {
        set_err(err, cap, "%s presented no certificate.", host);
        return SUITE_TLS_E_REJECTED;
    }
    free(t->hs_raw);                           /* the handshake is over */
    t->hs_raw = NULL;
    t->hs_len = 0;
    if (t->peer_checked && memcmp(t->early_sha, t->peer.cert_sha256, 32) != 0) {
        set_err(err, cap, "The certificate of %s changed during the handshake.", host);
        return SUITE_TLS_E_REJECTED;
    }
    if (verify && !t->peer_checked) {        /* (already accepted by the early check) */
        char why[512];
        why[0] = 0;
        if (verify(&t->peer, vctx, why, sizeof why) != SUITE_TLS_ACCEPT) {
            if (why[0]) set_err(err, cap, "%s", why);
            else set_err(err, cap, "The certificate of %s was refused.", host);
            return SUITE_TLS_E_REJECTED;
        }
    }
    return SUITE_TLS_OK;
}

static void tls_free(suite_tls *t)
{
    if (!t) return;
    if (t->cert) CertFreeCertificateContext(t->cert);
    if (t->pending_cert) CertFreeCertificateContext(t->pending_cert);
    free(t->hs_raw);
    if (t->have_ctx) DeleteSecurityContext(&t->ctx);
    if (t->have_cred) FreeCredentialsHandle(&t->cred);
    if (t->own_socket && t->s != INVALID_SOCKET) closesocket(t->s);
    free(t->in);
    free(t->plain);
    free(t);
}

int suite_tls_connect(const char *host, int port, DWORD timeout_ms,
                      suite_tls_verify_fn verify, void *verify_ctx,
                      volatile LONG *cancel, suite_tls **out,
                      char *err, size_t err_cap)
{
    return suite_tls_connect_ex(host, port, timeout_ms, verify, verify_ctx, cancel, NULL,
                                out, err, err_cap);
}

int suite_tls_connect_ex(const char *host, int port, DWORD timeout_ms,
                         suite_tls_verify_fn verify, void *verify_ctx,
                         volatile LONG *cancel, const suite_tls_options *opt,
                         suite_tls **out, char *err, size_t err_cap)
{
    suite_tls *t;
    int rc;
    *out = NULL;
    if (err && err_cap) err[0] = 0;
    t = tls_new(timeout_ms, cancel);
    if (!t) return SUITE_TLS_E_SYSTEM;
    t->own_socket = TRUE;
    if (opt) {
        t->client_cert = opt->client_cert;
        t->creds_cert = opt->client_cert;
        t->tls13_only = opt->tls13_only;
        t->allow_tls12_unchecked = opt->allow_tls12_unchecked;
        if (t->client_cert) t->hs_raw = (unsigned char *)malloc(TLS_IN_CAP);
    }
    rc = tcp_connect(t, host, port, err, err_cap);
    if (rc == SUITE_TLS_OK)
        rc = tls_start(t, host, port, verify, verify_ctx, err, err_cap);
    if (rc != SUITE_TLS_OK) { tls_free(t); return rc; }
    *out = t;
    return SUITE_TLS_OK;
}

int suite_tls_attach(SOCKET s, const char *host, int port, DWORD timeout_ms,
                     suite_tls_verify_fn verify, void *verify_ctx,
                     volatile LONG *cancel, suite_tls **out,
                     char *err, size_t err_cap)
{
    suite_tls *t;
    int rc;
    u_long nb = 1;
    *out = NULL;
    t = tls_new(timeout_ms, cancel);
    if (!t) return SUITE_TLS_E_SYSTEM;
    t->s = s;
    t->own_socket = FALSE;
    ioctlsocket(s, FIONBIO, &nb);
    rc = tls_start(t, host, port, verify, verify_ctx, err, err_cap);
    if (rc != SUITE_TLS_OK) { tls_free(t); return rc; }
    t->own_socket = TRUE;   /* from now on the connection owns the socket */
    *out = t;
    return SUITE_TLS_OK;
}

const suite_tls_peer *suite_tls_peer_info(const suite_tls *t)
{
    return t ? &t->peer : NULL;
}

/* ------------------------------------------------------------------ */
/* Records.                                                            */
/* ------------------------------------------------------------------ */

int suite_tls_write_all(suite_tls *t, const void *buf, int len)
{
    const char *p = (const char *)buf;
    char *rec;
    int max;
    if (!t || cancelled(t)) return SUITE_TLS_E_CANCELLED;
    max = (int)t->sizes.cbMaximumMessage;
    rec = (char *)malloc(t->sizes.cbHeader + t->sizes.cbMaximumMessage + t->sizes.cbTrailer);
    if (!rec) return SUITE_TLS_E_IO;
    while (len > 0) {
        int n = len < max ? len : max, rc;
        SecBuffer b[4];
        SecBufferDesc bd;
        memcpy(rec + t->sizes.cbHeader, p, n);
        b[0].BufferType = SECBUFFER_STREAM_HEADER;  b[0].pvBuffer = rec; b[0].cbBuffer = t->sizes.cbHeader;
        b[1].BufferType = SECBUFFER_DATA;           b[1].pvBuffer = rec + t->sizes.cbHeader; b[1].cbBuffer = (ULONG)n;
        b[2].BufferType = SECBUFFER_STREAM_TRAILER; b[2].pvBuffer = rec + t->sizes.cbHeader + n; b[2].cbBuffer = t->sizes.cbTrailer;
        b[3].BufferType = SECBUFFER_EMPTY;          b[3].pvBuffer = NULL; b[3].cbBuffer = 0;
        bd.ulVersion = SECBUFFER_VERSION; bd.cBuffers = 4; bd.pBuffers = b;
        if (EncryptMessage(&t->ctx, 0, &bd, 0) != SEC_E_OK) { free(rec); return SUITE_TLS_E_IO; }
        rc = send_all(t, rec, (int)(b[0].cbBuffer + b[1].cbBuffer + b[2].cbBuffer));
        if (rc != SUITE_TLS_OK) { free(rec); return rc; }
        p += n; len -= n;
    }
    free(rec);
    return SUITE_TLS_OK;
}

int suite_tls_read(suite_tls *t, void *buf, int cap)
{
    if (!t) return SUITE_TLS_E_IO;
    for (;;) {
        SecBuffer b[4];
        SecBufferDesc bd;
        SECURITY_STATUS ss;
        int i, rc;
        SecBuffer *data = NULL, *extra = NULL;

        if (t->plain_len > 0) {
            int n = t->plain_len < cap ? t->plain_len : cap;
            memcpy(buf, t->plain + t->plain_off, n);
            t->plain_off += n; t->plain_len -= n;
            return n;
        }
        if (t->got_close) return 0;
        if (cancelled(t)) return SUITE_TLS_E_CANCELLED;

        if (t->in_len == 0) {
            rc = recv_more(t);
            if (rc == 0) return SUITE_TLS_E_TRUNCATED;   /* TCP EOF, no close_notify */
            if (rc < 0) return rc;
        }
        b[0].BufferType = SECBUFFER_DATA;  b[0].pvBuffer = t->in; b[0].cbBuffer = (ULONG)t->in_len;
        b[1].BufferType = SECBUFFER_EMPTY; b[1].pvBuffer = NULL; b[1].cbBuffer = 0;
        b[2].BufferType = SECBUFFER_EMPTY; b[2].pvBuffer = NULL; b[2].cbBuffer = 0;
        b[3].BufferType = SECBUFFER_EMPTY; b[3].pvBuffer = NULL; b[3].cbBuffer = 0;
        bd.ulVersion = SECBUFFER_VERSION; bd.cBuffers = 4; bd.pBuffers = b;
        ss = DecryptMessage(&t->ctx, &bd, 0, NULL);

        if (ss == SEC_E_INCOMPLETE_MESSAGE) {
            rc = recv_more(t);
            if (rc == 0) return SUITE_TLS_E_TRUNCATED;
            if (rc < 0) return rc;
            continue;
        }
        if (ss != SEC_E_OK && ss != SEC_I_RENEGOTIATE && ss != SEC_I_CONTEXT_EXPIRED)
            return SUITE_TLS_E_IO;

        for (i = 1; i < 4; i++) {
            if (b[i].BufferType == SECBUFFER_DATA && !data)   data = &b[i];
            if (b[i].BufferType == SECBUFFER_EXTRA && !extra) extra = &b[i];
        }
        /* The plaintext lies inside t->in: copy it out before the extra
         * bytes move to the front. */
        t->plain_off = 0; t->plain_len = 0;
        if (data && data->cbBuffer) {
            memcpy(t->plain, data->pvBuffer, data->cbBuffer);
            t->plain_len = (int)data->cbBuffer;
        }
        if (extra && extra->cbBuffer) {
            memmove(t->in, t->in + (t->in_len - (int)extra->cbBuffer), extra->cbBuffer);
            t->in_len = (int)extra->cbBuffer;
        } else {
            t->in_len = 0;
        }

        if (ss == SEC_I_CONTEXT_EXPIRED) {
            t->got_close = TRUE;                  /* the server's close_notify */
            continue;                             /* hand out any plaintext first */
        }
        if (ss == SEC_I_RENEGOTIATE) {
            /* A TLS 1.3 post-handshake message (NewSessionTicket, KeyUpdate):
             * the bytes Schannel handed back go through the handshake call. */
            wchar_t whost[256];
            MultiByteToWideChar(CP_UTF8, 0, t->peer.host, -1, whost, 256);
            whost[255] = 0;
            rc = handshake_loop(t, whost, TRUE);
            if (rc != SUITE_TLS_OK) return rc;
        }
    }
}

void suite_tls_abort(suite_tls *t)
{
    if (!t) return;
    InterlockedExchange(&t->aborted, 1);
    if (t->s != INVALID_SOCKET) shutdown(t->s, SD_BOTH);
}

void suite_tls_close(suite_tls *t)
{
    if (!t) return;
    if (t->have_ctx && !t->aborted && !t->sent_close && t->s != INVALID_SOCKET) {
        /* close_notify, best effort */
        DWORD type = SCHANNEL_SHUTDOWN, attrs = 0;
        SecBuffer b; SecBufferDesc bd;
        b.BufferType = SECBUFFER_TOKEN; b.pvBuffer = &type; b.cbBuffer = sizeof type;
        bd.ulVersion = SECBUFFER_VERSION; bd.cBuffers = 1; bd.pBuffers = &b;
        if (ApplyControlToken(&t->ctx, &bd) == SEC_E_OK) {
            SecBuffer ob; SecBufferDesc obd;
            wchar_t whost[256];
            MultiByteToWideChar(CP_UTF8, 0, t->peer.host, -1, whost, 256);
            whost[255] = 0;
            ob.BufferType = SECBUFFER_TOKEN; ob.pvBuffer = NULL; ob.cbBuffer = 0;
            obd.ulVersion = SECBUFFER_VERSION; obd.cBuffers = 1; obd.pBuffers = &ob;
            InitializeSecurityContextW(&t->cred, &t->ctx, whost, ISC_FLAGS, 0, 0,
                                       NULL, 0, NULL, &obd, &attrs, NULL);
            DWORD saved = t->timeout_ms;
            t->timeout_ms = 1000;
            send_token(t, &ob);
            t->timeout_ms = saved;
        }
        t->sent_close = TRUE;
    }
    tls_free(t);
}
