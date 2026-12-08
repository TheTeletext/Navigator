/*
 * wais_title.h - the WAIS tab's "documents named in the title first"
 * order (Navigator 2.1, docs/2026-12-01_WAIS_Title_Promotion_Build.md).
 *
 * Part of Teletext Navigator.
 * Licensed under the GNU Affero General Public License v3.0 or later.
 *
 * The WAIS server ranks on a document's whole text and gives the title no
 * weight, so the article named after the search can rank low (wikipedia
 * "cat": 'Cat' is the server's 21st). This puts the server's own list in
 * three tiers, keeping the server's order inside each tier and inventing
 * no score:
 *   tier 1  the headline IS the query (one trailing "( ... )" ignored);
 *   tier 2  the headline contains ALL the query's content words;
 *   tier 3  everything else.
 *
 * Words are runs of letters and digits, lower-cased with CharLowerBuffW
 * (accents are not folded), matched whole. Two words match when equal or
 * when one is the other plus "s" or "es". The query's AND / OR and a short
 * list of English function words are not counted; a query with NOT gets
 * no promotion. Pure functions: no window, no state, unit-tested headless
 * by test/wais/test_wais_title.c.
 */

#ifndef WAIS_TITLE_H
#define WAIS_TITLE_H

#include <wchar.h>

#define WAIS_TITLE_MAX_WORDS 32
#define WAIS_TITLE_WORD_LEN  64

typedef struct WaisTitleQuery {
    int     count;     /* content words; 0 = nothing to promote on */
    int     has_not;   /* the query says NOT: no promotion */
    wchar_t words[WAIS_TITLE_MAX_WORDS][WAIS_TITLE_WORD_LEN];
} WaisTitleQuery;

/* Two lower-cased words match: equal, or one is the other + "s" / "es". */
int wais_title_words_match(const wchar_t *a, const wchar_t *b);

/* Split, fold and filter a query. Returns q->count. */
int wais_title_parse_query(const wchar_t *query, WaisTitleQuery *q);

/* The tier of one headline for a parsed query: 1, 2 or 3 (3 when the
 * query promotes nothing). */
int wais_title_tier(const wchar_t *headline, const WaisTitleQuery *q);

/* The display order: order[pos] = server index, tier 1 first, then tier
 * 2, then tier 3, server order inside each. Returns how many rows are in
 * tiers 1 and 2 (0 = order is the identity). n <= 0 is allowed. */
int wais_title_order_w(const wchar_t *query, const wchar_t *const *headlines,
                       int n, int *order);

/* The same, as the tab calls it: the query in the ANSI code page (the
 * words sent to the server), the headlines in UTF-8 (NULL allowed). */
int wais_title_order(const char *query_acp, const char *const *headlines_utf8,
                     int n, int *order);

#endif /* WAIS_TITLE_H */
