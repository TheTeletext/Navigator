/*
 * gemtext.h - the text/gemini line format, parsed into a list of lines.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 *
 * Navigator 2.1 (2026-11-30). Gemtext is line-oriented with no nesting,
 * so a document is an array of lines, each one kind:
 *   text (the default; wrapped by the viewer; consecutive lines are never
 *   joined), "=>" link, "#" "##" "###" headings, "* " list item, ">" quote,
 *   and "```" toggling preformatted mode (lines inside are kept exactly and
 *   not wrapped; the text after an opening toggle is alt text).
 * A link line is "=>[ws]URL[ws label]", ws = spaces or tabs; the URL ends
 * at the first whitespace; no label = show the URL. A "=>" with no URL is
 * text. Line ends may be LF or CRLF.
 *
 * Bodies arrive UTF-8 (the Gemini default) or in a declared charset; each
 * line is converted to UTF-16 once here, for drawing. text/plain (and any
 * other text/ type) is parsed as one preformatted block.
 */
#ifndef GEMTEXT_H
#define GEMTEXT_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    GT_TEXT = 0,
    GT_LINK,
    GT_H1, GT_H2, GT_H3,
    GT_LIST,
    GT_QUOTE,
    GT_PRE,        /* a line inside a preformatted block              */
    GT_TOGGLE      /* a ``` line: not drawn                           */
} gemtext_kind;

typedef struct {
    gemtext_kind kind;
    wchar_t *text;       /* what is shown: the label for a link (or the URL) */
    int      len;        /* in wchar_t                                        */
    char    *url;        /* GT_LINK: the URL as written (UTF-8), else NULL   */
    wchar_t *alt;        /* GT_PRE / GT_TOGGLE: the block's alt text, or NULL */
    int      pre_block;  /* GT_PRE: which block (0, 1, ...)                  */
} gemtext_line;

typedef struct {
    gemtext_line *lines;
    int           n;
    int           links;   /* how many GT_LINK lines                          */
    wchar_t      *title;   /* the first heading's text (not owned separately) */
} gemtext_doc;

/* Parse len bytes. charset: "" or NULL = UTF-8. as_plain: a text/ type
 * other than text/gemini (the whole body is one preformatted block).
 * 1 ok. */
int  gemtext_parse(const char *body, size_t len, const char *charset, int as_plain, gemtext_doc *doc);
void gemtext_free(gemtext_doc *doc);
/* The kind's name ("TEXT", "LINK", ...), for dumps. */
const char *gemtext_kind_name(gemtext_kind k);

#ifdef __cplusplus
}
#endif
#endif /* GEMTEXT_H */
