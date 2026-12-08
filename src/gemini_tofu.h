/*
 * gemini_tofu.h - the Gemini tab's certificate trust: Trust On First Use.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 *
 * Navigator 2.1 (2026-11-30). The publisher's rules (P-1,
 * docs/2026-11-30_NAVIGATOR_21_GEMINI_SECURE_PHASE2.md s1), checked in this
 * order:
 *   1. the certificate's names must cover the host        else REFUSE (name)
 *   2. the certificate itself must be in date             else REFUSE (expired /
 *                                                               not yet valid)
 *   3. host:port has no pin                               -> ACCEPT, pin it (first use)
 *   4. the pin's key = the presented key                  -> ACCEPT (known)
 *   5. a different key, the pinned certificate still valid-> REFUSE (changed), no
 *                                                             "continue anyway"
 *   6. a different key, the pinned certificate expired    -> ACCEPT, re-pin, and the
 *                                                             tab says so on the
 *                                                             status line
 * The pin is the SHA-256 of the SubjectPublicKeyInfo (so a certificate
 * re-issued on the same key still matches) plus the pinned certificate's
 * NotAfter. No CA is required: Geminispace is self-signed (Phase 1 s3.3).
 *
 * gemini.teletext.ca is pre-pinned (a compiled seed, re-probed on the wire
 * 2026-11-30): it is trusted by the product, never "on first use".
 *
 * THE STORE. KNOWNHST.INI beside NAVIGATR.INI (the folder suite_config
 * resolves, so NAV_CONFIG_INI moves it for the gates), UTF-16 with the
 * profile API, one section per host:port:
 *     [gemini.teletext.ca:1965]
 *     Key=<64 hex>
 *     Expires=2126-10-07T23:03:34Z
 *     FirstSeen=2026-11-30T18:06:00Z
 */
#ifndef GEMINI_TOFU_H
#define GEMINI_TOFU_H

#include "suite_tls.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    TOFU_NONE = 0,
    TOFU_SEED,            /* matched the built-in pin (gemini.teletext.ca)   */
    TOFU_KNOWN,           /* matched a stored pin                           */
    TOFU_FIRST,           /* no pin: accepted and pinned now                */
    TOFU_REPINNED,        /* new key after the pinned certificate expired   */
    TOFU_REFUSE_NAME,     /* the certificate is for another name            */
    TOFU_REFUSE_EXPIRED,  /* the certificate has expired                    */
    TOFU_REFUSE_NOTYET,   /* the certificate is not yet valid               */
    TOFU_REFUSE_CHANGED   /* a different key while the pin is still valid   */
} gemini_tofu_outcome;

/* What the tab shows afterwards (Page Info, the status line, dialogs). */
typedef struct {
    gemini_tofu_outcome outcome;
    char key_hex[65];        /* the presented key                          */
    char pinned_key_hex[65]; /* the pin it was compared with ("" if none)  */
    char pinned_since[32];   /* FirstSeen of the pin, or "built in"        */
    char pinned_expires[32]; /* the pin's Expires                          */
} gemini_tofu_info;

/* The suite_tls verify callback. ctx: a gemini_tofu_info * (or NULL). */
suite_tls_verdict gemini_tofu_policy(const suite_tls_peer *peer, void *ctx,
                                     char *why, size_t why_cap);

/* Look a pin up without connecting. 1 found (fills info's pinned_* and
 * outcome TOFU_SEED or TOFU_KNOWN), 0 none. */
int  gemini_tofu_lookup(const char *host, int port, gemini_tofu_info *info);

/* Remove a stored pin (the built-in seed cannot be removed). 1 if removed. */
int  gemini_tofu_forget(const char *host, int port);

/* The store's path (for reports and the gates). */
wchar_t *gemini_tofu_store_path(wchar_t *out, size_t cap);

/* Read-only listing for Settings > Gemini... (2026-11-30 restyle, P-3):
 * the built-in seeds first, then every stored pin. Returns how many were
 * written to out (at most max). The rules and the store are unchanged. */
typedef struct {
    char host[256];
    int  port;
    char key_hex[65];
    char expires[32];
    char since[32];      /* FirstSeen, or "built in" */
    int  built_in;       /* a seed: cannot be forgotten */
} gemini_tofu_entry;
int  gemini_tofu_enum(gemini_tofu_entry *out, int max);

/* TRUE for a refusal outcome. */
#define GEMINI_TOFU_REFUSED(o) ((o) >= TOFU_REFUSE_NAME)

#ifdef __cplusplus
}
#endif
#endif /* GEMINI_TOFU_H */
