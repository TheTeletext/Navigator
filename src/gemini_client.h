/*
 * gemini_client.h - the Gemini protocol, no UI: URLs, one request, the
 * response header, redirects. Over suite_tls with the TOFU policy.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 *
 * Navigator 2.1 (2026-11-30, docs/2026-11-30_NAVIGATOR_21_GEMINI_SECURE_PHASE2.md).
 * The specification essentials (Phase 1 report s5.1): the request is the
 * absolute URL + CRLF, at most 1024 bytes, no userinfo, no fragment; the
 * response header is two digits, a space, the meta, CRLF; the body (2x
 * only) runs to TLS close_notify; at most 5 redirects, and the query is
 * not carried to the new location; 1x input, 2x success, 3x redirect,
 * 4x temporary and 5x permanent failure, 6x client certificate.
 *
 * IDENTITIES (2026-11-30, docs/2026-11-30_NAVIGATOR_21_GEMINI_CLIENTCERT_
 * PHASE2.md). Every request, and every redirect hop, looks its URL up in
 * the identity map (gemini_ident_for); an identity found there is sent
 * only under the trusted-server invariant: the server must ALREADY be
 * trusted (a stored pin or the built-in seed). An unpinned host gets a
 * no-identity handshake first (the ordinary TOFU rules, which pin it);
 * then the identity handshake accepts only a KNOWN or SEED outcome, and
 * suite_tls checks that BEFORE the certificate leaves (step 1). Identities
 * go over TLS 1.3 only unless the user allowed TLS 1.2 for that capsule
 * (gemini_ident_tls12_allowed); a TLS 1.2-only capsule comes back with
 * ident_needs_tls12 set and nothing sent.
 */
#ifndef GEMINI_CLIENT_H
#define GEMINI_CLIENT_H

#include "suite_tls.h"
#include "gemini_tofu.h"
#include "gemini_ident.h"

#ifdef __cplusplus
extern "C" {
#endif

#define GEMINI_DEFAULT_PORT   1965
#define GEMINI_URL_MAX        1024
#define GEMINI_MAX_REDIRECTS  5
#define GEMINI_BODY_MAX       (16 * 1024 * 1024)

/* A parsed URL. scheme lower-case; host lower-case; port 0 = the scheme's
 * default; path starts with '/' for hierarchical URLs. */
typedef struct {
    char scheme[16];
    char host[256];
    int  port;
    char path[GEMINI_URL_MAX + 1];
    char query[GEMINI_URL_MAX + 1];   /* without the '?'; has_query tells "" apart */
    int  has_query;
    int  has_authority;
} gemini_url;

int  gemini_url_parse(const char *s, gemini_url *u);              /* 1 ok */
void gemini_url_format(const gemini_url *u, char *out, size_t cap); /* no fragment */
/* Resolve ref against base (RFC 3986 section 5.2). 1 ok. A ref with a
 * scheme is taken as is (normalised). */
int  gemini_url_resolve(const char *base, const char *ref, char *out, size_t cap);
/* The input of a 1x prompt, percent-encoded into url as its query
 * (replacing any query it had). 1 ok, 0 if the result exceeds 1024 bytes. */
int  gemini_url_with_query(const char *url, const char *input_utf8, char *out, size_t cap);

typedef struct {
    int   status;                    /* 10..69; 0 = no response          */
    char  meta[GEMINI_URL_MAX + 1];
    char  url[GEMINI_URL_MAX + 1];   /* the URL that answered (after redirects) */
    char  mime[128];                 /* 2x: the MIME type, lower case    */
    char  charset[64];               /* 2x: the charset parameter, or "" */
    char  lang[64];                  /* 2x: the lang parameter, or ""    */
    unsigned char *body;             /* 2x: malloc'd, NUL-terminated      */
    size_t body_len;
    int   truncated;                 /* the body ended without close_notify */
    int   redirects;                 /* followed                          */
    char  redirect_off_scheme[GEMINI_URL_MAX + 1]; /* a 3x to another scheme: not followed */
    int   tls_rc;                    /* SUITE_TLS_* of the last connection */
    char  err[512];                  /* a one-line reason when status == 0 */
    gemini_tofu_info tofu;           /* the trust decision of the last connection */
    suite_tls_peer   peer;           /* its certificate facts (cert_der not kept) */
    int   have_peer;
    /* identities: what the LAST connection sent */
    int   ident_sent;                /* 1: the identity below went to the server */
    char  ident_id[40];
    char  ident_name[GEMINI_IDENT_NAME_MAX * 4 + 1];
    char  ident_prefix[GEMINI_URL_MAX + 1];   /* the [Use] prefix that chose it */
    char  ident_host[256];           /* host and port it applies to       */
    int   ident_port;
    int   ident_needs_tls12;         /* an identity applies, but the capsule
                                        speaks only TLS 1.2: nothing sent  */
    int   ident_withheld;            /* an identity applies but was not sent
                                        (untrusted server, missing key)    */
} gemini_response;

/* Fetch url, following up to 5 gemini:// redirects. Blocking; cancel is
 * polled (set non-zero to stop within about 200 ms). Returns 1 when a
 * response header was read (any status), 0 on a transport or trust
 * failure (resp->err says why; resp->tofu.outcome is a REFUSE_* outcome
 * for a refused certificate). */
int  gemini_fetch(const char *url, volatile LONG *cancel, gemini_response *resp);
void gemini_response_free(gemini_response *resp);

/* "Not found" etc.: a short plain description of a status code. */
const char *gemini_status_text(int status);

#ifdef __cplusplus
}
#endif
#endif /* GEMINI_CLIENT_H */
