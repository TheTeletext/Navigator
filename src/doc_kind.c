/*
 * doc_kind.c - What a document address and a document's bytes are.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * This file is part of Teletext Navigator.
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 *
 * docs/2026-12-06_Document_Viewer_B1.md; see doc_kind.h.
 */
#include <string.h>
#include <ctype.h>

#include "doc_kind.h"

/* The length of the path part: up to the first '?' or '#'. */
static size_t doc_path_len(const char *url)
{
    size_t n = 0;
    while (url[n] && url[n] != '?' && url[n] != '#') n++;
    return n;
}

static int doc_ends_with(const char *s, size_t n, const char *suffix)
{
    size_t k = strlen(suffix), i;
    if (n < k) return 0;
    for (i = 0; i < k; i++)
        if (tolower((unsigned char)s[n - k + i]) != (unsigned char)suffix[i]) return 0;
    return 1;
}

int doc_kind_from_url(const char *url)
{
    size_t n;
    if (!url || !*url) return DOC_NONE;
    n = doc_path_len(url);
    /* ".pdf" needs a name before it: "/.pdf" alone is still a path that
     * ends so, and the bytes decide later anyway */
    if (doc_ends_with(url, n, ".pdf"))  return DOC_PDF;
    if (doc_ends_with(url, n, ".djvu")) return DOC_DJVU;
    if (doc_ends_with(url, n, ".djv"))  return DOC_DJVU;
    return DOC_NONE;
}

int doc_kind_from_bytes(const unsigned char *b, size_t n)
{
    size_t i, lim;
    if (!b) return DOC_NONE;
    /* DjVu: "AT&T" "FORM" <4-byte length> "DJVU" | "DJVM" */
    if (n >= 16 && memcmp(b, "AT&TFORM", 8) == 0 &&
        (memcmp(b + 12, "DJVU", 4) == 0 || memcmp(b + 12, "DJVM", 4) == 0))
        return DOC_DJVU;
    /* PDF: "%PDF-" anywhere in the first 1024 bytes (readers accept junk
     * before the header) */
    lim = n < 1024 ? n : 1024;
    for (i = 0; i + 5 <= lim; i++)
        if (b[i] == '%' && memcmp(b + i, "%PDF-", 5) == 0) return DOC_PDF;
    return DOC_NONE;
}

const char *doc_kind_name(int kind)
{
    return kind == DOC_PDF ? "PDF" : kind == DOC_DJVU ? "DjVu" : "";
}

int doc_url_is_https(const char *url)
{
    static const char https[] = "https://";
    size_t i;
    if (!url) return 0;
    for (i = 0; https[i]; i++)
        if (tolower((unsigned char)url[i]) != (unsigned char)https[i]) return 0;
    return 1;
}

void doc_url_host(const char *url, char *out, size_t cap)
{
    const char *p, *e;
    size_t n;
    if (!out || cap == 0) return;
    out[0] = 0;
    if (!url) return;
    p = strstr(url, "://");
    if (!p) return;
    p += 3;
    e = p;
    while (*e && *e != '/' && *e != '?' && *e != '#') e++;
    /* drop any user@ part */
    {
        const char *at = NULL, *q;
        for (q = p; q < e; q++) if (*q == '@') at = q;
        if (at) p = at + 1;
    }
    n = (size_t)(e - p);
    if (n >= cap) n = cap - 1;
    memcpy(out, p, n);
    out[n] = 0;
}

int doc_url_is_teletext(const char *url)
{
    static const char dom[] = "teletext.ca";
    const char *h, *e, *q;
    size_t n, d = sizeof dom - 1;
    if (!url) return 0;
    if (_strnicmp(url, "http://", 7) == 0) h = url + 7;
    else if (_strnicmp(url, "https://", 8) == 0) h = url + 8;
    else return 0;
    e = h;
    while (*e && *e != '/' && *e != '?' && *e != '#') e++;
    for (q = h; q < e; q++) if (*q == '@') return 0;     /* no user@ part */
    for (q = h; q < e && *q != ':'; q++) ;               /* port aside */
    n = (size_t)(q - h);
    if (n == d) return _strnicmp(h, dom, d) == 0;
    if (n > d && h[n - d - 1] == '.' && n - d - 1 > 0)
        return _strnicmp(h + n - d, dom, d) == 0;
    return 0;
}
