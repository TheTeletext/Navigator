/*
 * suite_tls.h - the universal secure module: a TLS client on the Windows
 * Schannel (SSPI), with the trust decision left to the caller.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 *
 * Navigator 2.1 (2026-11-30, docs/2026-11-30_NAVIGATOR_21_GEMINI_SECURE_PHASE2.md;
 * the boundary and API are the Phase 1 report's s4.3).
 *
 * WHAT IT DOES. A byte stream over TLS 1.2 or TLS 1.3: DNS + TCP connect
 * (timeout, cancel), the Schannel handshake with SNI, record encryption and
 * decryption (buffering extra and incomplete records, TLS 1.3 post-handshake
 * messages), and close_notify in both directions. In-box Windows only
 * (secur32 + crypt32): no vendored crypto.
 *
 * WHAT IT DOES NOT DO: decide trust. The credentials ask Schannel for
 * MANUAL validation, so Schannel never accepts or refuses a certificate on
 * its own. After the handshake the module gathers the facts about the
 * server's certificate (suite_tls_peer) and calls the caller's verify
 * callback, which says ACCEPT or REJECT. On REJECT the connection is closed
 * before a single application byte is written, so a request (a Gemini URL
 * with a search query, say) never reaches a server the caller did not trust.
 * Each protocol brings its own policy: Gemini a TOFU pin store
 * (gemini_tofu.c), the Web later a CA chain (suite_tls_policy_ca).
 *
 * END OF DATA. suite_tls_read returns 0 ONLY when the server sent TLS
 * close_notify. A TCP close without it is SUITE_TLS_E_TRUNCATED, so a
 * protocol whose body has no length (Gemini) can tell a complete body from
 * a cut one.
 *
 * THREADS. Blocking, one connection per handle, used from a worker thread.
 * suite_tls_abort may be called from any thread (the Stop button): it shuts
 * the socket down so a blocked call returns SUITE_TLS_E_CANCELLED; the
 * worker still calls suite_tls_close.
 *
 * Not used by the updater (WinHTTP, its own pin) and not, in 2.1, by Retro
 * Web (libwww's SSL directory would become a shim over suite_tls_attach).
 * Client certificates (Gemini 6x) are not provided.
 */
#ifndef SUITE_TLS_H
#define SUITE_TLS_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <windows.h>
#include <wincrypt.h>       /* PCCERT_CONTEXT (identities, 2.1) */
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct suite_tls suite_tls;

/* Results (0 or a positive byte count is success). */
#define SUITE_TLS_OK            0
#define SUITE_TLS_E_DNS        (-1)   /* the name did not resolve          */
#define SUITE_TLS_E_CONNECT    (-2)   /* no TCP connection                  */
#define SUITE_TLS_E_TIMEOUT    (-3)   /* connect or read took too long      */
#define SUITE_TLS_E_HANDSHAKE  (-4)   /* TLS could not be set up            */
#define SUITE_TLS_E_REJECTED   (-5)   /* the verify callback said REJECT    */
#define SUITE_TLS_E_IO         (-6)   /* send/recv/decrypt failed           */
#define SUITE_TLS_E_TRUNCATED  (-7)   /* TCP closed without close_notify    */
#define SUITE_TLS_E_CANCELLED  (-8)   /* cancel flag or suite_tls_abort     */
#define SUITE_TLS_E_SYSTEM     (-9)   /* Schannel credentials unavailable   */

/* The time check of the presented certificate itself. */
#define SUITE_TLS_TIME_OK          0
#define SUITE_TLS_TIME_NOT_YET     (-1)
#define SUITE_TLS_TIME_EXPIRED     1

/* What a policy is shown about the server (filled after the handshake). */
typedef struct {
    char        host[256];
    int         port;
    const BYTE *cert_der;          /* the leaf certificate, DER          */
    DWORD       cert_len;
    BYTE        spki_sha256[32];   /* SHA-256 of SubjectPublicKeyInfo     */
    BYTE        cert_sha256[32];   /* SHA-256 of the whole certificate    */
    FILETIME    not_before, not_after;  /* UTC                           */
    int         time_status;       /* SUITE_TLS_TIME_*, against now       */
    BOOL        name_ok;           /* the certificate's names cover host  */
    BOOL        self_signed;       /* issuer == subject, own signature    */
    DWORD       chain_status;      /* CERT_TRUST_* error bits of the chain */
    DWORD       ca_status;         /* CERT_CHAIN_POLICY_SSL, nothing ignored:
                                      0 = a trusted CA chain with the right
                                      name and dates; else CERT_E_*       */
    char        subject[256];      /* for dialogs                        */
    char        issuer[256];
    char        protocol[16];      /* "TLS 1.2" or "TLS 1.3"             */
    char        cipher[64];        /* the cipher suite's name, if known  */
} suite_tls_peer;

typedef enum { SUITE_TLS_ACCEPT = 0, SUITE_TLS_REJECT = 1 } suite_tls_verdict;

/* The trust decision. why (may be NULL) receives a one-line reason for a
 * REJECT, in the caller's words; it is returned through err. */
typedef suite_tls_verdict (*suite_tls_verify_fn)(const suite_tls_peer *peer,
                                                 void *ctx,
                                                 char *why, size_t why_cap);

/* A built-in policy: a trusted CA chain, the right name, valid dates. For
 * the Web (later); not used by Gemini. */
suite_tls_verdict suite_tls_policy_ca(const suite_tls_peer *peer, void *ctx,
                                      char *why, size_t why_cap);

/* Connect, handshake, verify. On success *out is a live connection whose
 * peer has been accepted. err (may be NULL) gets a one-line reason on
 * failure. cancel (may be NULL) is polled; set it non-zero to give up. */
int  suite_tls_connect(const char *host, int port, DWORD timeout_ms,
                       suite_tls_verify_fn verify, void *verify_ctx,
                       volatile LONG *cancel, suite_tls **out,
                       char *err, size_t err_cap);

/* Navigator 2.1 (identities): the same with options. client_cert (may be
 * NULL) is presented when the server asks for one; the caller keeps it
 * alive for the connection. tls13_only switches TLS 1.2 off. With a client
 * certificate the verify callback runs as soon as the server's certificate
 * is known, BEFORE the client's certificate is sent, so a refused server
 * never receives it (the trusted-server invariant). */
typedef struct {
    PCCERT_CONTEXT client_cert;
    int            tls13_only;
    /* TLS 1.2 only: Schannel cannot show the server's certificate before
     * the client certificate is sent, so by default an identity connection
     * that negotiates TLS 1.2 stops before sending it. A caller that has
     * just verified the server in a separate handshake and has the user's
     * consent sets this to send it anyway. */
    int            allow_tls12_unchecked;
} suite_tls_options;
int  suite_tls_connect_ex(const char *host, int port, DWORD timeout_ms,
                          suite_tls_verify_fn verify, void *verify_ctx,
                          volatile LONG *cancel, const suite_tls_options *opt,
                          suite_tls **out, char *err, size_t err_cap);

/* The same on a TCP socket the caller already connected (the later libwww
 * shim). On failure the socket is NOT closed. */
int  suite_tls_attach(SOCKET s, const char *host, int port, DWORD timeout_ms,
                      suite_tls_verify_fn verify, void *verify_ctx,
                      volatile LONG *cancel, suite_tls **out,
                      char *err, size_t err_cap);

int  suite_tls_write_all(suite_tls *t, const void *buf, int len);
/* > 0 bytes; 0 = close_notify received (a complete end); < 0 SUITE_TLS_E_*. */
int  suite_tls_read(suite_tls *t, void *buf, int cap);
/* Any thread: unblock and fail the connection's pending and later calls. */
void suite_tls_abort(suite_tls *t);
/* Send close_notify (if still open), close the socket, free. NULL is fine. */
void suite_tls_close(suite_tls *t);
const suite_tls_peer *suite_tls_peer_info(const suite_tls *t);

/* Helpers for policies and dialogs. */
void suite_tls_hex(const BYTE *b, int n, char *out, size_t cap);  /* lower-case hex */
void suite_tls_filetime_iso(const FILETIME *ft, char *out, size_t cap); /* 2126-10-07T23:03:34Z */
const char *suite_tls_strerror(int code);

#ifdef __cplusplus
}
#endif
#endif /* SUITE_TLS_H */
