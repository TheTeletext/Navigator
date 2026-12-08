/*
 * gemini_style.h - the Gemini tab's modern lavender look: palette, fonts
 * and the small GDI+ drawing kit (gemini_paint.c).
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 *
 * Navigator 2.1 (2026-11-30, docs/2026-11-30_NAVIGATOR_21_GEMINI_RESTYLE.md).
 * The Gemini tab is a DELIBERATE modern exception to Navigator's Windows
 * 3.1 skin, because Gemini is a 2019 protocol (publisher's decision). Its
 * page, toolbar, scroll bar and dialogs are drawn here; nothing shared with
 * the Win 3.1 tabs is changed. Reference: refshots/ref63 (the look).
 * Fonts: Segoe UI; Cascadia Mono when installed, else Consolas. Nothing
 * is bundled.
 */
#ifndef GEMINI_STYLE_H
#define GEMINI_STYLE_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The palette (publisher's values first, the rest in the same family). */
#define GM_SURFACE      RGB(0xe8, 0xe6, 0xf6)   /* the page              */
#define GM_BAND         RGB(0x6a, 0x5a, 0xcd)   /* # title band, accents */
#define GM_BAND_SUB     RGB(0xdc, 0xd6, 0xff)   /* subtitle in the band  */
#define GM_H2           RGB(0x5a, 0x3f, 0xd4)
#define GM_H3           RGB(0x6f, 0x63, 0xcf)
#define GM_TEXT         RGB(0x2e, 0x2a, 0x46)
#define GM_TEXT_SOFT    RGB(0x6b, 0x65, 0x8c)   /* secondary text        */
#define GM_TEXT_OFF     RGB(0xb0, 0xab, 0xc8)   /* disabled              */
#define GM_BTN          RGB(0xee, 0xec, 0xfa)   /* a link button         */
#define GM_BTN_HOVER    RGB(0xf6, 0xf5, 0xfd)
#define GM_BTN_PRESS    RGB(0xdf, 0xdb, 0xf3)
#define GM_BTN_EDGE     RGB(0xd2, 0xcd, 0xee)
#define GM_SHADOW       RGB(0xc6, 0xc0, 0xe6)
#define GM_QUOTE_BG     RGB(0xef, 0xed, 0xfb)
#define GM_QUOTE_BAR    RGB(0x8a, 0x7a, 0xe0)
#define GM_QUOTE_TEXT   RGB(0x4a, 0x44, 0x66)
#define GM_SEL_BG       RGB(0x6a, 0x5a, 0xcd)
#define GM_SEL_TEXT     RGB(0xff, 0xff, 0xff)
#define GM_BAR          RGB(0xf4, 0xf3, 0xfc)   /* the toolbar            */
#define GM_BAR_EDGE     RGB(0xd9, 0xd5, 0xef)
#define GM_HOT          RGB(0xe4, 0xe0, 0xf7)   /* a toolbar button, hover */
#define GM_HOT_PRESS    RGB(0xd6, 0xd0, 0xf2)
#define GM_FIELD_EDGE   RGB(0xc9, 0xc3, 0xea)
#define GM_THUMB        RGB(0xb9, 0xb2, 0xe3)   /* scroll bar thumb       */
#define GM_THUMB_HOT    RGB(0x8f, 0x84, 0xd6)
#define GM_WEB          RGB(0x4a, 0x86, 0xd8)   /* the web tag            */
#define GM_GOPHER       RGB(0xc9, 0x86, 0x1a)   /* the gopher tag         */
#define GM_WHITE        RGB(0xff, 0xff, 0xff)

/* Fonts: CreateFont with a face the system does not have silently gives
 * another face, so the mono face is chosen by asking first. */
HFONT gm_font(int px, int weight, int italic, int mono);   /* cached, never delete */
const wchar_t *gm_mono_face(void);                        /* "Cascadia Mono" or "Consolas" */

/* The GDI+ kit (gemini_paint.c): anti-aliased shapes on any HDC. */
void gm_fill_round(HDC dc, const RECT *r, int radius, COLORREF c, int alpha);
void gm_stroke_round(HDC dc, const RECT *r, int radius, COLORREF c, float width);
/* a raised (or pressed) soft-shadowed card */
void gm_card(HDC dc, const RECT *r, int radius, COLORREF fill, int raised, int pressed);
/* the link coins: GM_COIN_* */
enum { GM_COIN_GEMINI = 0, GM_COIN_WEB, GM_COIN_GOPHER, GM_COIN_OTHER };
void gm_coin(HDC dc, int cx, int cy, int r, int kind);
/* toolbar glyphs, 20 x 20 at x, y: GM_GLYPH_* */
enum { GM_GLYPH_BACK = 0, GM_GLYPH_FORWARD, GM_GLYPH_STOP, GM_GLYPH_HOME,
       GM_GLYPH_SITES, GM_GLYPH_GOTO, GM_GLYPH_INFO, GM_GLYPH_KEY };
void gm_glyph(HDC dc, int kind, int x, int y, COLORREF c);
/* a busy ring: an arc at angle (degrees) */
void gm_spinner(HDC dc, int cx, int cy, int r, int angle, COLORREF c, int busy);
void gm_dot(HDC dc, int cx, int cy, int r, COLORREF c);

#ifdef __cplusplus
}
#endif
#endif /* GEMINI_STYLE_H */
