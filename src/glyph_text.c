/*
 * glyph_text.c - text with borrowed letters. See glyph_text.h.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * This file is part of Teletext Navigator.
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 */
#include "glyph_text.h"
#include <stdlib.h>
#include <string.h>

/* Where a character comes from. */
enum { GT_UNKNOWN = 0, GT_OWN, GT_NONE, GT_FB };     /* GT_FB + k: g_faces[k] */

/* The fonts letters are borrowed from, in the order they are asked. Each is
 * sized so that its probe character is no wider than that many cells. */
static const struct { const wchar_t *face; wchar_t probe; int cells; } g_faces[] = {
    { L"Consolas",           L'x',   1 },
    { L"Segoe UI Symbol",    L'x',   1 },
    { L"Microsoft JhengHei", 0x66F8, 2 },
    { L"Microsoft YaHei",    0x66F8, 2 },
    { L"Malgun Gothic",      0xAC00, 2 },
    { L"SimSun-ExtB",        L'x',   1 },       /* surrogate pairs of plane 2 only */
};
#define GT_FACES     ((int)(sizeof g_faces / sizeof g_faces[0]))
#define GT_FACE_EXTB (GT_FACES - 1)

typedef struct {
    LOGFONTW       lf;            /* the selected font this slot serves */
    HFONT          fb[GT_FACES];
    int            ascent, fb_ascent[GT_FACES];
    int            cell;          /* the selected font's 'x' */
    int            fixed;
    unsigned char  cls[65536];
    unsigned char  adv[65536];    /* for GT_OWN and the borrowed letters */
} gt_slot;

#define GT_SLOTS 6
static gt_slot *g_slots[GT_SLOTS];
static int      g_next;

static int is_combining(wchar_t c) { return c >= 0x0300 && c <= 0x036F; }
static int is_high(wchar_t c) { return c >= 0xD800 && c <= 0xDBFF; }
static int is_low(wchar_t c)  { return c >= 0xDC00 && c <= 0xDFFF; }
/* the high half of a character in plane 2 (the rare ideographs) */
static int is_plane2(wchar_t c) { return c >= 0xD840 && c <= 0xD87F; }

static int char_width(HDC dc, wchar_t c)
{
    SIZE s;
    return GetTextExtentPoint32W(dc, &c, 1, &s) ? s.cx : 0;
}

static HFONT make_fallback(HDC dc, const LOGFONTW *lf, const wchar_t *face, wchar_t probe,
                           int max_width, int *ascent)
{
    LOGFONTW   w = *lf;
    TEXTMETRICW tm;
    HFONT      f = NULL;
    HGDIOBJ    old = GetCurrentObject(dc, OBJ_FONT);
    int        h = lf->lfHeight < 0 ? -lf->lfHeight : (lf->lfHeight ? lf->lfHeight : 16);
    w.lfWidth = 0;
    w.lfCharSet = DEFAULT_CHARSET;
    wcsncpy(w.lfFaceName, face, LF_FACESIZE - 1);
    w.lfFaceName[LF_FACESIZE - 1] = 0;
    for (; h >= 6; h--) {
        w.lfHeight = -h;
        f = CreateFontIndirectW(&w);
        if (!f) break;
        SelectObject(dc, f);
        if (max_width <= 0 || char_width(dc, probe) <= max_width) break;
        SelectObject(dc, old);
        DeleteObject(f);
        f = NULL;
    }
    if (f) {
        wchar_t real[LF_FACESIZE];
        GetTextMetricsW(dc, &tm);
        *ascent = tm.tmAscent;
        GetTextFaceW(dc, LF_FACESIZE, real);
        SelectObject(dc, old);
        if (_wcsicmp(real, face) != 0) {         /* not on this PC: Windows gave another */
            DeleteObject(f);
            f = NULL;
        }
    }
    return f;
}

static gt_slot *slot_for(HDC dc)
{
    LOGFONTW    lf;
    TEXTMETRICW tm;
    gt_slot    *s;
    int         i;
    HGDIOBJ     f = GetCurrentObject(dc, OBJ_FONT);
    memset(&lf, 0, sizeof lf);
    if (!f || !GetObjectW(f, sizeof lf, &lf)) return NULL;
    for (i = 0; i < GT_SLOTS; i++)
        if (g_slots[i] && g_slots[i]->lf.lfHeight == lf.lfHeight &&
            g_slots[i]->lf.lfWeight == lf.lfWeight && g_slots[i]->lf.lfItalic == lf.lfItalic &&
            wcscmp(g_slots[i]->lf.lfFaceName, lf.lfFaceName) == 0)
            return g_slots[i];
    s = (gt_slot *)calloc(1, sizeof *s);
    if (!s) return NULL;
    s->lf = lf;
    GetTextMetricsW(dc, &tm);
    s->ascent = tm.tmAscent;
    s->fixed  = !(tm.tmPitchAndFamily & TMPF_FIXED_PITCH);   /* the bit means variable */
    s->cell   = char_width(dc, L'x');
    for (i = 0; i < GT_FACES; i++)
        s->fb[i] = make_fallback(dc, &lf, g_faces[i].face, g_faces[i].probe,
                                 s->fixed ? g_faces[i].cells * s->cell : 0, &s->fb_ascent[i]);
    i = g_next;
    g_next = (g_next + 1) % GT_SLOTS;
    if (g_slots[i]) {
        int k;
        for (k = 0; k < GT_FACES; k++) if (g_slots[i]->fb[k]) DeleteObject(g_slots[i]->fb[k]);
        free(g_slots[i]);
    }
    g_slots[i] = s;
    return s;
}

static int has_glyph(HDC dc, wchar_t c)
{
    WORD g = 0xFFFF;
    return GetGlyphIndicesW(dc, &c, 1, &g, GGI_MARK_NONEXISTING_GLYPHS) == 1 && g != 0xFFFF;
}

static int class_of(HDC dc, gt_slot *s, wchar_t c)
{
    HGDIOBJ old;
    int k, w;
    if (s->cls[c]) return s->cls[c];
    if (is_high(c) || is_low(c)) return s->cls[c] = GT_NONE;      /* classify() pairs them */
    if (c < 0x80 || has_glyph(dc, c)) {
        w = char_width(dc, c);
        s->adv[c] = (unsigned char)(w > 255 ? 255 : w);
        return s->cls[c] = GT_OWN;
    }
    for (k = 0; k < GT_FACE_EXTB; k++) {
        if (!s->fb[k]) continue;
        old = SelectObject(dc, s->fb[k]);
        if (has_glyph(dc, c)) {
            w = is_combining(c) ? 0 : char_width(dc, c);
            SelectObject(dc, old);
            if (s->fixed && w) w = w > s->cell + 2 ? 2 * s->cell : s->cell;
            s->adv[c] = (unsigned char)(w > 255 ? 255 : w);
            return s->cls[c] = (unsigned char)(GT_FB + k);
        }
        SelectObject(dc, old);
    }
    return s->cls[c] = GT_NONE;
}

/* The classes of a string; returns 1 when some letter is borrowed. */
static int classify(HDC dc, gt_slot *s, const wchar_t *t, int n, unsigned char *cls)
{
    int i, any = 0;
    for (i = 0; i < n; i++) {
        if (is_plane2(t[i]) && i + 1 < n && is_low(t[i + 1]) && s->fb[GT_FACE_EXTB]) {
            cls[i] = cls[i + 1] = GT_FB + GT_FACE_EXTB;
            i++;
            any = 1;
            continue;
        }
        cls[i] = (unsigned char)class_of(dc, s, t[i]);
        if (cls[i] >= GT_FB) any = 1;
        /* a borrowed mark sits on a letter of its own font */
        if (cls[i] == GT_FB && is_combining(t[i]) && i > 0 && cls[i - 1] == GT_OWN)
            cls[i - 1] = GT_FB;
    }
    return any;
}

/* One pass over the string: draws when draw is set, fills dx when given,
 * returns the width. */
static int run_text(HDC dc, int x, int y, const wchar_t *t, int n, int draw, int *dx)
{
    unsigned char  stack[512], *cls = stack;
    gt_slot       *s = n > 0 ? slot_for(dc) : NULL;
    int            i, j, k, x0 = x;
    SIZE           sz;

    if (n <= 0) return 0;
    if (n > (int)sizeof stack) cls = (unsigned char *)malloc((size_t)n);
    if (!s || !cls || !classify(dc, s, t, n, cls)) {      /* nothing borrowed: as before */
        if (cls != stack) free(cls);
        if (draw) TextOutW(dc, x, y, t, n);
        sz.cx = 0;
        if (dx) {
            GetTextExtentExPointW(dc, t, n, 0, NULL, dx, &sz);
            for (i = n - 1; i > 0; i--) dx[i] -= dx[i - 1];
        } else {
            GetTextExtentPoint32W(dc, t, n, &sz);
        }
        return sz.cx;
    }
    for (i = 0; i < n; i = j) {
        for (j = i + 1; j < n && cls[j] == cls[i]; j++) ;
        if (cls[i] == GT_OWN || cls[i] == GT_NONE) {
            if (draw) TextOutW(dc, x, y, t + i, j - i);
            if (dx) {
                GetTextExtentExPointW(dc, t + i, j - i, 0, NULL, dx + i, &sz);
                for (k = j - 1; k > i; k--) dx[k] -= dx[k - 1];
            } else {
                GetTextExtentPoint32W(dc, t + i, j - i, &sz);
            }
            x += sz.cx;
        } else {
            int     fb  = cls[i] - GT_FB;
            HGDIOBJ old = SelectObject(dc, s->fb[fb]);
            int     fy  = y + s->ascent - s->fb_ascent[fb];
            for (k = i; k < j; ) {                        /* a letter and its marks together */
                int m = k + 1, adv;
                while (m < j && (is_combining(t[m]) || is_low(t[m]))) m++;
                if (fb == GT_FACE_EXTB) {
                    GetTextExtentPoint32W(dc, t + k, m - k, &sz);
                    adv = s->fixed ? 2 * s->cell : sz.cx;
                } else {
                    adv = s->cls[t[k]] == GT_OWN ? s->cell : s->adv[t[k]];
                }
                if (draw) {
                    int nat = fb == GT_FACE_EXTB ? sz.cx : char_width(dc, t[k]);
                    int off = (s->fixed && adv > nat) ? (adv - nat) / 2 : 0;
                    TextOutW(dc, x + off, fy, t + k, m - k);
                }
                if (dx) {
                    int q;
                    dx[k] = adv;
                    for (q = k + 1; q < m; q++) dx[q] = 0;
                }
                x += adv;
                k = m;
            }
            SelectObject(dc, old);
        }
    }
    if (cls != stack) free(cls);
    return x - x0;
}

int gt_text_out(HDC dc, int x, int y, const wchar_t *s, int n)
{
    return run_text(dc, x, y, s, n, 1, NULL);
}

int gt_text_width(HDC dc, const wchar_t *s, int n)
{
    return run_text(dc, 0, 0, s, n, 0, NULL);
}

void gt_advances(HDC dc, const wchar_t *s, int n, int *dx)
{
    run_text(dc, 0, 0, s, n, 0, dx);
}

int gt_borrows(HDC dc, const wchar_t *s, int n)
{
    unsigned char  stack[512], *cls = stack;
    gt_slot       *slot = n > 0 ? slot_for(dc) : NULL;
    int            any;
    if (!slot) return 0;
    if (n > (int)sizeof stack && !(cls = (unsigned char *)malloc((size_t)n))) return 0;
    any = classify(dc, slot, s, n, cls);
    if (cls != stack) free(cls);
    return any;
}

void gt_text_ellipsis(HDC dc, const RECT *r, const wchar_t *s, int n)
{
    TEXTMETRICW tm;
    int         y, i, x = r->left, room = r->right - r->left, dots, *dx;
    GetTextMetricsW(dc, &tm);
    y = r->top + (r->bottom - r->top - tm.tmHeight) / 2;
    if (n <= 0) return;
    if (gt_text_width(dc, s, n) <= room) { gt_text_out(dc, x, y, s, n); return; }
    dx = (int *)malloc((size_t)n * sizeof *dx);
    if (!dx) return;
    gt_advances(dc, s, n, dx);
    dots = gt_text_width(dc, L"...", 3);
    for (i = 0; i < n && dx[i] + dots <= room; i++) { room -= dx[i]; }
    if (i > 0 && i < n && is_low(s[i])) i--;                 /* never half a pair */
    x += gt_text_out(dc, x, y, s, i);
    gt_text_out(dc, x, y, L"...", 3);
    free(dx);
}
