/*
 * gemtext.c - the text/gemini parser. See gemtext.h.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 */
#include "gemtext.h"

#include <stdlib.h>
#include <string.h>

const char *gemtext_kind_name(gemtext_kind k)
{
    static const char *n[] = { "TEXT", "LINK", "H1", "H2", "H3", "LIST", "QUOTE", "PRE", "TOGGLE" };
    return (k >= 0 && k <= GT_TOGGLE) ? n[k] : "?";
}

/* The Windows code page of a declared charset; UTF-8 for anything unknown
 * (the Gemini default). */
static UINT codepage_of(const char *cs)
{
    if (!cs || !cs[0]) return CP_UTF8;
    if (!lstrcmpiA(cs, "utf-8") || !lstrcmpiA(cs, "utf8") || !lstrcmpiA(cs, "us-ascii")) return CP_UTF8;
    if (!lstrcmpiA(cs, "iso-8859-1") || !lstrcmpiA(cs, "latin1")) return 28591;
    if (!lstrcmpiA(cs, "iso-8859-7")) return 28597;
    if (!lstrcmpiA(cs, "iso-8859-15")) return 28605;
    if (!lstrcmpiA(cs, "windows-1252")) return 1252;
    if (!lstrcmpiA(cs, "windows-1253")) return 1253;
    if (!lstrcmpiA(cs, "koi8-r")) return 20866;
    if (!lstrcmpiA(cs, "shift_jis")) return 932;
    return CP_UTF8;
}

static wchar_t *widen(const char *s, int n, UINT cp, int *out_len)
{
    int wn;
    wchar_t *w;
    if (n <= 0) { w = (wchar_t *)calloc(1, sizeof(wchar_t)); if (out_len) *out_len = 0; return w; }
    wn = MultiByteToWideChar(cp, 0, s, n, NULL, 0);
    w = (wchar_t *)malloc((wn + 1) * sizeof(wchar_t));
    if (!w) { if (out_len) *out_len = 0; return NULL; }
    MultiByteToWideChar(cp, 0, s, n, w, wn);
    w[wn] = 0;
    /* tabs drawn as spaces (a tab has no width in GDI text) */
    { int i; for (i = 0; i < wn; i++) if (w[i] == L'\t') w[i] = L' '; }
    if (out_len) *out_len = wn;
    return w;
}

static int is_ws(char c) { return c == ' ' || c == '\t'; }

static int push(gemtext_doc *d, int *cap, gemtext_line *ln)
{
    if (d->n == *cap) {
        int nc = *cap ? *cap * 2 : 64;
        gemtext_line *nl = (gemtext_line *)realloc(d->lines, nc * sizeof *nl);
        if (!nl) return 0;
        d->lines = nl; *cap = nc;
    }
    d->lines[d->n++] = *ln;
    return 1;
}

int gemtext_parse(const char *body, size_t len, const char *charset, int as_plain, gemtext_doc *d)
{
    UINT cp = codepage_of(charset);
    size_t i = 0;
    int cap = 0, pre = 0, block = -1;
    wchar_t *alt = NULL;

    memset(d, 0, sizeof *d);
    /* A UTF-8 byte-order mark is not part of the text. */
    if (cp == CP_UTF8 && len >= 3 && (unsigned char)body[0] == 0xEF &&
        (unsigned char)body[1] == 0xBB && (unsigned char)body[2] == 0xBF) i = 3;
    if (as_plain) { pre = 1; block = 0; }

    while (i < len) {
        const char *s = body + i;
        size_t n = 0;
        gemtext_line ln;
        while (i + n < len && s[n] != '\n') n++;
        i += n + 1;
        if (n && s[n - 1] == '\r') n--;
        memset(&ln, 0, sizeof ln);

        if (!as_plain && n >= 3 && s[0] == '`' && s[1] == '`' && s[2] == '`') {
            ln.kind = GT_TOGGLE;
            ln.text = widen("", 0, cp, &ln.len);
            if (!pre) {
                const char *a = s + 3; int an = (int)n - 3;
                while (an > 0 && is_ws(*a)) { a++; an--; }
                while (an > 0 && is_ws(a[an - 1])) an--;
                alt = an > 0 ? widen(a, an, cp, NULL) : NULL;
                ln.alt = alt;
                block++;
                pre = 1;
            } else {
                ln.alt = NULL;                 /* text after a closing toggle is ignored */
                pre = 0;
                alt = NULL;
            }
            ln.pre_block = block;
            if (!push(d, &cap, &ln)) return 0;
            continue;
        }
        if (pre) {
            ln.kind = GT_PRE;
            ln.text = widen(s, (int)n, cp, &ln.len);
            if (alt) { size_t an = (wcslen(alt) + 1) * sizeof(wchar_t); ln.alt = (wchar_t *)malloc(an); if (ln.alt) memcpy(ln.alt, alt, an); }
            ln.pre_block = block < 0 ? 0 : block;
            if (!push(d, &cap, &ln)) return 0;
            continue;
        }
        if (n >= 2 && s[0] == '=' && s[1] == '>') {
            const char *p = s + 2, *e = s + n, *u, *ue;
            while (p < e && is_ws(*p)) p++;
            u = p;
            while (p < e && !is_ws(*p)) p++;
            ue = p;
            if (ue > u) {
                while (p < e && is_ws(*p)) p++;
                while (e > p && is_ws(e[-1])) e--;
                ln.kind = GT_LINK;
                ln.url = (char *)malloc(ue - u + 1);
                if (ln.url) { memcpy(ln.url, u, ue - u); ln.url[ue - u] = 0; }
                if (e > p) ln.text = widen(p, (int)(e - p), cp, &ln.len);
                else       ln.text = widen(u, (int)(ue - u), CP_UTF8, &ln.len);
                d->links++;
                if (!push(d, &cap, &ln)) return 0;
                continue;
            }
            /* "=>" alone: plain text */
        }
        if (n >= 1 && s[0] == '#') {
            int level = 1;
            const char *p;
            if (n >= 2 && s[1] == '#') level = (n >= 3 && s[2] == '#') ? 3 : 2;
            p = s + level;
            while (p < s + n && is_ws(*p)) p++;
            ln.kind = level == 1 ? GT_H1 : level == 2 ? GT_H2 : GT_H3;
            ln.text = widen(p, (int)(s + n - p), cp, &ln.len);
            if (!d->title && ln.len) d->title = ln.text;
            if (!push(d, &cap, &ln)) return 0;
            continue;
        }
        if (n >= 2 && s[0] == '*' && s[1] == ' ') {
            const char *p = s + 2;
            while (p < s + n && is_ws(*p)) p++;
            ln.kind = GT_LIST;
            ln.text = widen(p, (int)(s + n - p), cp, &ln.len);
            if (!push(d, &cap, &ln)) return 0;
            continue;
        }
        if (n >= 1 && s[0] == '>') {
            const char *p = s + 1;
            while (p < s + n && is_ws(*p)) p++;
            ln.kind = GT_QUOTE;
            ln.text = widen(p, (int)(s + n - p), cp, &ln.len);
            if (!push(d, &cap, &ln)) return 0;
            continue;
        }
        ln.kind = GT_TEXT;
        ln.text = widen(s, (int)n, cp, &ln.len);
        if (!push(d, &cap, &ln)) return 0;
    }
    /* The final LF does not start an empty last line. */
    if (d->n && len && body[len - 1] == '\n') {
        /* nothing to drop: the loop ends at len without making one */
    }
    return 1;
}

void gemtext_free(gemtext_doc *d)
{
    int i;
    if (!d) return;
    for (i = 0; i < d->n; i++) {
        free(d->lines[i].text);
        free(d->lines[i].url);
        free(d->lines[i].alt);
    }
    free(d->lines);
    memset(d, 0, sizeof *d);
}
