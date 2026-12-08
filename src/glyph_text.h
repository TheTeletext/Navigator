/*
 * glyph_text.h - draw and measure UTF-16 text in the selected font, taking
 *                the letters that font lacks from another one.
 *
 * Why (2026-12-06, docs/2026-12-06_DICT_Phase2_Navigator_Client.md): the
 * Gopher tab and the Dictionary tab are set in the embedded Ubuntu Mono,
 * which has no letters for most of the International Phonetic Alphabet, so
 * a dictionary's pronunciations came out as boxes. Consolas (in Windows
 * since Vista) has them all; Segoe UI Symbol (since Windows 7) has most of the
 * few mathematical signs Consolas lacks.
 *
 * The fixed pitch is kept: the Consolas size is the largest whose cell is
 * no wider than the selected font's, and a borrowed letter advances by
 * exactly one cell of the selected font (a combining mark by none). With
 * Ubuntu Mono at 22 px (an 11 px cell) that is Consolas at 20 px, whose
 * own cell is also 11 px.
 *
 * Chinese, Japanese and Korean (2026-12-07,
 * docs/2026-12-07_DICT_Navigator_SiteList_and_Scripts.md): Microsoft
 * JhengHei, which holds every character of Big5 and of Shift JIS; what it
 * lacks of the simplified characters from Microsoft YaHei, Korean from
 * Malgun Gothic, the rare characters of plane 2 from SimSun-ExtB. All are in
 * every Windows 10 and 11. Such a character takes TWO cells.
 *
 * A string that needs no borrowed letter is drawn by one TextOutW call, as
 * before; so is one with letters none of the fonts has (Hebrew, Arabic),
 * which are left to Windows.
 *
 * The font is the one selected into the DC. UI thread only.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * This file is part of Teletext Navigator.
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 */
#ifndef GLYPH_TEXT_H
#define GLYPH_TEXT_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

/* Draw n characters at x,y (the top left, as TextOutW); returns the width. */
int  gt_text_out(HDC dc, int x, int y, const wchar_t *s, int n);
/* The width gt_text_out would take. */
int  gt_text_width(HDC dc, const wchar_t *s, int n);
/* Each character's advance, n of them. */
void gt_advances(HDC dc, const wchar_t *s, int n, int *dx);

/* 1 when some letter of the string has to be borrowed. */
int  gt_borrows(HDC dc, const wchar_t *s, int n);
/* Draw on one line, centred in the height of r, cut with "..." at its right
 * edge. */
void gt_text_ellipsis(HDC dc, const RECT *r, const wchar_t *s, int n);

#endif /* GLYPH_TEXT_H */
