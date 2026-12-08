/*
 * gemini_paint.c - the Gemini tab's drawing kit: fonts and anti-aliased
 * shapes through the GDI+ flat API (declared here, as suite_logo.c does,
 * to keep <gdiplus.h> out). See gemini_style.h.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 */
#include "gemini_style.h"

#include <math.h>
#include <string.h>

typedef struct { UINT32 v; void *cb; BOOL nothread; BOOL nocodecs; } GmGdipIn;
typedef struct { INT X, Y; } GmPoint;
typedef struct { float X, Y; } GmPointF;

extern int WINAPI GdiplusStartup(ULONG_PTR *token, const GmGdipIn *in, void *out);
extern int WINAPI GdipCreateFromHDC(HDC hdc, void **g);
extern int WINAPI GdipDeleteGraphics(void *g);
extern int WINAPI GdipSetSmoothingMode(void *g, int mode);
extern int WINAPI GdipSetPixelOffsetMode(void *g, int mode);
extern int WINAPI GdipCreatePath(int fill_mode, void **path);
extern int WINAPI GdipDeletePath(void *path);
extern int WINAPI GdipAddPathArc(void *path, float x, float y, float w, float h, float start, float sweep);
extern int WINAPI GdipClosePathFigure(void *path);
extern int WINAPI GdipCreateSolidFill(DWORD argb, void **brush);
extern int WINAPI GdipCreateLineBrush(const GmPointF *p1, const GmPointF *p2, DWORD c1, DWORD c2, int wrap, void **brush);
extern int WINAPI GdipDeleteBrush(void *brush);
extern int WINAPI GdipFillPath(void *g, void *brush, void *path);
extern int WINAPI GdipCreatePen1(DWORD argb, float width, int unit, void **pen);
extern int WINAPI GdipDeletePen(void *pen);
extern int WINAPI GdipSetPenStartCap(void *pen, int cap);
extern int WINAPI GdipSetPenEndCap(void *pen, int cap);
extern int WINAPI GdipSetPenLineJoin(void *pen, int join);
extern int WINAPI GdipDrawPath(void *g, void *pen, void *path);
extern int WINAPI GdipFillEllipse(void *g, void *brush, float x, float y, float w, float h);
extern int WINAPI GdipDrawEllipse(void *g, void *pen, float x, float y, float w, float h);
extern int WINAPI GdipDrawLine(void *g, void *pen, float x1, float y1, float x2, float y2);
extern int WINAPI GdipDrawLines(void *g, void *pen, const GmPointF *pts, int n);
extern int WINAPI GdipDrawArc(void *g, void *pen, float x, float y, float w, float h, float start, float sweep);
extern int WINAPI GdipFillRectangle(void *g, void *brush, float x, float y, float w, float h);

#define SMOOTH_AA     4      /* SmoothingModeAntiAlias        */
#define OFFSET_HALF   4      /* PixelOffsetModeHalf           */
#define CAP_ROUND     2      /* LineCapRound                  */
#define JOIN_ROUND    2      /* LineJoinRound                 */

static ULONG_PTR g_tok;
static int g_up = -1;

static void *gfx(HDC dc)
{
    void *g = NULL;
    if (g_up < 0) {
        GmGdipIn in;
        memset(&in, 0, sizeof in);
        in.v = 1;
        g_up = (GdiplusStartup(&g_tok, &in, NULL) == 0);
    }
    if (!g_up || GdipCreateFromHDC(dc, &g) != 0) return NULL;
    GdipSetSmoothingMode(g, SMOOTH_AA);
    GdipSetPixelOffsetMode(g, OFFSET_HALF);
    return g;
}

static DWORD argb(COLORREF c, int a)
{
    return ((DWORD)(a & 255) << 24) | ((DWORD)GetRValue(c) << 16) | ((DWORD)GetGValue(c) << 8) | GetBValue(c);
}

static void *round_path(float x, float y, float w, float h, float r)
{
    void *p = NULL;
    float d = r * 2;
    if (d > w) d = w;
    if (d > h) d = h;
    if (GdipCreatePath(0, &p) != 0) return NULL;
    if (d <= 0.5f) {
        GdipAddPathArc(p, x, y, 0.01f, 0.01f, 180, 90);
        GdipAddPathArc(p, x + w, y, 0.01f, 0.01f, 270, 90);
        GdipAddPathArc(p, x + w, y + h, 0.01f, 0.01f, 0, 90);
        GdipAddPathArc(p, x, y + h, 0.01f, 0.01f, 90, 90);
    } else {
        GdipAddPathArc(p, x, y, d, d, 180, 90);
        GdipAddPathArc(p, x + w - d, y, d, d, 270, 90);
        GdipAddPathArc(p, x + w - d, y + h - d, d, d, 0, 90);
        GdipAddPathArc(p, x, y + h - d, d, d, 90, 90);
    }
    GdipClosePathFigure(p);
    return p;
}

void gm_fill_round(HDC dc, const RECT *r, int radius, COLORREF c, int alpha)
{
    void *g = gfx(dc), *p, *b = NULL;
    if (!g) { HBRUSH hb = CreateSolidBrush(c); FillRect(dc, r, hb); DeleteObject(hb); return; }
    p = round_path((float)r->left, (float)r->top, (float)(r->right - r->left), (float)(r->bottom - r->top), (float)radius);
    if (p && GdipCreateSolidFill(argb(c, alpha), &b) == 0) { GdipFillPath(g, b, p); GdipDeleteBrush(b); }
    if (p) GdipDeletePath(p);
    GdipDeleteGraphics(g);
}

void gm_stroke_round(HDC dc, const RECT *r, int radius, COLORREF c, float width)
{
    void *g = gfx(dc), *p, *pen = NULL;
    float o = width / 2;
    if (!g) return;
    p = round_path(r->left + o, r->top + o, r->right - r->left - width, r->bottom - r->top - width, (float)radius);
    if (p && GdipCreatePen1(argb(c, 255), width, 0, &pen) == 0) { GdipDrawPath(g, pen, p); GdipDeletePen(pen); }
    if (p) GdipDeletePath(p);
    GdipDeleteGraphics(g);
}

void gm_card(HDC dc, const RECT *r, int radius, COLORREF fill, int raised, int pressed)
{
    RECT s = *r;
    if (pressed) {
        gm_fill_round(dc, r, radius, fill, 255);
        s.bottom = s.top + 3;                          /* an inner shadow at the top */
        {
            RECT in = *r;
            InflateRect(&in, -1, -1);
            gm_stroke_round(dc, &in, radius, GM_SHADOW, 1.5f);
        }
        return;
    }
    /* a soft shadow: three translucent layers down and to the right */
    {
        int k, depth = raised ? 4 : 3;
        for (k = depth; k >= 1; k--) {
            RECT sh = *r;
            OffsetRect(&sh, k / 2 + 1, k);
            gm_fill_round(dc, &sh, radius + 1, GM_SHADOW, raised ? 70 : 60);
        }
    }
    gm_fill_round(dc, r, radius, fill, 255);
    /* a light edge at the top and left, the card's own edge round it */
    gm_stroke_round(dc, r, radius, GM_BTN_EDGE, 1.0f);
    {
        void *g = gfx(dc), *pen = NULL;
        if (g) {
            if (GdipCreatePen1(argb(GM_WHITE, 220), 1.2f, 0, &pen) == 0) {
                GdipDrawLine(g, pen, (float)r->left + radius, (float)r->top + 1.2f,
                             (float)r->right - radius, (float)r->top + 1.2f);
                GdipDeletePen(pen);
            }
            GdipDeleteGraphics(g);
        }
    }
}

static void coin_body(void *g, float cx, float cy, float r, COLORREF top, COLORREF bottom, COLORREF rim)
{
    GmPointF a, b;
    void *br = NULL, *pen = NULL;
    a.X = cx; a.Y = cy - r; b.X = cx; b.Y = cy + r;
    if (GdipCreateLineBrush(&a, &b, argb(top, 255), argb(bottom, 255), 0, &br) == 0) {
        GdipFillEllipse(g, br, cx - r, cy - r, 2 * r, 2 * r);
        GdipDeleteBrush(br);
    }
    if (GdipCreatePen1(argb(rim, 255), 1.2f, 0, &pen) == 0) {
        GdipDrawEllipse(g, pen, cx - r + 0.6f, cy - r + 0.6f, 2 * r - 1.2f, 2 * r - 1.2f);
        GdipDeletePen(pen);
    }
    /* the 3D shine: a soft highlight in the upper half */
    if (GdipCreateSolidFill(argb(GM_WHITE, 70), &br) == 0) {
        GdipFillEllipse(g, br, cx - r * 0.62f, cy - r * 0.86f, r * 1.24f, r * 0.8f);
        GdipDeleteBrush(br);
    }
}

void gm_coin(HDC dc, int icx, int icy, int ir, int kind)
{
    void *g = gfx(dc), *pen = NULL;
    float cx = (float)icx, cy = (float)icy, r = (float)ir;
    if (!g) return;
    switch (kind) {
    case GM_COIN_WEB:
        coin_body(g, cx, cy, r, RGB(0x9c, 0xc4, 0xf2), RGB(0x3d, 0x7a, 0xd0), RGB(0x2f, 0x62, 0xb0));
        if (GdipCreatePen1(argb(GM_WHITE, 235), 1.5f, 0, &pen) == 0) {
            GdipDrawEllipse(g, pen, cx - r * 0.58f, cy - r * 0.58f, r * 1.16f, r * 1.16f);
            GdipDrawEllipse(g, pen, cx - r * 0.25f, cy - r * 0.58f, r * 0.5f, r * 1.16f);
            GdipDrawLine(g, pen, cx - r * 0.58f, cy, cx + r * 0.58f, cy);
            GdipDeletePen(pen);
        }
        break;
    case GM_COIN_GOPHER:
        coin_body(g, cx, cy, r, RGB(0xf8, 0xd9, 0x8c), RGB(0xd0, 0x8e, 0x22), RGB(0xa8, 0x6c, 0x10));
        if (GdipCreatePen1(argb(RGB(0x5a, 0x34, 0x06), 255), 2.2f, 0, &pen) == 0) {
            /* a "G": an open ring and its bar */
            GdipSetPenStartCap(pen, CAP_ROUND); GdipSetPenEndCap(pen, CAP_ROUND);
            GdipDrawArc(g, pen, cx - r * 0.45f, cy - r * 0.45f, r * 0.9f, r * 0.9f, 40, 280);
            GdipDrawLine(g, pen, cx + r * 0.05f, cy + r * 0.05f, cx + r * 0.42f, cy + r * 0.05f);
            GdipDeletePen(pen);
        }
        break;
    case GM_COIN_OTHER:
        coin_body(g, cx, cy, r, RGB(0xd8, 0xd5, 0xe6), RGB(0x9a, 0x95, 0xb4), RGB(0x80, 0x7b, 0x9c));
        if (GdipCreatePen1(argb(GM_WHITE, 240), 2.0f, 0, &pen) == 0) {
            GdipSetPenStartCap(pen, CAP_ROUND); GdipSetPenEndCap(pen, CAP_ROUND);
            GdipDrawLine(g, pen, cx - r * 0.35f, cy, cx + r * 0.35f, cy);
            GdipDeletePen(pen);
        }
        break;
    default: {                                         /* gemini: the violet chevron coin */
        GmPointF ch[3];
        coin_body(g, cx, cy, r, RGB(0xc9, 0xbf, 0xf7), RGB(0x8a, 0x76, 0xe6), RGB(0x6a, 0x5a, 0xcd));
        if (GdipCreatePen1(argb(RGB(0x3b, 0x2a, 0x8f), 255), 2.2f, 0, &pen) == 0) {
            GdipSetPenStartCap(pen, CAP_ROUND); GdipSetPenEndCap(pen, CAP_ROUND); GdipSetPenLineJoin(pen, JOIN_ROUND);
            ch[0].X = cx - r * 0.14f; ch[0].Y = cy - r * 0.32f;
            ch[1].X = cx + r * 0.2f;  ch[1].Y = cy;
            ch[2].X = cx - r * 0.14f; ch[2].Y = cy + r * 0.32f;
            GdipDrawLines(g, pen, ch, 3);
            GdipDeletePen(pen);
        }
    }
    }
    GdipDeleteGraphics(g);
}

void gm_glyph(HDC dc, int kind, int x, int y, COLORREF c)
{
    void *g = gfx(dc), *pen = NULL, *br = NULL;
    float X = (float)x, Y = (float)y;
    GmPointF p[6];
    if (!g) return;
    if (GdipCreatePen1(argb(c, 255), 1.9f, 0, &pen) != 0) { GdipDeleteGraphics(g); return; }
    GdipSetPenStartCap(pen, CAP_ROUND); GdipSetPenEndCap(pen, CAP_ROUND); GdipSetPenLineJoin(pen, JOIN_ROUND);
    switch (kind) {
    case GM_GLYPH_BACK:
    case GM_GLYPH_FORWARD: {
        float s = (kind == GM_GLYPH_BACK) ? 1.0f : -1.0f, cx = X + 10;
        GdipDrawLine(g, pen, cx + s * 7, Y + 10, cx - s * 7, Y + 10);
        p[0].X = cx - s * 1; p[0].Y = Y + 4; p[1].X = cx - s * 7; p[1].Y = Y + 10; p[2].X = cx - s * 1; p[2].Y = Y + 16;
        GdipDrawLines(g, pen, p, 3);
        break;
    }
    case GM_GLYPH_STOP:
        GdipDrawEllipse(g, pen, X + 2, Y + 2, 16, 16);
        GdipDrawLine(g, pen, X + 7, Y + 7, X + 13, Y + 13);
        GdipDrawLine(g, pen, X + 13, Y + 7, X + 7, Y + 13);
        break;
    case GM_GLYPH_HOME:
        p[0].X = X + 2;  p[0].Y = Y + 10; p[1].X = X + 10; p[1].Y = Y + 3; p[2].X = X + 18; p[2].Y = Y + 10;
        GdipDrawLines(g, pen, p, 3);
        p[0].X = X + 5;  p[0].Y = Y + 8;  p[1].X = X + 5;  p[1].Y = Y + 17; p[2].X = X + 15; p[2].Y = Y + 17;
        p[3].X = X + 15; p[3].Y = Y + 8;
        GdipDrawLines(g, pen, p, 4);
        GdipDrawLine(g, pen, X + 10, Y + 17, X + 10, Y + 13);
        break;
    case GM_GLYPH_SITES:                               /* a bookmark ribbon */
        p[0].X = X + 5;  p[0].Y = Y + 2;  p[1].X = X + 15; p[1].Y = Y + 2;  p[2].X = X + 15; p[2].Y = Y + 18;
        p[3].X = X + 10; p[3].Y = Y + 13; p[4].X = X + 5;  p[4].Y = Y + 18; p[5].X = X + 5;  p[5].Y = Y + 2;
        GdipDrawLines(g, pen, p, 6);
        break;
    case GM_GLYPH_GOTO:                                /* an arrow into a frame */
        p[0].X = X + 9;  p[0].Y = Y + 3;  p[1].X = X + 17; p[1].Y = Y + 3;  p[2].X = X + 17; p[2].Y = Y + 17;
        p[3].X = X + 9;  p[3].Y = Y + 17;
        GdipDrawLines(g, pen, p, 4);
        GdipDrawLine(g, pen, X + 2, Y + 10, X + 12, Y + 10);
        p[0].X = X + 8;  p[0].Y = Y + 6;  p[1].X = X + 12; p[1].Y = Y + 10; p[2].X = X + 8;  p[2].Y = Y + 14;
        GdipDrawLines(g, pen, p, 3);
        break;
    case GM_GLYPH_INFO:
        GdipDrawEllipse(g, pen, X + 2, Y + 2, 16, 16);
        GdipDrawLine(g, pen, X + 10, Y + 9, X + 10, Y + 14);
        if (GdipCreateSolidFill(argb(c, 255), &br) == 0) { GdipFillEllipse(g, br, X + 8.9f, Y + 5, 2.2f, 2.2f); GdipDeleteBrush(br); }
        break;
    case GM_GLYPH_KEY:
        GdipDrawEllipse(g, pen, X + 2, Y + 6, 8, 8);
        GdipDrawLine(g, pen, X + 10, Y + 10, X + 18, Y + 10);
        GdipDrawLine(g, pen, X + 15, Y + 10, X + 15, Y + 13);
        GdipDrawLine(g, pen, X + 18, Y + 10, X + 18, Y + 13);
        break;
    }
    GdipDeletePen(pen);
    GdipDeleteGraphics(g);
}

void gm_spinner(HDC dc, int cx, int cy, int r, int angle, COLORREF c, int busy)
{
    void *g = gfx(dc), *pen = NULL;
    if (!g) return;
    if (GdipCreatePen1(argb(c, busy ? 60 : 45), 3.0f, 0, &pen) == 0) {
        GdipDrawEllipse(g, pen, (float)(cx - r), (float)(cy - r), (float)(2 * r), (float)(2 * r));
        GdipDeletePen(pen);
    }
    if (busy && GdipCreatePen1(argb(c, 255), 3.0f, 0, &pen) == 0) {
        GdipSetPenStartCap(pen, CAP_ROUND); GdipSetPenEndCap(pen, CAP_ROUND);
        GdipDrawArc(g, pen, (float)(cx - r), (float)(cy - r), (float)(2 * r), (float)(2 * r), (float)angle, 100);
        GdipDeletePen(pen);
    }
    GdipDeleteGraphics(g);
}

void gm_dot(HDC dc, int cx, int cy, int r, COLORREF c)
{
    void *g = gfx(dc), *br = NULL;
    if (!g) return;
    if (GdipCreateSolidFill(argb(c, 255), &br) == 0) {
        GdipFillEllipse(g, br, (float)(cx - r), (float)(cy - r), (float)(2 * r), (float)(2 * r));
        GdipDeleteBrush(br);
    }
    GdipDeleteGraphics(g);
}

/* ------------------------------------------------------------------ */
/* Fonts.                                                              */
/* ------------------------------------------------------------------ */

static int CALLBACK face_found(const LOGFONTW *lf, const TEXTMETRICW *tm, DWORD t, LPARAM l)
{
    (void)lf; (void)tm; (void)t;
    *(int *)l = 1;
    return 0;
}

const wchar_t *gm_mono_face(void)
{
    static const wchar_t *face = NULL;
    if (!face) {
        LOGFONTW lf;
        int found = 0;
        HDC dc = GetDC(NULL);
        memset(&lf, 0, sizeof lf);
        lf.lfCharSet = DEFAULT_CHARSET;
        lstrcpyW(lf.lfFaceName, L"Cascadia Mono");
        EnumFontFamiliesExW(dc, &lf, face_found, (LPARAM)&found, 0);
        ReleaseDC(NULL, dc);
        face = found ? L"Cascadia Mono" : L"Consolas";
    }
    return face;
}

HFONT gm_font(int px, int weight, int italic, int mono)
{
    static struct { int px, weight, italic, mono; HFONT f; } cache[40];
    static int n;
    int i;
    for (i = 0; i < n; i++)
        if (cache[i].px == px && cache[i].weight == weight && cache[i].italic == italic && cache[i].mono == mono)
            return cache[i].f;
    {
        HFONT f = CreateFontW(-px, 0, 0, 0, weight, italic, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                              mono ? (FIXED_PITCH | FF_MODERN) : (VARIABLE_PITCH | FF_SWISS),
                              mono ? gm_mono_face() : L"Segoe UI");
        if (n < (int)(sizeof cache / sizeof cache[0])) {
            cache[n].px = px; cache[n].weight = weight; cache[n].italic = italic; cache[n].mono = mono; cache[n].f = f;
            n++;
        }
        return f;
    }
}
