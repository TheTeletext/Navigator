/*
 * gemini_ident.h - Gemini identities (client certificates) for the Gemini
 * tab: create, list, delete, the scope map, and the certificate for
 * suite_tls.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 *
 * Navigator 2.1 (docs/2026-11-30_NAVIGATOR_21_GEMINI_CLIENTCERT_PHASE2.md;
 * the publisher's decisions in its s1). An identity is an ECDSA P-256 key,
 * created NON-EXPORTABLE in the Windows key storage provider (Microsoft
 * Software KSP, the user's profile; never in Navigator's folder), and a
 * self-signed certificate whose Common Name is what the user typed. There
 * is no export and no import: losing the Windows profile loses the
 * identity.
 *
 * THE STORE. GEMIDENT.INI beside NAVIGATR.INI and KNOWNHST.INI (the folder
 * suite_config resolves; NAV_CONFIG_INI moves all three), UTF-16, profile
 * API:
 *     [Store]
 *     Id=<a random GUID, made once>
 *     [Identity:<identity GUID>]
 *     Name=dimitri
 *     Created=2026-12-01T14:02:11Z
 *     Expires=2031-12-01T14:02:11Z
 *     Fingerprint=<SHA-256 of the certificate, hex>
 *     Certificate=<the certificate, base64 DER>
 *     Container=TeletextNavigator-Gemini-<store id>-<identity id>
 *     [Use]
 *     cdg.thegonz.net:1965/=<identity GUID>
 *     [TLS12]
 *     some.host:1965=1
 * The key container carries the store id, so a gate's scratch store makes
 * and deletes only its own keys.
 *
 * SCOPE. [Use] maps host:port + a path prefix to an identity; a request
 * uses the identity of the LONGEST prefix that its path starts with, on
 * the same host and port; no match = no identity.
 */
#ifndef GEMINI_IDENT_H
#define GEMINI_IDENT_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wincrypt.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GEMINI_IDENT_NAME_MAX 64       /* the X.520 limit of a Common Name */

typedef struct {
    char id[40];                       /* the identity's GUID              */
    char name[GEMINI_IDENT_NAME_MAX * 4 + 1];   /* UTF-8                   */
    char created[32];
    char expires[32];
    char fingerprint[65];              /* SHA-256 of the certificate, hex  */
    char container[200];
} gemini_identity;

/* The store's path (for reports and gates). */
wchar_t *gemini_ident_store_path(wchar_t *out, size_t cap);

/* Create: name (UTF-8, 1..64 characters), valid for years (1, 5 or 10).
 * 1 ok (*out filled), 0 with a reason in err. */
int  gemini_ident_create(const char *name, int years, gemini_identity *out, char *err, size_t cap);
/* All identities of this store, oldest first. Returns how many. */
int  gemini_ident_list(gemini_identity *out, int max);
int  gemini_ident_get(const char *id, gemini_identity *out);         /* 1 found */
/* Delete: the key (NCryptDeleteKey), the section, every [Use] line naming it. */
int  gemini_ident_delete(const char *id);
/* Delete every identity of this store (gates' clean-up). Returns how many. */
int  gemini_ident_delete_all(void);
/* The certificate for suite_tls (CERT_KEY_PROV_INFO set); NULL if the
 * identity or its key is missing. Free with CertFreeCertificateContext. */
PCCERT_CONTEXT gemini_ident_cert(const char *id);

/* The identity for a request (host lower-case, port, path without the
 * query). 1 with *out (and the matching prefix in prefix_out, may be NULL),
 * 0 none. */
int  gemini_ident_for(const char *host, int port, const char *path, gemini_identity *out,
                      char *prefix_out, size_t prefix_cap);
/* Activate id for host:port + prefix (replacing whatever had that exact
 * key). */
int  gemini_ident_activate(const char *host, int port, const char *prefix, const char *id);
/* Deactivate whatever identity covers this request (the longest matching
 * line is removed). 1 if a line was removed. */
int  gemini_ident_deactivate_for(const char *host, int port, const char *path);
/* Where an identity is used: "host:port/prefix, ..." (UTF-8). Returns the
 * number of places. */
int  gemini_ident_uses(const char *id, char *out, size_t cap);

/* The ask-once TLS 1.2 consent, per capsule. */
int  gemini_ident_tls12_allowed(const char *host, int port);
void gemini_ident_tls12_allow(const char *host, int port);

#ifdef __cplusplus
}
#endif
#endif /* GEMINI_IDENT_H */
