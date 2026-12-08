/*
 * wais_title.c - the WAIS tab's "documents named in the title first"
 * order. See wais_title.h and docs/2026-12-01_WAIS_Title_Promotion_Build.md.
 *
 * Part of Teletext Navigator.
 * Licensed under the GNU Affero General Public License v3.0 or later.
 */

#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

#include "wais_title.h"

#define HEAD_MAX_WORDS 128

/* Not counted from the query or, for the exact-title test, from the
 * headline. AND and OR are also the server's boolean operators; NOT is
 * handled apart (it turns promotion off). Kept short on purpose. */
static const wchar_t *const k_function_words[] = {
    L"the", L"a", L"an", L"of", L"and", L"or", L"in", L"on", L"to", L"for",
    L"with", L"by", L"at", L"from", L"is", L"are", L"was", L"were", L"be",
    L"as", L"it", L"its", L"that", L"this", NULL
};

static int is_function_word(const wchar_t *w)
{
    int i;
    for (i = 0; k_function_words[i]; i++)
        if (wcscmp(w, k_function_words[i]) == 0) return 1;
    return 0;
}

/* Split into lower-cased words (runs of letters and digits). A word longer
 * than the buffer is cut; both sides are cut the same way. Returns the
 * count, at most max. */
static int split_words(const wchar_t *s, size_t len,
                       wchar_t (*out)[WAIS_TITLE_WORD_LEN], int max)
{
    int n = 0;
    size_t i = 0;
    if (!s) return 0;
    while (i < len && n < max) {
        int k = 0;
        while (i < len && !IsCharAlphaNumericW(s[i])) i++;
        if (i >= len) break;
        while (i < len && IsCharAlphaNumericW(s[i])) {
            if (k < WAIS_TITLE_WORD_LEN - 1) out[n][k++] = s[i];
            i++;
        }
        out[n][k] = 0;
        CharLowerBuffW(out[n], (DWORD)k);
        n++;
    }
    return n;
}

int wais_title_words_match(const wchar_t *a, const wchar_t *b)
{
    size_t la, lb;
    if (!a || !b) return 0;
    if (wcscmp(a, b) == 0) return 1;
    la = wcslen(a);
    lb = wcslen(b);
    if (la < lb) { const wchar_t *t = a; size_t tl = la; a = b; b = t; la = lb; lb = tl; }
    /* a is the longer: a == b + "s" or a == b + "es" */
    if (lb == 0 || wcsncmp(a, b, lb) != 0) return 0;
    if (la == lb + 1 && a[lb] == L's') return 1;
    if (la == lb + 2 && a[lb] == L'e' && a[lb + 1] == L's') return 1;
    return 0;
}

/* Remove repeats (under the match rule) and function words, in place. */
static int content_words(wchar_t (*w)[WAIS_TITLE_WORD_LEN], int n)
{
    int i, j, m = 0;
    for (i = 0; i < n; i++) {
        int dup = 0;
        if (is_function_word(w[i])) continue;
        for (j = 0; j < m; j++)
            if (wais_title_words_match(w[j], w[i])) { dup = 1; break; }
        if (dup) continue;
        if (m != i) wcscpy(w[m], w[i]);
        m++;
    }
    return m;
}

int wais_title_parse_query(const wchar_t *query, WaisTitleQuery *q)
{
    int i, n;
    memset(q, 0, sizeof *q);
    if (!query) return 0;
    n = split_words(query, wcslen(query), q->words, WAIS_TITLE_MAX_WORDS);
    for (i = 0; i < n; i++)
        if (wcscmp(q->words[i], L"not") == 0) { q->has_not = 1; return 0; }
    q->count = content_words(q->words, n);
    return q->count;
}

static int contains_match(wchar_t (*w)[WAIS_TITLE_WORD_LEN], int n, const wchar_t *word)
{
    int i;
    for (i = 0; i < n; i++)
        if (wais_title_words_match(w[i], word)) return 1;
    return 0;
}

int wais_title_tier(const wchar_t *headline, const WaisTitleQuery *q)
{
    static wchar_t words[HEAD_MAX_WORDS][WAIS_TITLE_WORD_LEN];
    size_t len, cut;
    int n, i, used[HEAD_MAX_WORDS];

    if (!headline || !q || q->has_not || q->count <= 0) return 3;
    len = wcslen(headline);

    /* tier 2: every content word of the query is a whole word of the
     * headline (the whole headline, parenthetical included) */
    n = split_words(headline, len, words, HEAD_MAX_WORDS);
    for (i = 0; i < q->count; i++)
        if (!contains_match(words, n, q->words[i])) return 3;

    /* tier 1: the headline minus one trailing "( ... )", its content words
     * the same as the query's, same count, each paired once */
    cut = len;
    while (cut > 0 && iswspace(headline[cut - 1])) cut--;
    if (cut > 0 && headline[cut - 1] == L')') {
        size_t k = cut - 1;
        while (k > 0 && headline[k - 1] != L'(') k--;
        if (k > 0) cut = k - 1;        /* drop from the '(' on */
    }
    n = split_words(headline, cut, words, HEAD_MAX_WORDS);
    n = content_words(words, n);
    if (n != q->count) return 2;
    memset(used, 0, sizeof used);
    for (i = 0; i < q->count; i++) {
        int j, hit = 0;
        for (j = 0; j < n; j++) {
            if (!used[j] && wais_title_words_match(words[j], q->words[i])) {
                used[j] = 1; hit = 1; break;
            }
        }
        if (!hit) return 2;
    }
    return 1;
}

int wais_title_order_w(const wchar_t *query, const wchar_t *const *headlines,
                       int n, int *order)
{
    WaisTitleQuery q;
    int  *tier, i, t, pos = 0;

    if (n <= 0) return 0;
    for (i = 0; i < n; i++) order[i] = i;
    if (wais_title_parse_query(query, &q) <= 0) return 0;
    tier = (int *)malloc(sizeof(int) * (size_t)n);
    if (!tier) return 0;
    for (i = 0; i < n; i++) tier[i] = wais_title_tier(headlines ? headlines[i] : NULL, &q);
    for (t = 1; t <= 3; t++)                     /* three stable passes */
        for (i = 0; i < n; i++)
            if (tier[i] == t) order[pos++] = i;
    for (i = 0, t = 0; i < n; i++) if (tier[i] < 3) t++;
    free(tier);
    return t;
}

static wchar_t *widen(const char *s, UINT cp)
{
    int n;
    wchar_t *w;
    if (!s) return NULL;
    n = MultiByteToWideChar(cp, 0, s, -1, NULL, 0);
    if (n <= 0) return NULL;
    w = (wchar_t *)malloc(sizeof(wchar_t) * (size_t)n);
    if (!w) return NULL;
    if (MultiByteToWideChar(cp, 0, s, -1, w, n) <= 0) { free(w); return NULL; }
    return w;
}

int wais_title_order(const char *query_acp, const char *const *headlines_utf8,
                     int n, int *order)
{
    wchar_t  *wq;
    wchar_t **wh;
    int       i, r;

    if (n <= 0) return 0;
    for (i = 0; i < n; i++) order[i] = i;
    wq = widen(query_acp, CP_ACP);
    if (!wq) return 0;
    wh = (wchar_t **)calloc((size_t)n, sizeof *wh);
    if (!wh) { free(wq); return 0; }
    for (i = 0; i < n; i++)
        wh[i] = widen(headlines_utf8 ? headlines_utf8[i] : NULL, CP_UTF8);
    r = wais_title_order_w(wq, (const wchar_t *const *)wh, n, order);
    for (i = 0; i < n; i++) free(wh[i]);
    free(wh);
    free(wq);
    return r;
}
