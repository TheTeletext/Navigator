/*
 * gemini_view.c - the modern Gemtext page: layout, painting, hit-testing,
 * selection. See gemini_view.h and gemini_style.h.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 */
#include "gemini_view.h"
#include "gemini_style.h"
#include "glyph_text.h"      /* letters Cascadia Mono lacks (2026-12-07) */

#include <stdlib.h>
#include <string.h>

/* Type and spacing (px). Body 20 px Segoe UI on a 32 px line: 1.6. Every
 * size of the page went up by about a quarter on 2026-12-06 (operator: too
 * small to read; the body was 16 on 26). */
#define F_TEXT     20
#define F_TITLE    33
#define F_SUB      18
#define F_H2       28
#define F_H3       23
#define F_LINK     20
#define F_PRE      18
#define F_TAG      14
#define LH_TEXT    32
#define LH_TITLE   42
#define LH_SUB     26
#define LH_H2      38
#define LH_H3      32
#define LH_LINK    29
#define LH_PRE     24
#define BTN_MIN_H  52
#define BTN_GAP    10
#define BTN_TEXT_X 58          /* coin 28 px at 16, then the label */
#define COIN_R     14
#define LIST_X     22
#define QUOTE_X    24
#define PAD_CARD   14          /* a preformatted block's indent */
#define PAD_PRE_Y  4

static HFONT role_font(int role)
{
    switch (role) {
    case GV_ROLE_TITLE:    return gm_font(F_TITLE, FW_BOLD, 0, 0);
    case GV_ROLE_SUBTITLE: return gm_font(F_SUB, FW_NORMAL, 0, 0);
    case GV_ROLE_H2:       return gm_font(F_H2, FW_BOLD, 0, 0);
    case GV_ROLE_H3:       return gm_font(F_H3, FW_SEMIBOLD, 0, 0);
    case GV_ROLE_QUOTE:    return gm_font(F_TEXT, FW_NORMAL, 1, 0);
    case GV_ROLE_LINK:     return gm_font(F_LINK, FW_SEMIBOLD, 0, 0);
    case GV_ROLE_PRE:      return gm_font(F_PRE, FW_NORMAL, 0, 1);
    default:               return gm_font(F_TEXT, FW_NORMAL, 0, 0);
    }
}

static COLORREF role_color(int role)
{
    switch (role) {
    case GV_ROLE_TITLE:    return GM_WHITE;
    case GV_ROLE_SUBTITLE: return GM_BAND_SUB;
    case GV_ROLE_H2:       return GM_H2;
    case GV_ROLE_H3:       return GM_H3;
    case GV_ROLE_QUOTE:    return GM_QUOTE_TEXT;
    default:               return GM_TEXT;
    }
}

void gv_init(gemini_view *v)
{
    memset(v, 0, sizeof *v);
    v->cur_link = v->hover_link = v->press_link = -1;
}

void gv_free(gemini_view *v)
{
    free(v->rows);
    free(v->blocks);
    v->rows = NULL; v->nrows = v->cap = 0;
    v->blocks = NULL; v->nblocks = v->bcap = 0;
}

static void add_row(gemini_view *v, const gv_row *r)
{
    if (v->nrows == v->cap) {
        int nc = v->cap ? v->cap * 2 : 256;
        gv_row *n = (gv_row *)realloc(v->rows, nc * sizeof *n);
        if (!n) return;
        v->rows = n; v->cap = nc;
    }
    v->rows[v->nrows++] = *r;
}

static void add_block(gemini_view *v, int kind, int l, int t, int r, int b, int line, int coin)
{
    if (v->nblocks == v->bcap) {
        int nc = v->bcap ? v->bcap * 2 : 64;
        gv_block *n = (gv_block *)realloc(v->blocks, nc * sizeof *n);
        if (!n) return;
        v->blocks = n; v->bcap = nc;
    }
    v->blocks[v->nblocks].kind = kind;
    SetRect(&v->blocks[v->nblocks].rc, l, t, r, b);
    v->blocks[v->nblocks].line = line;
    v->blocks[v->nblocks].coin = coin;
    v->nblocks++;
}

int gv_coin_of(const char *url)
{
    const char *c = url ? strchr(url, ':') : NULL;
    const char *slash = url ? strchr(url, '/') : NULL;
    if (!c || (slash && slash < c)) return GM_COIN_GEMINI;
    if (!_strnicmp(url, "gemini:", 7)) return GM_COIN_GEMINI;
    if (!_strnicmp(url, "gopher:", 7)) return GM_COIN_GOPHER;
    if (!_strnicmp(url, "http:", 5) || !_strnicmp(url, "https:", 6)) return GM_COIN_WEB;
    return GM_COIN_OTHER;
}

static const wchar_t *coin_tag(int coin)
{
    return coin == GM_COIN_WEB ? L"web" : coin == GM_COIN_GOPHER ? L"gopher" : NULL;
}

/* Preformatted text borrows the letters its fixed-pitch font lacks
 * (Cascadia Mono has no turned r, no stress mark), each kept in its cell.
 * The other roles are Segoe UI, as before. */
static int row_width(HDC dc, int role, const wchar_t *s, int n)
{
    SIZE sz;
    if (role == GV_ROLE_PRE) return gt_text_width(dc, s, n);
    sz.cx = 0;
    if (n > 0) GetTextExtentPoint32W(dc, s, n, &sz);
    return sz.cx;
}

static void row_out(HDC dc, int role, int x, int y, const wchar_t *s, int n)
{
    if (role == GV_ROLE_PRE) gt_text_out(dc, x, y, s, n);
    else TextOutW(dc, x, y, s, n);
}

/* Wrap one line's text into rows at x, width avail, from y; returns the
 * number of rows. Rows start at y, y + lh, ... */
static int wrap_rows(gemini_view *v, HDC dc, int line, int role, int x, int avail, int y, int lh)
{
    const gemtext_line *ln = &v->doc->lines[line];
    int pos = 0, n = 0;
    gv_row r;
    SelectObject(dc, role_font(role));
    if (avail < 40) avail = 40;
    if (ln->len == 0) {
        memset(&r, 0, sizeof r);
        r.line = line; r.x = x; r.y = y; r.h = lh; r.first = 1; r.role = role;
        add_row(v, &r);
        return 1;
    }
    while (pos < ln->len) {
        int fit = 0, take, rest = ln->len - pos;
        SIZE sz;
        if (role == GV_ROLE_PRE) fit = rest;                 /* never wrapped */
        else GetTextExtentExPointW(dc, ln->text + pos, rest, avail, &fit, NULL, &sz);
        if (fit >= rest) take = rest;
        else {
            int k = fit;
            while (k > 0 && ln->text[pos + k] != L' ') k--;
            take = (k > 0) ? k : (fit > 0 ? fit : 1);
        }
        sz.cx = row_width(dc, role, ln->text + pos, take);
        r.line = line; r.start = pos; r.len = take; r.x = x; r.y = y + n * lh; r.h = lh;
        r.w = sz.cx; r.first = (pos == 0); r.role = role;
        add_row(v, &r);
        n++;
        pos += take;
        while (pos < ln->len && ln->text[pos] == L' ') pos++;
    }
    return n;
}

void gv_layout(gemini_view *v, HDC dc, const gemtext_doc *doc, int width)
{
    int i, y, prev = -1;
    HGDIOBJ old;
    v->doc = doc;
    v->nrows = v->nblocks = 0;
    v->width = width;
    v->col_w = width - 2 * 36;
    if (v->col_w > GV_COLUMN_MAX) v->col_w = GV_COLUMN_MAX;
    if (v->col_w < 260) v->col_w = width - 2 * GV_MARGIN_X;
    if (v->col_w < 120) v->col_w = 120;
    v->col_x = (width - v->col_w) / 2;
    if (v->col_x < GV_MARGIN_X) v->col_x = GV_MARGIN_X;
    v->doc_w = width;
    old = SelectObject(dc, role_font(GV_ROLE_TEXT));
    y = (doc && doc->n && doc->lines[0].kind == GT_H1) ? 0 : GV_MARGIN_Y;

    for (i = 0; doc && i < doc->n; i++) {
        const gemtext_line *ln = &doc->lines[i];
        int cx = v->col_x, cw = v->col_w;
        switch (ln->kind) {
        case GT_TOGGLE:
            continue;
        case GT_H1: {
            int top = (i == 0 || y == 0) ? y : y + 6, n;
            int ty = top + 18;
            n = wrap_rows(v, dc, i, GV_ROLE_TITLE, cx, cw, ty, LH_TITLE);
            ty += n * LH_TITLE;
            if (i + 1 < doc->n && doc->lines[i + 1].kind == GT_H2) {   /* the band's subtitle */
                n = wrap_rows(v, dc, i + 1, GV_ROLE_SUBTITLE, cx, cw, ty, LH_SUB);
                ty += n * LH_SUB;
                i++;
            }
            add_block(v, GV_BLOCK_BAND, 0, top, width, ty + 14, i, 0);
            y = ty + 14 + 16;
            break;
        }
        case GT_H2:
            if (prev >= 0) y += 12;
            y += wrap_rows(v, dc, i, GV_ROLE_H2, cx, cw, y, LH_H2) * LH_H2;
            y += 2;
            break;
        case GT_H3:
            if (prev >= 0) y += 6;
            y += wrap_rows(v, dc, i, GV_ROLE_H3, cx, cw, y, LH_H3) * LH_H3;
            y += 2;
            break;
        case GT_LIST:
            y += wrap_rows(v, dc, i, GV_ROLE_LIST, cx + LIST_X, cw - LIST_X, y, LH_TEXT) * LH_TEXT;
            break;
        case GT_QUOTE: {
            int top = y + 4, ty = top + 10, last = i;
            while (last < doc->n && doc->lines[last].kind == GT_QUOTE) {
                ty += wrap_rows(v, dc, last, GV_ROLE_QUOTE, cx + QUOTE_X, cw - QUOTE_X - 16, ty, LH_TEXT) * LH_TEXT;
                last++;
            }
            add_block(v, GV_BLOCK_QUOTE, cx, top, cx + cw, ty + 10, i, 0);
            y = ty + 10 + 10;
            i = last - 1;
            break;
        }
        case GT_PRE: {
            int top = y + 4, ty = top + PAD_PRE_Y, last = i, maxw = 0, k;
            int block = ln->pre_block;
            while (last < doc->n && doc->lines[last].kind == GT_PRE && doc->lines[last].pre_block == block) {
                wrap_rows(v, dc, last, GV_ROLE_PRE, cx + PAD_CARD, 0x3fffffff, ty, LH_PRE);
                ty += LH_PRE;
                last++;
            }
            for (k = 0; k < v->nrows; k++)
                if (v->rows[k].line >= i && v->rows[k].line < last && v->rows[k].w > maxw) maxw = v->rows[k].w;
            {
                int card_w = maxw + 2 * PAD_CARD;
                if (card_w < cw) card_w = cw;
                add_block(v, GV_BLOCK_PRE, cx, top, cx + card_w, ty + PAD_PRE_Y, i, 0);
                if (cx + card_w + GV_MARGIN_X > v->doc_w) v->doc_w = cx + card_w + GV_MARGIN_X;
            }
            y = ty + PAD_PRE_Y + 10;
            i = last - 1;
            break;
        }
        case GT_LINK: {
            int coin = gv_coin_of(ln->url), tagw = 0, n, h, top = y, first_row = v->nrows, k, ty;
            const wchar_t *tag = coin_tag(coin);
            if (tag) {
                SIZE ts;
                SelectObject(dc, gm_font(F_TAG, FW_NORMAL, 0, 0));
                GetTextExtentPoint32W(dc, tag, lstrlenW(tag), &ts);
                tagw = ts.cx + 22;
            }
            n = wrap_rows(v, dc, i, GV_ROLE_LINK, cx + BTN_TEXT_X, cw - BTN_TEXT_X - 18 - tagw, 0, LH_LINK);
            h = n * LH_LINK + 22;
            if (h < BTN_MIN_H) h = BTN_MIN_H;
            ty = top + (h - n * LH_LINK) / 2;
            for (k = first_row; k < v->nrows; k++) v->rows[k].y += ty;   /* rows were laid at 0 */
            add_block(v, GV_BLOCK_BUTTON, cx, top, cx + cw, top + h, i, coin);
            y = top + h + BTN_GAP;
            if (!(i + 1 < doc->n && doc->lines[i + 1].kind == GT_LINK)) y += 4;
            break;
        }
        default:                                           /* text */
            if (ln->len == 0) { y += LH_TEXT / 2; break; }
            y += wrap_rows(v, dc, i, GV_ROLE_TEXT, cx, cw, y, LH_TEXT) * LH_TEXT;
        }
        prev = i;
    }
    v->doc_h = y + GV_MARGIN_Y + 12;
    SelectObject(dc, old);
}

int gv_row_at(const gemini_view *v, int y)
{
    int i;
    for (i = 0; i < v->nrows; i++)
        if (y >= v->rows[i].y && y < v->rows[i].y + v->rows[i].h) return i;
    return -1;
}

int gv_link_at(const gemini_view *v, int x, int y)
{
    int i;
    POINT p;
    p.x = x; p.y = y;
    for (i = 0; i < v->nblocks; i++)
        if (v->blocks[i].kind == GV_BLOCK_BUTTON && PtInRect(&v->blocks[i].rc, p)) return v->blocks[i].line;
    return -1;
}

int gv_hit(const gemini_view *v, HDC dc, int x, int y, gv_pos *out)
{
    int ri = -1, i, best = 0x7fffffff;
    const gv_row *r;
    const gemtext_line *ln;
    HGDIOBJ old;
    if (!v->nrows) return 0;
    /* the row on this line of the screen nearest in x, else the nearest in y */
    for (i = 0; i < v->nrows; i++) {
        const gv_row *c = &v->rows[i];
        int dy = (y < c->y) ? c->y - y : (y >= c->y + c->h) ? y - (c->y + c->h - 1) : 0;
        int dx = (x < c->x) ? c->x - x : (x > c->x + c->w) ? x - (c->x + c->w) : 0;
        int d = dy * 4 + (dy == 0 ? dx : 0);
        if (d < best) { best = d; ri = i; }
    }
    r = &v->rows[ri];
    ln = &v->doc->lines[r->line];
    out->line = r->line;
    if (x <= r->x || !r->len) { out->pos = r->start; return 1; }
    old = SelectObject(dc, role_font(r->role));
    {
        int k, fit = 0;
        SIZE sz;
        int *dx = (int *)malloc((r->len + 1) * sizeof(int));
        if (dx) {
            if (r->role == GV_ROLE_PRE) {
                gt_advances(dc, ln->text + r->start, r->len, dx);
                for (k = 1; k < r->len; k++) dx[k] += dx[k - 1];
            } else
            GetTextExtentExPointW(dc, ln->text + r->start, r->len, 0x7fffffff, &fit, dx, &sz);
            for (k = 0; k < r->len; k++) {
                int left = k ? dx[k - 1] : 0;
                if (x - r->x < (left + dx[k]) / 2) break;
            }
            out->pos = r->start + k;
            free(dx);
        } else out->pos = r->start + r->len;
    }
    SelectObject(dc, old);
    return 1;
}

static int pos_cmp(gv_pos a, gv_pos b)
{
    if (a.line != b.line) return a.line < b.line ? -1 : 1;
    return a.pos < b.pos ? -1 : a.pos > b.pos;
}

int gv_has_selection(const gemini_view *v) { return pos_cmp(v->sel_a, v->sel_b) != 0; }

static void sel_ordered(const gemini_view *v, gv_pos *s, gv_pos *e)
{
    if (pos_cmp(v->sel_a, v->sel_b) <= 0) { *s = v->sel_a; *e = v->sel_b; }
    else { *s = v->sel_b; *e = v->sel_a; }
}

static void paint_blocks(gemini_view *v, HDC dc, const RECT *clip, int sx, int sy, int full_w)
{
    int i;
    for (i = 0; i < v->nblocks; i++) {
        const gv_block *b = &v->blocks[i];
        RECT r = b->rc;
        OffsetRect(&r, -sx, -sy);
        if (r.bottom + 8 < clip->top || r.top - 8 > clip->bottom) continue;
        switch (b->kind) {
        case GV_BLOCK_BAND: {
            HBRUSH br = CreateSolidBrush(GM_BAND);
            r.left = 0; r.right = full_w;
            FillRect(dc, &r, br);
            DeleteObject(br);
            break;
        }
        case GV_BLOCK_QUOTE: {
            RECT bar = r;
            gm_fill_round(dc, &r, 6, GM_QUOTE_BG, 255);
            bar.right = bar.left + 4;
            gm_fill_round(dc, &bar, 2, GM_QUOTE_BAR, 255);
            break;
        }
        case GV_BLOCK_PRE:
            break;      /* no card since 2026-12-06 (operator): it sits on the page */
        case GV_BLOCK_BUTTON: {
            int hot = (b->line == v->hover_link), down = (b->line == v->press_link);
            const wchar_t *tag = coin_tag(b->coin);
            RECT cr = r;
            if (hot && !down) OffsetRect(&cr, 0, -1);           /* raised under the pointer */
            gm_card(dc, &cr, 10, down ? GM_BTN_PRESS : hot ? GM_BTN_HOVER : GM_BTN, hot, down);
            if (b->line == v->cur_link) {
                RECT fr = cr;
                InflateRect(&fr, 2, 2);
                gm_stroke_round(dc, &fr, 12, GM_BAND, 2.0f);
            }
            gm_coin(dc, cr.left + 30, (cr.top + cr.bottom) / 2 + (down ? 1 : 0), COIN_R, b->coin);
            if (tag) {
                /* the tag after the label's longest row */
                int k, lw = 0;
                for (k = 0; k < v->nrows; k++) if (v->rows[k].line == b->line && v->rows[k].w > lw) lw = v->rows[k].w;
                {
                    RECT t;
                    HGDIOBJ of = SelectObject(dc, gm_font(F_TAG, FW_NORMAL, 0, 0));
                    SIZE ts;
                    GetTextExtentPoint32W(dc, tag, lstrlenW(tag), &ts);
                    t.left = cr.left + BTN_TEXT_X + lw + 14;
                    t.top = (cr.top + cr.bottom) / 2 - 10;
                    t.right = t.left + ts.cx + 14;
                    t.bottom = t.top + 20;
                    gm_fill_round(dc, &t, 10, b->coin == GM_COIN_WEB ? RGB(0xdc, 0xe8, 0xfa) : RGB(0xf8, 0xe8, 0xc8), 255);
                    SetBkMode(dc, TRANSPARENT);
                    SetTextColor(dc, b->coin == GM_COIN_WEB ? GM_WEB : GM_GOPHER);
                    DrawTextW(dc, tag, -1, &t, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                    SelectObject(dc, of);
                }
            }
            break;
        }
        }
    }
}

void gv_paint(gemini_view *v, HDC dc, const RECT *clip, int sx, int sy, int view_w)
{
    int i, has_sel = gv_has_selection(v);
    gv_pos s, e;
    HGDIOBJ old;
    int full_w = (v->doc_w > view_w ? v->doc_w : view_w);
    HBRUSH bg = CreateSolidBrush(GM_SURFACE);
    FillRect(dc, clip, bg);
    DeleteObject(bg);
    if (!v->doc) return;
    paint_blocks(v, dc, clip, sx, sy, full_w - sx);
    sel_ordered(v, &s, &e);
    old = SelectObject(dc, role_font(GV_ROLE_TEXT));
    SetBkMode(dc, TRANSPARENT);
    for (i = 0; i < v->nrows; i++) {
        const gv_row *r = &v->rows[i];
        const gemtext_line *ln = &v->doc->lines[r->line];
        int ry = r->y - sy, rx = r->x - sx, ty, a = 0, b = 0;
        TEXTMETRICW tm;
        COLORREF fg = role_color(r->role);
        if (ry + r->h < clip->top || ry > clip->bottom) continue;
        if (r->role == GV_ROLE_LINK && r->line == v->hover_link && r->line != v->press_link) ry -= 1;
        if (r->role == GV_ROLE_LINK && r->line == v->press_link) ry += 1;
        SelectObject(dc, role_font(r->role));
        GetTextMetricsW(dc, &tm);
        ty = ry + (r->h - tm.tmHeight) / 2;
        if (r->role == GV_ROLE_LIST && r->first)
            gm_dot(dc, rx - LIST_X + 7, ty + tm.tmAscent - tm.tmAscent / 3, 3, GM_BAND);
        if (has_sel && r->line >= s.line && r->line <= e.line) {
            int ls = (r->line == s.line) ? s.pos : 0;
            int le = (r->line == e.line) ? e.pos : ln->len;
            int rs = r->start, re = r->start + r->len;
            a = ls > rs ? ls : rs;
            b = le < re ? le : re;
            if (b < a) b = a;
            a -= rs; b -= rs;
        }
        SetTextColor(dc, fg);
        if (b > a) {
            SIZE s1, s2;
            RECT hl;
            int in_band = (r->role == GV_ROLE_TITLE || r->role == GV_ROLE_SUBTITLE);
            HBRUSH hb = CreateSolidBrush(in_band ? GM_WHITE : GM_SEL_BG);
            s1.cx = row_width(dc, r->role, ln->text + r->start, a);
            s2.cx = row_width(dc, r->role, ln->text + r->start, b);
            hl.left = rx + s1.cx; hl.right = rx + s2.cx; hl.top = ty; hl.bottom = ty + tm.tmHeight;
            FillRect(dc, &hl, hb);
            DeleteObject(hb);
            if (a > 0) row_out(dc, r->role, rx, ty, ln->text + r->start, a);
            SetTextColor(dc, in_band ? GM_BAND : GM_SEL_TEXT);
            row_out(dc, r->role, rx + s1.cx, ty, ln->text + r->start + a, b - a);
            SetTextColor(dc, fg);
            if (b < r->len) row_out(dc, r->role, rx + s2.cx, ty, ln->text + r->start + b, r->len - b);
        } else if (r->len) {
            row_out(dc, r->role, rx, ty, ln->text + r->start, r->len);
        }
    }
    SelectObject(dc, old);
}

int gv_line_extent(const gemini_view *v, int line, int *top, int *bottom)
{
    int i, found = 0;
    for (i = 0; i < v->nblocks; i++)
        if (v->blocks[i].kind == GV_BLOCK_BUTTON && v->blocks[i].line == line) {
            *top = v->blocks[i].rc.top; *bottom = v->blocks[i].rc.bottom;
            return 1;
        }
    for (i = 0; i < v->nrows; i++) {
        if (v->rows[i].line != line) continue;
        if (!found) { *top = v->rows[i].y; found = 1; }
        *bottom = v->rows[i].y + v->rows[i].h;
    }
    return found;
}

int gv_next_link(const gemini_view *v, int from, int dir)
{
    int i;
    if (!v->doc) return -1;
    for (i = from + dir; i >= 0 && i < v->doc->n; i += dir)
        if (v->doc->lines[i].kind == GT_LINK) return i;
    return -1;
}

wchar_t *gv_selection_text(const gemini_view *v, int whole)
{
    gv_pos s, e;
    size_t cap = 1024, n = 0;
    wchar_t *out;
    int i;
    if (!v->doc || !v->doc->n) return NULL;
    if (whole) { s.line = 0; s.pos = 0; e.line = v->doc->n - 1; e.pos = v->doc->lines[e.line].len; }
    else { if (!gv_has_selection(v)) return NULL; sel_ordered(v, &s, &e); }
    out = (wchar_t *)malloc(cap * sizeof(wchar_t));
    if (!out) return NULL;
    for (i = s.line; i <= e.line; i++) {
        const gemtext_line *ln = &v->doc->lines[i];
        int a = (i == s.line) ? s.pos : 0, b = (i == e.line) ? e.pos : ln->len;
        if (ln->kind == GT_TOGGLE) continue;
        if (b < a) b = a;
        if (n + (b - a) + 4 >= cap) {
            wchar_t *nw;
            cap = (n + (b - a) + 4) * 2;
            nw = (wchar_t *)realloc(out, cap * sizeof(wchar_t));
            if (!nw) { free(out); return NULL; }
            out = nw;
        }
        memcpy(out + n, ln->text + a, (b - a) * sizeof(wchar_t));
        n += b - a;
        if (i < e.line) { out[n++] = L'\r'; out[n++] = L'\n'; }
    }
    out[n] = 0;
    return out;
}
