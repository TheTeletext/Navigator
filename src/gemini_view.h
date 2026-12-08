/*
 * gemini_view.h - lays a parsed Gemtext document out in a width, paints it,
 * hit-tests it and tracks a text selection. No window of its own: the
 * Gemini tab's view window and the headless dump both use it, so the dump
 * shows exactly the rows the tab draws.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 *
 * Navigator 2.1. The look (docs/2026-11-30_NAVIGATOR_21_GEMINI_RESTYLE.md,
 * refshots/ref63): the modern lavender page, a deliberate exception to the
 * Win 3.1 skin. A centred column (680 px at most) on the lavender surface;
 * a "#" line is a full-width violet band with the title in white (a "##"
 * right after it becomes the band's subtitle); "##" and "###" violet
 * headings; Segoe UI text at a 1.6 line spacing; every link a raised button
 * the column's width with a 3D coin (gemini violet chevron, web blue globe
 * + "web" tag, gopher amber coin + "gopher" tag); "* " a violet bullet with
 * a hanging indent; ">" an inset block behind a violet bar, italic;
 * preformatted blocks in a rounded card, mono, never wrapped (the view
 * scrolls sideways when a card is wider than the window).
 *
 * Text is held in ROWS (a line's wrapped pieces: selection, copy, the dump)
 * and the boxes behind it in BLOCKS (the band, buttons, quote boxes, cards;
 * a button is also its link's click area).
 */
#ifndef GEMINI_VIEW_H
#define GEMINI_VIEW_H

#include "gemtext.h"

#ifdef __cplusplus
extern "C" {
#endif

/* How a row's text is drawn. */
enum { GV_ROLE_TEXT = 0, GV_ROLE_TITLE, GV_ROLE_SUBTITLE, GV_ROLE_H2, GV_ROLE_H3,
       GV_ROLE_LIST, GV_ROLE_QUOTE, GV_ROLE_LINK, GV_ROLE_PRE };

typedef struct {
    int line;       /* index into doc->lines                     */
    int start, len; /* the slice of that line's text, in wchar_t */
    int x, y;       /* the row's top-left, document coordinates   */
    int h;          /* row height (the line spacing)              */
    int w;          /* the text's width                           */
    int first;      /* the line's first row                       */
    int role;       /* GV_ROLE_*                                  */
} gv_row;

enum { GV_BLOCK_BAND = 0, GV_BLOCK_BUTTON, GV_BLOCK_QUOTE, GV_BLOCK_PRE };

typedef struct {
    int  kind;      /* GV_BLOCK_*                                 */
    RECT rc;        /* document coordinates                       */
    int  line;      /* a button: its link line; else the first line */
    int  coin;      /* a button: GM_COIN_*                        */
} gv_block;

typedef struct { int line, pos; } gv_pos;   /* a place in the text */

typedef struct {
    const gemtext_doc *doc;
    gv_row   *rows;
    int       nrows, cap;
    gv_block *blocks;
    int       nblocks, bcap;
    int       width;          /* the layout width                         */
    int       col_x, col_w;   /* the text column                          */
    int       doc_w, doc_h;   /* extent (doc_w > width when a card is wider) */
    gv_pos    sel_a, sel_b;   /* the selection (anchor, focus; equal = none) */
    int       cur_link;       /* the keyboard's current link: a line, -1 none */
    int       hover_link;     /* the button under the pointer, -1 none      */
    int       press_link;     /* the button held down, -1 none              */
} gemini_view;

void gv_init(gemini_view *v);
void gv_free(gemini_view *v);                /* rows and blocks, not the doc */
void gv_layout(gemini_view *v, HDC dc, const gemtext_doc *doc, int width);
/* Paint the part of the document in clip (client coords) scrolled by sx, sy;
 * view_w is the client width (the band and surface fill it). */
void gv_paint(gemini_view *v, HDC dc, const RECT *clip, int sx, int sy, int view_w);
int  gv_row_at(const gemini_view *v, int y);
int  gv_hit(const gemini_view *v, HDC dc, int x, int y, gv_pos *out); /* 1 on text */
int  gv_link_at(const gemini_view *v, int x, int y);   /* a link line, -1 none */
wchar_t *gv_selection_text(const gemini_view *v, int whole);
int  gv_has_selection(const gemini_view *v);
int  gv_line_extent(const gemini_view *v, int line, int *top, int *bottom);
int  gv_next_link(const gemini_view *v, int from_line, int dir);
/* GM_COIN_* for a link URL as written (relative = gemini). */
int  gv_coin_of(const char *url);

#define GV_MARGIN_X   24
#define GV_MARGIN_Y   18
#define GV_COLUMN_MAX 850      /* with the 20 px body (680 with 16) */

#ifdef __cplusplus
}
#endif
#endif /* GEMINI_VIEW_H */
