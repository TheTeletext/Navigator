/*
 * gemini_dump.c - the Gemini tab's headless dump:
 *     TeletextNavigator.exe --gemini-dump <url> <out-file> [width]
 * Fetches <url> exactly as the tab does (suite_tls, the TOFU policy and
 * its KNOWNHST.INI, redirects), parses the body and lays it out at <width>
 * pixels (default 800) with the tab's own fonts, then writes a
 * deterministic text dump: the response, the trust decision, every line
 * with its kind and resolved link target, and every wrapped row. Golden
 * dumps for the probed pages live in the Phase 2 evidence folder.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 */
#include "gemini_client.h"
#include "gemini_view.h"
#include "suite_shell.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *tofu_name(gemini_tofu_outcome o)
{
    static const char *n[] = { "NONE", "SEED (built-in pin)", "KNOWN (stored pin)", "FIRST (pinned now)",
        "REPINNED (the old pin had expired)", "REFUSED: wrong name", "REFUSED: certificate expired",
        "REFUSED: certificate not yet valid", "REFUSED: a different key while the pin is valid" };
    return (o >= TOFU_NONE && o <= TOFU_REFUSE_CHANGED) ? n[o] : "?";
}

static void put_w(FILE *f, const wchar_t *w, int n)
{
    char buf[8192];
    int k = WideCharToMultiByte(CP_UTF8, 0, w, n, buf, sizeof buf - 1, NULL, NULL);
    buf[k > 0 ? k : 0] = 0;
    fputs(buf, f);
}

int gemini_dump_to_file(const char *url, const char *out_path, int width)
{
    gemini_response r;
    FILE *f;
    int ok;
    if (width < 200) width = 800;
    f = fopen(out_path, "wb");
    if (!f) return 2;
    ok = gemini_fetch(url, NULL, &r);
    fprintf(f, "# gemini-dump v1\n# request: %s\n", url);
    if (!ok) {
        fprintf(f, "# result: NO RESPONSE\n# error: %s\n# tls: %d (%s)\n", r.err, r.tls_rc, suite_tls_strerror(r.tls_rc));
        if (r.tofu.outcome) fprintf(f, "# trust: %s\n# presented key: %s\n# pinned key: %s (since %s, expires %s)\n",
                                    tofu_name(r.tofu.outcome), r.tofu.key_hex, r.tofu.pinned_key_hex,
                                    r.tofu.pinned_since, r.tofu.pinned_expires);
        fclose(f);
        gemini_response_free(&r);
        return 1;
    }
    fprintf(f, "# final-url: %s\n# redirects: %d\n", r.url, r.redirects);
    fprintf(f, "# status: %02d %s  (%s)\n", r.status, r.meta, gemini_status_text(r.status));
    if (r.redirect_off_scheme[0]) fprintf(f, "# redirect to another scheme, not followed: %s\n", r.redirect_off_scheme);
    if (r.err[0]) fprintf(f, "# note: %s\n", r.err);
    if (r.have_peer) {
        char nb[32], na[32];
        suite_tls_filetime_iso(&r.peer.not_before, nb, sizeof nb);
        suite_tls_filetime_iso(&r.peer.not_after, na, sizeof na);
        fprintf(f, "# tls: %s %s\n# certificate: %s, issuer %s, %s .. %s%s\n", r.peer.protocol, r.peer.cipher,
                r.peer.subject, r.peer.issuer, nb, na, r.peer.self_signed ? ", self-signed" : "");
        fprintf(f, "# trust: %s\n# key (SPKI SHA-256): %s\n", tofu_name(r.tofu.outcome), r.tofu.key_hex);
    }
    if (r.status / 10 == 2) {
        gemtext_doc doc;
        gemini_view v;
        HDC dc = CreateCompatibleDC(NULL);
        int i, j, is_gem = !strcmp(r.mime, "text/gemini"), is_text = !strncmp(r.mime, "text/", 5);
        fprintf(f, "# body: %u bytes, %s; mime %s, charset %s, lang %s\n", (unsigned)r.body_len,
                r.truncated ? "TRUNCATED (no close_notify)" : "complete (close_notify)",
                r.mime, r.charset[0] ? r.charset : "(default UTF-8)", r.lang[0] ? r.lang : "(none)");
        if (!is_text) {
            fprintf(f, "# not text: the tab offers to save it\n");
        } else {
            gemtext_parse((const char *)r.body, r.body_len, r.charset, !is_gem, &doc);
            gv_init(&v);
            gv_layout(&v, dc, &doc, width);
            fprintf(f, "# lines: %d, links: %d, title: ", doc.n, doc.links);
            if (doc.title) put_w(f, doc.title, (int)wcslen(doc.title));
            fprintf(f, "\n# layout: width %d px, %d rows, document %d x %d px\n", width, v.nrows, v.doc_w, v.doc_h);
            for (i = 0, j = 0; i < doc.n; i++) {
                const gemtext_line *ln = &doc.lines[i];
                fprintf(f, "L%04d %-6s", i + 1, gemtext_kind_name(ln->kind));
                if (ln->kind == GT_LINK) {
                    char abs[GEMINI_URL_MAX * 2 + 1];
                    if (!gemini_url_resolve(r.url, ln->url, abs, sizeof abs)) lstrcpynA(abs, ln->url, sizeof abs);
                    fprintf(f, " -> %s", abs);
                }
                if ((ln->kind == GT_TOGGLE || ln->kind == GT_PRE) && ln->alt) { fputs(" [alt: ", f); put_w(f, ln->alt, (int)wcslen(ln->alt)); fputs("]", f); }
                fputs(" | ", f);
                put_w(f, ln->text, ln->len);
                fputs("\n", f);
                for (; j < v.nrows && v.rows[j].line == i; j++) {
                    const gv_row *rw = &v.rows[j];
                    fprintf(f, "      row y=%d x=%d w=%d h=%d | ", rw->y, rw->x, rw->w, rw->h);
                    put_w(f, ln->text + rw->start, rw->len);
                    fputs("\n", f);
                }
            }
            gv_free(&v);
            gemtext_free(&doc);
        }
        DeleteDC(dc);
    }
    fclose(f);
    gemini_response_free(&r);
    return 0;
}
