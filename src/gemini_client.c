/*
 * gemini_client.c - the Gemini protocol over suite_tls. See gemini_client.h.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 */
#include "gemini_client.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void cpy(char *d, const char *s, size_t cap)
{
    size_t n = s ? strlen(s) : 0;
    if (!cap) return;
    if (n >= cap) n = cap - 1;
    if (n) memcpy(d, s, n);
    d[n] = 0;
}

static void lower(char *s) { for (; *s; s++) *s = (char)tolower((unsigned char)*s); }

int gemini_url_parse(const char *s, gemini_url *u)
{
    const char *p, *q, *auth_end, *at;
    size_t n;

    memset(u, 0, sizeof *u);
    if (!s) return 0;
    while (*s == ' ' || *s == '\t') s++;
    /* scheme */
    for (p = s; *p && (isalnum((unsigned char)*p) || *p == '+' || *p == '-' || *p == '.'); p++) {}
    if (*p != ':' || p == s || (size_t)(p - s) >= sizeof u->scheme) return 0;
    memcpy(u->scheme, s, p - s); u->scheme[p - s] = 0; lower(u->scheme);
    p++;
    if (p[0] == '/' && p[1] == '/') {
        u->has_authority = 1;
        p += 2;
        auth_end = p + strcspn(p, "/?#");
        at = NULL;
        for (q = p; q < auth_end; q++) if (*q == '@') at = q;
        if (at) p = at + 1;                       /* userinfo is dropped (never sent) */
        if (*p == '[') {                          /* IPv6 literal */
            q = memchr(p, ']', auth_end - p);
            if (!q) return 0;
            n = q - p + 1;
            q++;
        } else {
            q = p;
            while (q < auth_end && *q != ':') q++;
            n = q - p;
        }
        if (n >= sizeof u->host) return 0;
        memcpy(u->host, p, n); u->host[n] = 0; lower(u->host);
        if (q < auth_end && *q == ':') {
            long v = 0;
            for (q++; q < auth_end; q++) {
                if (!isdigit((unsigned char)*q)) return 0;
                v = v * 10 + (*q - '0');
                if (v > 65535) return 0;
            }
            u->port = (int)v;
        }
        p = auth_end;
    }
    n = strcspn(p, "?#");
    if (n > GEMINI_URL_MAX) return 0;
    memcpy(u->path, p, n); u->path[n] = 0;
    p += n;
    if (*p == '?') {
        p++;
        n = strcspn(p, "#");
        if (n > GEMINI_URL_MAX) return 0;
        memcpy(u->query, p, n); u->query[n] = 0;
        u->has_query = 1;
    }
    if (u->has_authority && !u->path[0]) strcpy(u->path, "/");
    if (!strcmp(u->scheme, "gemini") && u->port == GEMINI_DEFAULT_PORT) u->port = 0;
    return 1;
}

void gemini_url_format(const gemini_url *u, char *out, size_t cap)
{
    char port[16] = "";
    if (u->port) _snprintf(port, sizeof port, ":%d", u->port);
    if (u->has_authority)
        _snprintf(out, cap - 1, "%s://%s%s%s%s%s", u->scheme, u->host, port, u->path,
                  u->has_query ? "?" : "", u->has_query ? u->query : "");
    else
        _snprintf(out, cap - 1, "%s:%s%s%s", u->scheme, u->path,
                  u->has_query ? "?" : "", u->has_query ? u->query : "");
    out[cap - 1] = 0;
}

/* RFC 3986 5.2.4 */
static void remove_dot_segments(char *path)
{
    char *in = path, *out = path;
    char buf[GEMINI_URL_MAX + 1];
    size_t o = 0;
    cpy(buf, path, sizeof buf);
    in = buf;
    while (*in) {
        if (!strncmp(in, "../", 3)) in += 3;
        else if (!strncmp(in, "./", 2)) in += 2;
        else if (!strncmp(in, "/./", 3)) in += 2;
        else if (!strcmp(in, "/.")) { in[1] = 0; }
        else if (!strncmp(in, "/../", 4) || !strcmp(in, "/..")) {
            if (!strcmp(in, "/..")) { in += 2; *in = '/'; } else in += 3;
            while (o > 0 && out[o - 1] != '/') o--;
            if (o > 0) o--;
        }
        else if (!strcmp(in, ".") || !strcmp(in, "..")) in += strlen(in);
        else {
            if (*in == '/') out[o++] = *in++;
            while (*in && *in != '/') out[o++] = *in++;
        }
    }
    out[o] = 0;
}

int gemini_url_resolve(const char *base, const char *ref, char *out, size_t cap)
{
    gemini_url b, r, t;
    const char *frag;
    char refbuf[GEMINI_URL_MAX * 2 + 1];

    if (!ref) return 0;
    cpy(refbuf, ref, sizeof refbuf);
    frag = strchr(refbuf, '#');
    if (frag) refbuf[frag - refbuf] = 0;          /* fragments are never sent */
    if (gemini_url_parse(refbuf, &r)) {            /* absolute: has a scheme */
        if (!strcmp(r.scheme, "gemini") || r.has_authority) remove_dot_segments(r.path);
        if (r.has_authority && !r.path[0]) strcpy(r.path, "/");
        gemini_url_format(&r, out, cap);
        return 1;
    }
    if (!gemini_url_parse(base, &b)) return 0;
    memset(&t, 0, sizeof t);
    strcpy(t.scheme, b.scheme);
    if (refbuf[0] == '/' && refbuf[1] == '/') {    /* network-path reference */
        char tmp[GEMINI_URL_MAX * 2 + 32];
        _snprintf(tmp, sizeof tmp, "%s:%s", b.scheme, refbuf);
        tmp[sizeof tmp - 1] = 0;
        if (!gemini_url_parse(tmp, &t)) return 0;
        remove_dot_segments(t.path);
        gemini_url_format(&t, out, cap);
        return 1;
    }
    t.has_authority = b.has_authority;
    strcpy(t.host, b.host);
    t.port = b.port;
    {
        /* split ref into path and query */
        char rpath[GEMINI_URL_MAX + 1];
        const char *qm = strchr(refbuf, '?');
        size_t pn = qm ? (size_t)(qm - refbuf) : strlen(refbuf);
        if (pn > GEMINI_URL_MAX) return 0;
        memcpy(rpath, refbuf, pn); rpath[pn] = 0;
        if (qm) { cpy(t.query, qm + 1, sizeof t.query); t.has_query = 1; }
        if (!rpath[0]) {
            strcpy(t.path, b.path);
            if (!qm) { strcpy(t.query, b.query); t.has_query = b.has_query; }
        } else if (rpath[0] == '/') {
            cpy(t.path, rpath, sizeof t.path);
            remove_dot_segments(t.path);
        } else {
            /* merge: base path up to its last '/', then the ref */
            char merged[GEMINI_URL_MAX * 2 + 2];
            const char *slash = strrchr(b.path, '/');
            if (b.has_authority && !b.path[0]) _snprintf(merged, sizeof merged, "/%s", rpath);
            else if (slash) _snprintf(merged, sizeof merged, "%.*s%s", (int)(slash - b.path + 1), b.path, rpath);
            else _snprintf(merged, sizeof merged, "%s", rpath);
            merged[sizeof merged - 1] = 0;
            if (strlen(merged) > GEMINI_URL_MAX) return 0;
            strcpy(t.path, merged);
            remove_dot_segments(t.path);
        }
    }
    if (t.has_authority && !t.path[0]) strcpy(t.path, "/");
    gemini_url_format(&t, out, cap);
    return 1;
}

int gemini_url_with_query(const char *url, const char *input, char *out, size_t cap)
{
    gemini_url u;
    char q[GEMINI_URL_MAX * 3 + 1];
    size_t o = 0;
    const unsigned char *p;
    static const char hx[] = "0123456789ABCDEF";
    if (!gemini_url_parse(url, &u)) return 0;
    for (p = (const unsigned char *)input; *p && o + 3 < sizeof q; p++) {
        if (isalnum(*p) || *p == '-' || *p == '.' || *p == '_' || *p == '~') q[o++] = (char)*p;
        else { q[o++] = '%'; q[o++] = hx[*p >> 4]; q[o++] = hx[*p & 15]; }
    }
    q[o] = 0;
    if (o > GEMINI_URL_MAX) return 0;
    strcpy(u.query, q);
    u.has_query = 1;
    gemini_url_format(&u, out, cap);
    return strlen(out) <= GEMINI_URL_MAX;
}

const char *gemini_status_text(int s)
{
    switch (s) {
    case 10: return "Input";
    case 11: return "Sensitive input";
    case 20: return "Success";
    case 30: return "Temporary redirect";
    case 31: return "Permanent redirect";
    case 40: return "Temporary failure";
    case 41: return "Server unavailable";
    case 42: return "CGI error";
    case 43: return "Proxy error";
    case 44: return "Slow down";
    case 50: return "Permanent failure";
    case 51: return "Not found";
    case 52: return "Gone";
    case 53: return "Proxy request refused";
    case 59: return "Bad request";
    case 60: return "Client certificate required";
    case 61: return "Certificate not authorised";
    case 62: return "Certificate not valid";
    }
    switch (s / 10) {
    case 1: return "Input";
    case 2: return "Success";
    case 3: return "Redirect";
    case 4: return "Temporary failure";
    case 5: return "Permanent failure";
    case 6: return "Client certificate required";
    }
    return "Unknown status";
}

void gemini_response_free(gemini_response *r)
{
    if (!r) return;
    free(r->body);
    r->body = NULL;
    r->body_len = 0;
}

/* Parse "text/gemini; charset=utf-8; lang=en" into mime/charset/lang. */
static void parse_mime(gemini_response *r)
{
    const char *p = r->meta;
    size_t n = strcspn(p, ";");
    char tmp[GEMINI_URL_MAX + 1];
    while (n && (p[n - 1] == ' ' || p[n - 1] == '\t')) n--;
    if (n >= sizeof r->mime) n = sizeof r->mime - 1;
    memcpy(r->mime, p, n); r->mime[n] = 0; lower(r->mime);
    if (!r->mime[0]) strcpy(r->mime, "text/gemini");   /* an empty meta means text/gemini */
    cpy(tmp, r->meta, sizeof tmp);
    p = strchr(tmp, ';');
    while (p) {
        char key[32], val[128];
        size_t k;
        p++;
        while (*p == ' ' || *p == '\t') p++;
        k = strcspn(p, "=;");
        if (p[k] != '=') { p = strchr(p, ';'); continue; }
        cpy(key, p, k + 1 < sizeof key ? k + 1 : sizeof key); lower(key);
        p += k + 1;
        if (*p == '"') { p++; k = strcspn(p, "\""); } else k = strcspn(p, "; \t");
        cpy(val, p, k + 1 < sizeof val ? k + 1 : sizeof val);
        if (!strcmp(key, "charset")) { cpy(r->charset, val, sizeof r->charset); lower(r->charset); }
        else if (!strcmp(key, "lang")) cpy(r->lang, val, sizeof r->lang);
        p = strchr(p, ';');
    }
}

/* One request on one connection. 1 = a header was read. */
/* The verify callback of an IDENTITY connection: the ordinary TOFU rules,
 * and on top the server must already be trusted (a stored pin or the seed).
 * A first use or a re-pin is refused here; fetch_once has run a
 * no-identity handshake first for an unpinned host. */
static suite_tls_verdict ident_policy(const suite_tls_peer *p, void *ctx, char *why, size_t cap)
{
    gemini_tofu_info pin, *info = (gemini_tofu_info *)ctx;
    if (!gemini_tofu_lookup(p->host, p->port, &pin)) {
        _snprintf(why, cap - 1, "The identity was not sent: %s is not trusted yet.", p->host);
        why[cap - 1] = 0;
        return SUITE_TLS_REJECT;
    }
    if (gemini_tofu_policy(p, info, why, cap) != SUITE_TLS_ACCEPT) return SUITE_TLS_REJECT;
    if (info->outcome != TOFU_KNOWN && info->outcome != TOFU_SEED) {
        _snprintf(why, cap - 1, "The identity was not sent: the certificate of %s was not the one already trusted.", p->host);
        why[cap - 1] = 0;
        return SUITE_TLS_REJECT;
    }
    return SUITE_TLS_ACCEPT;
}

/* A no-identity handshake: the ordinary TOFU rules (pins a new host).
 * Fills r->tofu / r->err like a fetch; *proto gets the protocol. */
static int plain_handshake(const gemini_url *u, int port, volatile LONG *cancel, gemini_response *r, char *proto, size_t pcap)
{
    suite_tls *t = NULL;
    int rc = suite_tls_connect(u->host, port, 20000, gemini_tofu_policy, &r->tofu, cancel, &t, r->err, sizeof r->err);
    r->tls_rc = rc;
    if (rc != SUITE_TLS_OK) return rc;
    if (proto) cpy(proto, suite_tls_peer_info(t)->protocol, pcap);
    r->peer = *suite_tls_peer_info(t);
    r->peer.cert_der = NULL; r->peer.cert_len = 0;
    r->have_peer = 1;
    suite_tls_close(t);
    return SUITE_TLS_OK;
}

static int fetch_once(const char *url, const gemini_url *u, volatile LONG *cancel, gemini_response *r)
{
    suite_tls *t = NULL;
    char line[GEMINI_URL_MAX + 3];
    char hdr[GEMINI_URL_MAX + 8];
    int rc, hl = 0, port = u->port ? u->port : GEMINI_DEFAULT_PORT;
    gemini_identity id;
    char prefix[GEMINI_URL_MAX + 1];
    PCCERT_CONTEXT cert = NULL;

    gemini_response_free(r);
    r->status = 0; r->meta[0] = 0; r->truncated = 0;
    r->mime[0] = r->charset[0] = r->lang[0] = 0;
    memset(&r->tofu, 0, sizeof r->tofu);
    r->ident_sent = 0; r->ident_id[0] = r->ident_name[0] = r->ident_prefix[0] = 0;
    r->ident_needs_tls12 = 0; r->ident_withheld = 0;
    cpy(r->ident_host, u->host, sizeof r->ident_host);
    r->ident_port = port;

    /* An identity for this exact URL (looked up again on every hop). */
    if (gemini_ident_for(u->host, port, u->path[0] ? u->path : "/", &id, prefix, sizeof prefix)) {
        cpy(r->ident_id, id.id, sizeof r->ident_id);
        cpy(r->ident_name, id.name, sizeof r->ident_name);
        cpy(r->ident_prefix, prefix, sizeof r->ident_prefix);
        cert = gemini_ident_cert(id.id);
        if (!cert) {
            r->ident_withheld = 1;
            _snprintf(r->err, sizeof r->err - 1, "The identity \"%s\" cannot be used: its key is missing from this Windows profile.", id.name);
            return 0;
        }
    }
    if (cert) {
        suite_tls_options opt;
        gemini_tofu_info pin;
        int tls12_ok = gemini_ident_tls12_allowed(u->host, port);
        /* Not yet trusted: a no-identity handshake first (TOFU pins it, or refuses). */
        if (!gemini_tofu_lookup(u->host, port, &pin)) {
            rc = plain_handshake(u, port, cancel, r, NULL, 0);
            if (rc != SUITE_TLS_OK) { CertFreeCertificateContext(cert); r->ident_withheld = 1; return 0; }
        }
        memset(&opt, 0, sizeof opt);
        opt.client_cert = cert;
        opt.tls13_only = !tls12_ok;
        memset(&r->tofu, 0, sizeof r->tofu);
        rc = suite_tls_connect_ex(u->host, port, 20000, ident_policy, &r->tofu, cancel, &opt, &t, r->err, sizeof r->err);
        if (rc == SUITE_TLS_E_HANDSHAKE && !tls12_ok) {
            /* Perhaps a TLS 1.2-only capsule: find out without the identity. */
            char proto[16] = "";
            char keep[512];
            cpy(keep, r->err, sizeof keep);
            if (plain_handshake(u, port, cancel, r, proto, sizeof proto) == SUITE_TLS_OK && !strcmp(proto, "TLS 1.2")) {
                r->ident_needs_tls12 = 1;
                _snprintf(r->err, sizeof r->err - 1, "%s speaks only TLS 1.2, and identities go over TLS 1.3 only. Nothing was sent.", u->host);
                rc = SUITE_TLS_E_HANDSHAKE;
            } else {
                cpy(r->err, keep, sizeof r->err);
            }
        }
        CertFreeCertificateContext(cert);
        if (rc != SUITE_TLS_OK) { r->ident_withheld = 1; r->tls_rc = rc; return 0; }
        r->ident_sent = 1;   /* the handshake carried it when the server asked */
    } else {
        rc = suite_tls_connect(u->host, port, 20000, gemini_tofu_policy, &r->tofu, cancel, &t, r->err, sizeof r->err);
    }
    r->tls_rc = rc;
    if (rc != SUITE_TLS_OK) return 0;
    r->peer = *suite_tls_peer_info(t);
    r->peer.cert_der = NULL; r->peer.cert_len = 0;
    r->have_peer = 1;

    _snprintf(line, sizeof line, "%s\r\n", url);
    line[sizeof line - 1] = 0;
    rc = suite_tls_write_all(t, line, (int)strlen(line));
    if (rc != SUITE_TLS_OK) goto io_fail;

    /* The header: up to CRLF; at most 2 + 1 + 1024 + 2 bytes. Read one
     * byte at a time is fine here (suite_tls buffers the record). */
    for (;;) {
        char c;
        rc = suite_tls_read(t, &c, 1);
        if (rc <= 0) break;
        if (hl < (int)sizeof hdr - 1) hdr[hl++] = c;
        if (hl >= 2 && hdr[hl - 2] == '\r' && hdr[hl - 1] == '\n') break;
        if (hl >= (int)sizeof hdr - 1) { rc = SUITE_TLS_E_IO; break; }
        if (c == '\n') break;                     /* a bare LF: be lenient */
    }
    hdr[hl] = 0;
    while (hl && (hdr[hl - 1] == '\r' || hdr[hl - 1] == '\n')) hdr[--hl] = 0;
    if (hl < 2 || !isdigit((unsigned char)hdr[0]) || !isdigit((unsigned char)hdr[1]) ||
        (hdr[2] && hdr[2] != ' ' && hdr[2] != '\t')) {
        if (rc == SUITE_TLS_E_CANCELLED) { cpy(r->err, "Stopped.", sizeof r->err); goto fail; }
        _snprintf(r->err, sizeof r->err - 1, "%s did not answer with a Gemini response.", u->host);
        goto fail;
    }
    r->status = (hdr[0] - '0') * 10 + (hdr[1] - '0');
    cpy(r->meta, hdr[2] ? hdr + 3 : "", sizeof r->meta);
    if (r->status < 10 || r->status > 69) {
        _snprintf(r->err, sizeof r->err - 1, "%s answered with an invalid status (%02d).", u->host, r->status);
        r->status = 0;
        goto fail;
    }
    if (r->status / 10 == 2) {
        size_t cap = 64 * 1024;
        parse_mime(r);
        r->body = (unsigned char *)malloc(cap + 1);
        if (!r->body) goto fail;
        for (;;) {
            if (r->body_len == cap) {
                unsigned char *nb;
                if (cap >= GEMINI_BODY_MAX) { r->truncated = 1; break; }
                cap *= 2;
                nb = (unsigned char *)realloc(r->body, cap + 1);
                if (!nb) { r->truncated = 1; break; }
                r->body = nb;
            }
            rc = suite_tls_read(t, r->body + r->body_len, (int)(cap - r->body_len));
            if (rc > 0) { r->body_len += rc; continue; }
            if (rc == 0) break;                    /* close_notify: complete */
            if (rc == SUITE_TLS_E_CANCELLED) { r->truncated = 1; cpy(r->err, "Stopped.", sizeof r->err); break; }
            r->truncated = 1;                      /* cut without close_notify, or an error */
            break;
        }
        r->body[r->body_len] = 0;
    }
    suite_tls_close(t);
    return 1;

io_fail:
    _snprintf(r->err, sizeof r->err - 1, "%s", rc == SUITE_TLS_E_CANCELLED ? "Stopped." : "The connection failed.");
fail:
    r->tls_rc = rc;
    suite_tls_close(t);
    return 0;
}

int gemini_fetch(const char *url_in, volatile LONG *cancel, gemini_response *r)
{
    char url[GEMINI_URL_MAX * 2 + 1];
    gemini_url u;
    unsigned char *keep_body = NULL;

    memset(r, 0, sizeof *r);
    (void)keep_body;
    if (!gemini_url_resolve(url_in, url_in, url, sizeof url) || !gemini_url_parse(url, &u)) {
        cpy(r->err, "That is not a valid address.", sizeof r->err);
        return 0;
    }
    for (;;) {
        if (strcmp(u.scheme, "gemini") || !u.host[0]) {
            cpy(r->err, "That is not a gemini:// address.", sizeof r->err);
            return 0;
        }
        gemini_url_format(&u, url, sizeof url);
        if (strlen(url) > GEMINI_URL_MAX) {
            cpy(r->err, "The address is longer than the 1024 bytes Gemini allows.", sizeof r->err);
            return 0;
        }
        cpy(r->url, url, sizeof r->url);
        if (!fetch_once(url, &u, cancel, r)) return 0;
        if (r->status / 10 != 3) return 1;
        /* a redirect */
        {
            char next[GEMINI_URL_MAX * 2 + 1];
            gemini_url nu;
            if (!gemini_url_resolve(url, r->meta, next, sizeof next) || !gemini_url_parse(next, &nu)) {
                _snprintf(r->err, sizeof r->err - 1, "%s redirected to an invalid address.", u.host);
                return 1;
            }
            if (strcmp(nu.scheme, "gemini")) {
                /* Not followed: the tab decides (it may hand it to another tab). */
                cpy(r->redirect_off_scheme, next, sizeof r->redirect_off_scheme);
                return 1;
            }
            if (r->redirects >= GEMINI_MAX_REDIRECTS) {
                cpy(r->err, "Too many redirects (more than 5).", sizeof r->err);
                return 1;
            }
            r->redirects++;
            u = nu;
        }
    }
}
