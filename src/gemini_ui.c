/*
 * gemini_ui.c - the Gemini tab's modern dialogs. See gemini_ui.h.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 *
 * Every part is painted here (no stock BUTTON, EDIT or #32770 dialog), so
 * the Win 3.1 hook that restyles stock controls never touches them.
 */
#include "gemini_ui.h"
#include "gemini_style.h"
#include "gemini_tofu.h"
#include "gemini_ident.h"
#include "suite_shell.h"

#include <windowsx.h>
#include <ctype.h>
#define COBJMACROS
#include <shobjidl.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DLG_CLASS   "NavGemDialog"
#define TEXT_CLASS  "NavGemText"
#define BTN_CLASS   "NavGemButton"
#define PINS_CLASS  "NavGemPins"

#define HEAD_H      42
#define PAD         20
#define BTN_H       34
#define BTN_W       96
#define ID_FORGET   3001
#define PIN_ROW_H   86
#define PIN_MAX     256

typedef struct {
    int  kind;               /* 0 message, 1 pins */
    wchar_t caption[128];
    int  result, done;
    int  def_id, cancel_id;
    HWND list, forget;
    gemini_tofu_entry pins[PIN_MAX];
    int  npins, sel, top;
    /* 2026-11-30 (the three dialogs): a one-line field (kinds 2 prompt,
     * 3 Save As), the card and the field's pill (client coords), the
     * site chips that fill the field, the Save As folder and result. */
    HWND field, folder_text;
    RECT card, pill;
    int  nchips;
    const char *chip_value[8];
    wchar_t text[2048];
    wchar_t dir[MAX_PATH];
    wchar_t path[MAX_PATH];
    /* 2026-11-30, identities: kinds 4 New Identity, 5 Use an Identity;
     * kind 1 (Settings) gains the identities list. */
    HWND ilist, idelete, year_btn[3], scope_btn[2];
    gemini_identity ids[32];
    char uses[32][160];
    int  nids, isel, itop;
    int  years, only_part, has_scope;
    char new_id[40];
    char exclude_id[40];
} gm_dlg;

#define ID_FIELD     2003
#define ID_FOLDER    2004
#define ID_CHIP0     3100
#define ID_CHGFOLDER 3201
#define ID_YEARS0    3301          /* 1, 5, 10 years                        */
#define ID_SCOPE0    3311          /* all of the site / only this part      */
#define ID_INEW      3321          /* New identity...                       */
#define ID_IDELETE   3322          /* Delete                                */
#define IDS_CLASS    "NavGemIds"
#define IDS_ROW_H    86

/* UTF-8 (else the ANSI code page) to a malloc'd wide string. */
static wchar_t *to_w(const char *s)
{
    int n;
    wchar_t *w;
    UINT cp = CP_UTF8;
    if (!s) s = "";
    n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, NULL, 0);
    if (n <= 0) { cp = CP_ACP; n = MultiByteToWideChar(CP_ACP, 0, s, -1, NULL, 0); }
    w = (wchar_t *)malloc((n + 1) * sizeof(wchar_t));
    if (w) MultiByteToWideChar(cp, 0, s, -1, w, n);
    return w;
}

/* ------------------------------------------------------------------ */
/* The button.                                                         */
/* ------------------------------------------------------------------ */

#define BF_PRIMARY 1
#define BF_HOT     2
#define BF_DOWN    4
#define BF_ONCARD  8          /* sits on the white card: paint its corners white */

static LRESULT CALLBACK BtnProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    LONG_PTR f = GetWindowLongPtrA(h, GWLP_USERDATA);
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT r, p;
        wchar_t t[64];
        HBRUSH bg = CreateSolidBrush((f & BF_ONCARD) ? GM_WHITE : GM_SURFACE);
        int en = IsWindowEnabled(h), prim = (f & BF_PRIMARY) != 0;
        COLORREF fill, text;
        GetClientRect(h, &r);
        FillRect(dc, &r, bg);
        DeleteObject(bg);
        p = r;
        InflateRect(&p, -1, -1);
        if (!en)        { fill = RGB(0xe2, 0xdf, 0xef); text = GM_TEXT_OFF; }
        else if (prim)  { fill = (f & BF_DOWN) ? RGB(0x55, 0x47, 0xb5) : (f & BF_HOT) ? RGB(0x7b, 0x6b, 0xde) : GM_BAND; text = GM_WHITE; }
        else            { fill = (f & BF_DOWN) ? GM_HOT_PRESS : (f & BF_HOT) ? GM_WHITE : GM_BAR; text = GM_BAND; }
        gm_fill_round(dc, &p, (r.bottom - r.top) / 2, fill, 255);
        if (!prim && en) gm_stroke_round(dc, &p, (r.bottom - r.top) / 2, GM_FIELD_EDGE, 1.0f);
        if (GetFocus() == h && en) { RECT fr = p; InflateRect(&fr, 1, 1); gm_stroke_round(dc, &fr, (r.bottom - r.top) / 2 + 1, GM_H2, 1.5f); }
        GetWindowTextW(h, t, 64);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, text);
        SelectObject(dc, gm_font(14, FW_SEMIBOLD, 0, 0));
        DrawTextW(dc, t, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_MOUSEMOVE:
        if (!(f & BF_HOT)) {
            TRACKMOUSEEVENT t;
            SetWindowLongPtrA(h, GWLP_USERDATA, f | BF_HOT);
            t.cbSize = sizeof t; t.dwFlags = TME_LEAVE; t.hwndTrack = h; t.dwHoverTime = 0;
            TrackMouseEvent(&t);
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_MOUSELEAVE:
        SetWindowLongPtrA(h, GWLP_USERDATA, f & ~(BF_HOT | BF_DOWN));
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_LBUTTONDOWN:
        SetWindowLongPtrA(h, GWLP_USERDATA, f | BF_DOWN);
        SetCapture(h);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_LBUTTONUP: {
        POINT pt;
        RECT r;
        int was = (f & BF_DOWN) != 0;
        ReleaseCapture();
        SetWindowLongPtrA(h, GWLP_USERDATA, f & ~BF_DOWN);
        InvalidateRect(h, NULL, FALSE);
        pt.x = GET_X_LPARAM(l); pt.y = GET_Y_LPARAM(l);
        GetClientRect(h, &r);
        if (was && PtInRect(&r, pt) && IsWindowEnabled(h))
            SendMessageA(GetParent(h), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(h), BN_CLICKED), (LPARAM)h);
        return 0;
    }
    case WM_ENABLE:
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}

static HWND mkbtn(HWND parent, int id, const wchar_t *label, int primary)
{
    HWND b = CreateWindowExW(0, L"" BTN_CLASS, label, WS_CHILD | WS_VISIBLE, 0, 0, BTN_W, BTN_H,
                             parent, (HMENU)(INT_PTR)id, GetModuleHandleA(NULL), NULL);
    SetWindowLongPtrA(b, GWLP_USERDATA, primary ? BF_PRIMARY : 0);
    return b;
}

static void register_once(void);

HWND gm_button(HWND parent, int id, const wchar_t *label, int flags)
{
    HWND b;
    register_once();
    b = mkbtn(parent, id, label, 0);
    SetWindowLongPtrA(b, GWLP_USERDATA, flags & (BF_PRIMARY | BF_ONCARD));
    return b;
}

/* A choice chip: the chosen one of a group is drawn primary. */
static void chip_set(HWND b, int on)
{
    LONG_PTR f = GetWindowLongPtrA(b, GWLP_USERDATA);
    f = on ? (f | BF_PRIMARY) : (f & ~BF_PRIMARY);
    SetWindowLongPtrA(b, GWLP_USERDATA, f);
    InvalidateRect(b, NULL, FALSE);
}

/* ------------------------------------------------------------------ */
/* The body text.                                                      */
/* ------------------------------------------------------------------ */

static LRESULT CALLBACK TextProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_ERASEBKGND) return 1;
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT r;
        int n = GetWindowTextLengthW(h);
        wchar_t *t = (wchar_t *)malloc((n + 1) * sizeof(wchar_t));
        HBRUSH bg = CreateSolidBrush(GM_WHITE);
        GetClientRect(h, &r);
        FillRect(dc, &r, bg);
        DeleteObject(bg);
        if (t) {
            GetWindowTextW(h, t, n + 1);
            SetBkMode(dc, TRANSPARENT);
            {   /* GWLP_USERDATA 1: the soft style (a hint, a folder) */
                int soft = (int)GetWindowLongPtrA(h, GWLP_USERDATA) == 1;
                SetTextColor(dc, soft ? GM_TEXT_SOFT : GM_TEXT);
                SelectObject(dc, gm_font(soft ? 13 : 14, FW_NORMAL, 0, 0));
                DrawTextW(dc, t, -1, &r, DT_WORDBREAK | DT_NOPREFIX | DT_EXPANDTABS |
                          (soft ? DT_PATH_ELLIPSIS : 0));
            }
            free(t);
        }
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}

/* ------------------------------------------------------------------ */
/* The pins list (Settings > Gemini...).                               */
/* ------------------------------------------------------------------ */

static void fp_pairs(const char *hex, int from, int count, wchar_t *out, size_t cap)
{
    size_t o = 0;
    int i;
    for (i = from; i < from + count && hex[2 * i] && o + 4 < cap; i++) {
        if (i > from) out[o++] = L':';
        out[o++] = (wchar_t)toupper((unsigned char)hex[2 * i]);
        out[o++] = (wchar_t)toupper((unsigned char)hex[2 * i + 1]);
    }
    out[o] = 0;
}

static void pins_set_text(gm_dlg *d)
{
    /* the list's window text: one line per pin, for test harnesses */
    size_t cap = 512 + (size_t)d->npins * 256, o = 0;
    char *s = (char *)malloc(cap);
    int i;
    if (!s) return;
    s[0] = 0;
    for (i = 0; i < d->npins; i++)
        o += _snprintf(s + o, cap - o - 1, "%s:%d | %s | %s\n", d->pins[i].host, d->pins[i].port,
                       d->pins[i].since, d->pins[i].key_hex);
    s[cap - 1] = 0;
    SetWindowTextA(d->list, s);
    free(s);
}

static void pins_reload(gm_dlg *d)
{
    d->npins = gemini_tofu_enum(d->pins, PIN_MAX);
    if (d->sel >= d->npins) d->sel = d->npins - 1;
    pins_set_text(d);
    EnableWindow(d->forget, d->sel >= 0 && !d->pins[d->sel].built_in);
    InvalidateRect(d->list, NULL, FALSE);
}

static void pins_ensure_visible(gm_dlg *d)
{
    RECT r;
    int vis;
    GetClientRect(d->list, &r);
    vis = r.bottom / PIN_ROW_H;
    if (vis < 1) vis = 1;
    if (d->sel < d->top) d->top = d->sel;
    if (d->sel >= d->top + vis) d->top = d->sel - vis + 1;
    if (d->top < 0) d->top = 0;
}

static void pins_paint(HWND h, gm_dlg *d)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT r;
    HDC mem;
    HBITMAP bmp;
    HGDIOBJ ob;
    int i, y;
    GetClientRect(h, &r);
    mem = CreateCompatibleDC(dc);
    bmp = CreateCompatibleBitmap(dc, r.right, r.bottom);
    ob = SelectObject(mem, bmp);
    {
        HBRUSH bg = CreateSolidBrush(GM_WHITE);
        FillRect(mem, &r, bg);
        DeleteObject(bg);
    }
    SetBkMode(mem, TRANSPARENT);
    for (i = d->top, y = 0; i < d->npins && y < r.bottom; i++, y += PIN_ROW_H) {
        const gemini_tofu_entry *e = &d->pins[i];
        RECT row, t;
        wchar_t w[300], fp[64];
        int sel = (i == d->sel);
        SetRect(&row, 4, y + 3, r.right - 4, y + PIN_ROW_H - 3);
        if (sel) gm_fill_round(mem, &row, 8, GM_HOT, 255);
        gm_glyph(mem, GM_GLYPH_KEY, 14, y + 12, e->built_in ? GM_BAND : GM_TEXT_SOFT);
        SelectObject(mem, gm_font(15, FW_SEMIBOLD, 0, 0));
        SetTextColor(mem, GM_TEXT);
        _snwprintf(w, 300, L"%hs%hs", e->host, e->port == 1965 ? "" : "");
        if (e->port != 1965) _snwprintf(w, 300, L"%hs:%d", e->host, e->port);
        w[299] = 0;
        SetRect(&t, 44, y + 10, r.right - 12, y + 30);
        DrawTextW(mem, w, -1, &t, DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(mem, gm_font(13, FW_NORMAL, 0, 0));
        SetTextColor(mem, e->built_in ? GM_BAND : GM_TEXT_SOFT);
        if (e->built_in) _snwprintf(w, 300, L"Built into Teletext Navigator");
        else _snwprintf(w, 300, L"Recorded %.10hs %.5hs UTC", e->since, strlen(e->since) >= 16 ? e->since + 11 : "");
        w[299] = 0;
        SetRect(&t, 44, y + 30, r.right - 12, y + 48);
        DrawTextW(mem, w, -1, &t, DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(mem, gm_font(12, FW_NORMAL, 0, 1));
        SetTextColor(mem, GM_TEXT);
        fp_pairs(e->key_hex, 0, 16, fp, 64);
        SetRect(&t, 44, y + 49, r.right - 12, y + 64);
        DrawTextW(mem, fp, -1, &t, DT_SINGLELINE | DT_NOPREFIX);
        fp_pairs(e->key_hex, 16, 16, fp, 64);
        SetRect(&t, 44, y + 64, r.right - 12, y + 80);
        DrawTextW(mem, fp, -1, &t, DT_SINGLELINE | DT_NOPREFIX);
    }
    if (!d->npins) {
        SelectObject(mem, gm_font(14, FW_NORMAL, 0, 0));
        SetTextColor(mem, GM_TEXT_SOFT);
        DrawTextW(mem, L"No certificates are recorded.", -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    BitBlt(dc, 0, 0, r.right, r.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, ob);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(h, &ps);
}

static LRESULT CALLBACK PinsProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    gm_dlg *d = (gm_dlg *)GetWindowLongPtrA(GetParent(h), GWLP_USERDATA);
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: if (d) pins_paint(h, d); else { PAINTSTRUCT ps; BeginPaint(h, &ps); EndPaint(h, &ps); } return 0;
    case WM_GETDLGCODE: return DLGC_WANTARROWS;
    case WM_LBUTTONDOWN:
        SetFocus(h);
        if (d) {
            int i = d->top + GET_Y_LPARAM(l) / PIN_ROW_H;
            if (i >= 0 && i < d->npins) d->sel = i;
            EnableWindow(d->forget, d->sel >= 0 && !d->pins[d->sel].built_in);
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_MOUSEWHEEL:
        if (d) {
            d->top -= GET_WHEEL_DELTA_WPARAM(w) / WHEEL_DELTA;
            if (d->top > d->npins - 1) d->top = d->npins - 1;
            if (d->top < 0) d->top = 0;
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_KEYDOWN:
        if (d && (w == VK_UP || w == VK_DOWN) && d->npins) {
            d->sel += (w == VK_DOWN) ? 1 : -1;
            if (d->sel < 0) d->sel = 0;
            if (d->sel >= d->npins) d->sel = d->npins - 1;
            pins_ensure_visible(d);
            EnableWindow(d->forget, !d->pins[d->sel].built_in);
            InvalidateRect(h, NULL, FALSE);
            return 0;
        }
        if (d && w == VK_DELETE) { SendMessageA(GetParent(h), WM_COMMAND, MAKEWPARAM(ID_FORGET, BN_CLICKED), 0); return 0; }
        break;
    }
    return DefWindowProcA(h, m, w, l);
}

/* ------------------------------------------------------------------ */
/* The identities list (Settings > Gemini..., Use an Identity).        */
/* ------------------------------------------------------------------ */

static void ids_set_text(gm_dlg *d)
{
    /* the list's window text: one line per identity, for test harnesses */
    size_t cap = 256 + (size_t)d->nids * 600, o = 0;
    char *s = (char *)malloc(cap);
    int i;
    if (!s) return;
    s[0] = 0;
    for (i = 0; i < d->nids; i++)
        o += _snprintf(s + o, cap - o - 1, "%s | %.10s | %.10s | %s | %s\n", d->ids[i].name, d->ids[i].created,
                       d->ids[i].expires, d->ids[i].fingerprint, d->uses[i][0] ? d->uses[i] : "-");
    s[cap - 1] = 0;
    {
        wchar_t *w = to_w(s);
        if (w) { SetWindowTextW(d->ilist, w); free(w); }
    }
    free(s);
}

static void ids_reload(gm_dlg *d)
{
    int i, k = 0;
    gemini_identity all[32];
    int n = gemini_ident_list(all, 32);
    for (i = 0; i < n; i++) {
        if (d->exclude_id[0] && !strcmp(all[i].id, d->exclude_id)) continue;
        d->ids[k] = all[i];
        gemini_ident_uses(all[i].id, d->uses[k], sizeof d->uses[k]);
        k++;
    }
    d->nids = k;
    if (d->isel >= d->nids) d->isel = d->nids - 1;
    if (d->isel < 0 && d->nids) d->isel = 0;
    ids_set_text(d);
    if (d->idelete) EnableWindow(d->idelete, d->isel >= 0);
    if (d->kind == 5) EnableWindow(GetDlgItem(GetParent(d->ilist), IDOK), d->isel >= 0);
    InvalidateRect(d->ilist, NULL, FALSE);
}

static void ids_paint(HWND h, gm_dlg *d)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT r;
    HDC mem;
    HBITMAP bmp;
    HGDIOBJ ob;
    int i, y;
    GetClientRect(h, &r);
    mem = CreateCompatibleDC(dc);
    bmp = CreateCompatibleBitmap(dc, r.right, r.bottom);
    ob = SelectObject(mem, bmp);
    {
        HBRUSH bg = CreateSolidBrush(GM_WHITE);
        FillRect(mem, &r, bg);
        DeleteObject(bg);
    }
    SetBkMode(mem, TRANSPARENT);
    for (i = d->itop, y = 0; i < d->nids && y < r.bottom; i++, y += IDS_ROW_H) {
        const gemini_identity *e = &d->ids[i];
        RECT row, t;
        wchar_t w[400], fp[64], *wn;
        int sel = (i == d->isel);
        SetRect(&row, 4, y + 3, r.right - 4, y + IDS_ROW_H - 3);
        if (sel) gm_fill_round(mem, &row, 8, GM_HOT, 255);
        gm_dot(mem, 24, y + 22, 13, GM_BAND);
        gm_glyph(mem, GM_GLYPH_KEY, 14, y + 12, GM_WHITE);
        SelectObject(mem, gm_font(15, FW_SEMIBOLD, 0, 0));
        SetTextColor(mem, GM_TEXT);
        wn = to_w(e->name);
        SetRect(&t, 48, y + 8, r.right - 12, y + 28);
        if (wn) { DrawTextW(mem, wn, -1, &t, DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS); free(wn); }
        SelectObject(mem, gm_font(13, FW_NORMAL, 0, 0));
        SetTextColor(mem, GM_TEXT_SOFT);
        _snwprintf(w, 400, L"Created %.10hs, expires %.10hs", e->created, e->expires);
        w[399] = 0;
        SetRect(&t, 48, y + 28, r.right - 12, y + 46);
        DrawTextW(mem, w, -1, &t, DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(mem, gm_font(12, FW_NORMAL, 0, 1));
        SetTextColor(mem, GM_TEXT);
        fp_pairs(e->fingerprint, 0, 16, fp, 64);
        SetRect(&t, 48, y + 46, r.right - 12, y + 62);
        DrawTextW(mem, fp, -1, &t, DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(mem, gm_font(13, FW_NORMAL, 0, 0));
        SetTextColor(mem, d->uses[i][0] ? GM_BAND : GM_TEXT_SOFT);
        {
            wchar_t *wu = to_w(d->uses[i]);
            if (d->uses[i][0] && wu) _snwprintf(w, 400, L"Used for %s", wu);
            else _snwprintf(w, 400, L"Not used for any site");
            w[399] = 0;
            free(wu);
        }
        SetRect(&t, 48, y + 62, r.right - 12, y + 80);
        DrawTextW(mem, w, -1, &t, DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    }
    if (!d->nids) {
        SelectObject(mem, gm_font(14, FW_NORMAL, 0, 0));
        SetTextColor(mem, GM_TEXT_SOFT);
        DrawTextW(mem, L"No identities yet.", -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    BitBlt(dc, 0, 0, r.right, r.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, ob);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(h, &ps);
}

static void ids_ensure_visible(gm_dlg *d)
{
    RECT r;
    int vis;
    GetClientRect(d->ilist, &r);
    vis = r.bottom / IDS_ROW_H;
    if (vis < 1) vis = 1;
    if (d->isel < d->itop) d->itop = d->isel;
    if (d->isel >= d->itop + vis) d->itop = d->isel - vis + 1;
    if (d->itop < 0) d->itop = 0;
}

static LRESULT CALLBACK IdsProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    gm_dlg *d = (gm_dlg *)GetWindowLongPtrA(GetParent(h), GWLP_USERDATA);
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: if (d) ids_paint(h, d); else { PAINTSTRUCT ps; BeginPaint(h, &ps); EndPaint(h, &ps); } return 0;
    case WM_GETDLGCODE: return DLGC_WANTARROWS;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        SetFocus(h);
        if (d) {
            int i = d->itop + GET_Y_LPARAM(l) / IDS_ROW_H;
            if (i >= 0 && i < d->nids) d->isel = i;
            if (d->idelete) EnableWindow(d->idelete, d->isel >= 0);
            InvalidateRect(h, NULL, FALSE);
            if (m == WM_LBUTTONDBLCLK && d->kind == 5 && d->isel >= 0)
                SendMessageA(GetParent(h), WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
        }
        return 0;
    case WM_MOUSEWHEEL:
        if (d) {
            d->itop -= GET_WHEEL_DELTA_WPARAM(w) / WHEEL_DELTA;
            if (d->itop > d->nids - 1) d->itop = d->nids - 1;
            if (d->itop < 0) d->itop = 0;
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_KEYDOWN:
        if (d && (w == VK_UP || w == VK_DOWN) && d->nids) {
            d->isel += (w == VK_DOWN) ? 1 : -1;
            if (d->isel < 0) d->isel = 0;
            if (d->isel >= d->nids) d->isel = d->nids - 1;
            ids_ensure_visible(d);
            InvalidateRect(h, NULL, FALSE);
            return 0;
        }
        if (d && w == VK_DELETE && d->idelete) { SendMessageA(GetParent(h), WM_COMMAND, MAKEWPARAM(ID_IDELETE, BN_CLICKED), 0); return 0; }
        break;
    }
    return DefWindowProcA(h, m, w, l);
}

/* ------------------------------------------------------------------ */
/* The dialog frame.                                                   */
/* ------------------------------------------------------------------ */

static void close_rect(HWND h, RECT *x)
{
    RECT r;
    GetClientRect(h, &r);
    SetRect(x, r.right - 40, 0, r.right, HEAD_H);
}

static void pins_forget(HWND h, gm_dlg *d)
{
    char body[600];
    const gemini_tofu_entry *e;
    if (d->sel < 0 || d->sel >= d->npins) return;
    e = &d->pins[d->sel];
    if (e->built_in) return;
    _snprintf(body, sizeof body,
              "Forget the certificate recorded for %s?\n\nThe next connection to %s will record the certificate it presents then.",
              e->host, e->host);
    body[sizeof body - 1] = 0;
    if (gm_message(h, "Forget Certificate", body, 440, 1) != IDOK) return;
    gemini_tofu_forget(e->host, e->port);
    pins_reload(d);
    SetFocus(d->list);
}

/* Save As: another folder, through the standard folder chooser (only
 * when the user asks for one; the common case never opens it). */
static void save_change_folder(HWND h, gm_dlg *d)
{
    IFileOpenDialog *fd = NULL;
    if (FAILED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER,
                                &IID_IFileOpenDialog, (void **)&fd)) || !fd) return;
    {
        DWORD opt = 0;
        IShellItem *start = NULL, *got = NULL;
        IFileOpenDialog_GetOptions(fd, &opt);
        IFileOpenDialog_SetOptions(fd, opt | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        IFileOpenDialog_SetTitle(fd, L"Change Folder");
        if (SUCCEEDED(SHCreateItemFromParsingName(d->dir, NULL, &IID_IShellItem, (void **)&start)) && start) {
            IFileOpenDialog_SetFolder(fd, start);
            IShellItem_Release(start);
        }
        if (SUCCEEDED(IFileOpenDialog_Show(fd, h)) &&
            SUCCEEDED(IFileOpenDialog_GetResult(fd, &got)) && got) {
            wchar_t *p = NULL;
            if (SUCCEEDED(IShellItem_GetDisplayName(got, SIGDN_FILESYSPATH, &p)) && p) {
                lstrcpynW(d->dir, p, MAX_PATH);
                SetWindowTextW(d->folder_text, d->dir);
                CoTaskMemFree(p);
            }
            IShellItem_Release(got);
        }
        IFileOpenDialog_Release(fd);
    }
    SetFocus(d->field);
}

/* Save As: OK only with a usable name; an existing file is replaced only
 * after the user says so. */
static int save_accept(HWND h, gm_dlg *d)
{
    wchar_t name[MAX_PATH];
    int n, i;
    GetWindowTextW(d->field, name, MAX_PATH);
    for (n = lstrlenW(name); n > 0 && (name[n - 1] == L' ' || name[n - 1] == L'.'); n--) name[n - 1] = 0;
    for (i = 0; name[i]; i++)
        if (wcschr(L"\\/:*?\"<>|", name[i]) || name[i] < 32) {
            gm_message(h, "Save As", "That file name is not valid. A name cannot contain any of these characters:\n\\ / : * ? \" < > |", 440, 0);
            SetFocus(d->field);
            return 0;
        }
    if (!name[0]) { SetFocus(d->field); return 0; }
    if (lstrlenW(d->dir) + 1 + lstrlenW(name) >= MAX_PATH) {
        gm_message(h, "Save As", "That name is too long for this folder.", 440, 0);
        return 0;
    }
    _snwprintf(d->path, MAX_PATH, L"%s%s%s", d->dir,
               (d->dir[0] && d->dir[lstrlenW(d->dir) - 1] != L'\\') ? L"\\" : L"", name);
    d->path[MAX_PATH - 1] = 0;
    if (GetFileAttributesW(d->path) != INVALID_FILE_ATTRIBUTES) {
        char body[MAX_PATH * 3 + 64];
        char u8[MAX_PATH * 3];
        WideCharToMultiByte(CP_UTF8, 0, name, -1, u8, sizeof u8, NULL, NULL);
        _snprintf(body, sizeof body, "%s already exists.\n\nDo you want to replace it?", u8);
        body[sizeof body - 1] = 0;
        if (gm_message(h, "Save As", body, 440, 1) != IDOK) { SetFocus(d->field); return 0; }
    }
    return 1;
}

/* Settings: Delete the selected identity, after the user says so. */
static void ids_delete(HWND h, gm_dlg *d)
{
    char body[900];
    const gemini_identity *e;
    if (d->isel < 0 || d->isel >= d->nids) return;
    e = &d->ids[d->isel];
    _snprintf(body, sizeof body,
              "Delete the identity \"%s\"?\n\n"
              "Sites that know this identity will not recognise you any more, and it cannot be brought back: "
              "Teletext Navigator keeps no copy of it.%s%s",
              e->name, d->uses[d->isel][0] ? "\n\nIt is used for " : "", d->uses[d->isel][0] ? d->uses[d->isel] : "");
    body[sizeof body - 1] = 0;
    if (gm_message_ex(h, "Delete Identity", body, 480, "Delete", "Cancel") != IDOK) return;
    gemini_ident_delete(e->id);
    ids_reload(d);
    SetFocus(d->ilist);
}

/* New Identity: Create. */
static int ident_create(HWND h, gm_dlg *d)
{
    wchar_t name[256];
    char u8[GEMINI_IDENT_NAME_MAX * 4 + 64], err[256];
    gemini_identity g;
    HCURSOR old;
    int ok;
    GetWindowTextW(d->field, name, 256);
    WideCharToMultiByte(CP_UTF8, 0, name, -1, u8, sizeof u8, NULL, NULL);
    u8[sizeof u8 - 1] = 0;
    old = SetCursor(LoadCursor(NULL, IDC_WAIT));
    ok = gemini_ident_create(u8, d->years, &g, err, sizeof err);
    SetCursor(old);
    if (!ok) {
        gm_message(h, "New Gemini Identity", err, 420, 0);
        SetFocus(d->field);
        return 0;
    }
    lstrcpynA(d->new_id, g.id, sizeof d->new_id);
    return 1;
}

static LRESULT CALLBACK DlgProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    gm_dlg *d = (gm_dlg *)GetWindowLongPtrA(h, GWLP_USERDATA);
    switch (m) {
    case WM_NCHITTEST: {
        POINT pt;
        RECT x;
        pt.x = GET_X_LPARAM(l); pt.y = GET_Y_LPARAM(l);
        ScreenToClient(h, &pt);
        close_rect(h, &x);
        if (pt.y < HEAD_H && !PtInRect(&x, pt)) return HTCAPTION;   /* drag by the header */
        return HTCLIENT;
    }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT r, hd, x, card;
        HBRUSH b;
        GetClientRect(h, &r);
        b = CreateSolidBrush(GM_SURFACE); FillRect(dc, &r, b); DeleteObject(b);
        hd = r; hd.bottom = HEAD_H;
        b = CreateSolidBrush(GM_BAND); FillRect(dc, &hd, b); DeleteObject(b);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, GM_WHITE);
        SelectObject(dc, gm_font(15, FW_SEMIBOLD, 0, 0));
        hd.left = 18;
        if (d) DrawTextW(dc, d->caption, -1, &hd, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
        close_rect(h, &x);
        {   /* the close mark */
            HPEN p = CreatePen(PS_SOLID, 2, GM_BAND_SUB);
            HGDIOBJ op = SelectObject(dc, p);
            int cx = (x.left + x.right) / 2, cy = HEAD_H / 2;
            MoveToEx(dc, cx - 5, cy - 5, NULL); LineTo(dc, cx + 6, cy + 6);
            MoveToEx(dc, cx + 5, cy - 5, NULL); LineTo(dc, cx - 6, cy + 6);
            SelectObject(dc, op);
            DeleteObject(p);
        }
        /* the white card behind the body or list */
        if (d && d->card.right > d->card.left) {
            gm_fill_round(dc, &d->card, 10, GM_WHITE, 255);
            gm_stroke_round(dc, &d->card, 10, GM_BTN_EDGE, 1.0f);
            if (d->field) {
                RECT pr = d->pill;
                gm_fill_round(dc, &pr, (pr.bottom - pr.top) / 2, GM_WHITE, 255);
                if (GetFocus() == d->field) gm_stroke_round(dc, &pr, (pr.bottom - pr.top) / 2, GM_BAND, 2.0f);
                else gm_stroke_round(dc, &pr, (pr.bottom - pr.top) / 2, GM_FIELD_EDGE, 1.0f);
            }
        } else
        {
            HWND bodies[2];
            int k;
            bodies[0] = d && d->list ? d->list : GetDlgItem(h, 2001);
            bodies[1] = d ? d->ilist : NULL;       /* Settings: the identities too */
            for (k = 0; k < 2; k++) {
                if (!bodies[k]) continue;
                GetWindowRect(bodies[k], &card);
                MapWindowPoints(NULL, h, (POINT *)&card, 2);
                InflateRect(&card, 12, 12);
                gm_fill_round(dc, &card, 10, GM_WHITE, 255);
                gm_stroke_round(dc, &card, 10, GM_BTN_EDGE, 1.0f);
            }
        }
        {   /* a one-pixel frame */
            HBRUSH f = CreateSolidBrush(GM_BAND);
            FrameRect(dc, &r, f);
            DeleteObject(f);
        }
        if (d && d->kind == 1) {
            /* each section: a heading and a note above its card */
            static const wchar_t *head[2] = { L"Identities", L"Recorded certificates" };
            static const wchar_t *note[2] = {
                L"An identity is a certificate that tells a Gemini site it is you again. It is a pseudonym the site "
                L"can recognise, and it is kept only on this computer, in your Windows profile: there is no backup.",
                L"Teletext Navigator records each Gemini site's certificate the first time it connects. "
                L"Forget a site only if you know its certificate has really changed." };
            HWND lists[2];
            int k;
            lists[0] = d->ilist; lists[1] = d->list;
            for (k = 0; k < 2; k++) {
                RECT t, lr;
                if (!lists[k]) continue;
                GetWindowRect(lists[k], &lr);
                MapWindowPoints(NULL, h, (POINT *)&lr, 2);
                SetTextColor(dc, GM_TEXT);
                SelectObject(dc, gm_font(15, FW_SEMIBOLD, 0, 0));
                SetRect(&t, PAD, lr.top - 12 - 62, r.right - PAD, lr.top - 12 - 40);
                DrawTextW(dc, head[k], -1, &t, DT_SINGLELINE | DT_NOPREFIX);
                SetTextColor(dc, GM_TEXT_SOFT);
                SelectObject(dc, gm_font(13, FW_NORMAL, 0, 0));
                SetRect(&t, PAD, lr.top - 12 - 40, r.right - PAD, lr.top - 12 - 4);
                DrawTextW(dc, note[k], -1, &t, DT_WORDBREAK | DT_NOPREFIX);
            }
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT pt;
        RECT x;
        pt.x = GET_X_LPARAM(l); pt.y = GET_Y_LPARAM(l);
        close_rect(h, &x);
        if (PtInRect(&x, pt) && d) { d->result = d->cancel_id; d->done = 1; }
        return 0;
    }
    case WM_SETCURSOR: {
        POINT pt;
        RECT x;
        GetCursorPos(&pt); ScreenToClient(h, &pt);
        close_rect(h, &x);
        if (PtInRect(&x, pt)) { SetCursor(LoadCursor(NULL, IDC_HAND)); return TRUE; }
        break;
    }
    case WM_CTLCOLOREDIT: {
        static HBRUSH white;
        if (!white) white = CreateSolidBrush(GM_WHITE);
        SetTextColor((HDC)w, GM_TEXT);
        SetBkColor((HDC)w, GM_WHITE);
        return (LRESULT)white;
    }
    case WM_COMMAND:
        if (!d) break;
        /* Only a button click acts. An EDIT's notifications (EN_CHANGE,
         * EN_SETFOCUS, ...) arrive here too and must not close the box. */
        if (HIWORD(w) != BN_CLICKED) {
            if (LOWORD(w) == ID_FIELD && (HIWORD(w) == EN_SETFOCUS || HIWORD(w) == EN_KILLFOCUS)) {
                RECT pr = d->pill;
                InflateRect(&pr, 2, 2);
                InvalidateRect(h, &pr, FALSE);
            }
            return 0;
        }
        if (LOWORD(w) == ID_FORGET) { pins_forget(h, d); return 0; }
        if (LOWORD(w) >= ID_CHIP0 && LOWORD(w) < ID_CHIP0 + d->nchips) {
            /* a site chip fills the field; OK goes (as the old Sites list) */
            wchar_t *v = to_w(d->chip_value[LOWORD(w) - ID_CHIP0]);
            if (v) { SetWindowTextW(d->field, v); free(v); }
            SetFocus(d->field);
            SendMessageW(d->field, EM_SETSEL, 0, -1);
            return 0;
        }
        if (LOWORD(w) == ID_CHGFOLDER) { save_change_folder(h, d); return 0; }
        if (LOWORD(w) >= ID_YEARS0 && LOWORD(w) < ID_YEARS0 + 3) {
            static const int yrs[3] = { 1, 5, 10 };
            int k;
            d->years = yrs[LOWORD(w) - ID_YEARS0];
            for (k = 0; k < 3; k++) chip_set(d->year_btn[k], k == LOWORD(w) - ID_YEARS0);
            return 0;
        }
        if (LOWORD(w) >= ID_SCOPE0 && LOWORD(w) < ID_SCOPE0 + 2) {
            d->only_part = LOWORD(w) - ID_SCOPE0;
            chip_set(d->scope_btn[0], !d->only_part);
            if (d->scope_btn[1] != d->scope_btn[0]) chip_set(d->scope_btn[1], d->only_part);
            return 0;
        }
        if (LOWORD(w) == ID_IDELETE) { ids_delete(h, d); return 0; }
        if (LOWORD(w) == ID_INEW && d->kind == 1) {
            char id[40];
            int op = 0;
            if (gm_identity_new(h, NULL, NULL, &op, id, sizeof id)) {
                ids_reload(d);
                for (d->isel = 0; d->isel < d->nids && strcmp(d->ids[d->isel].id, id); d->isel++) ;
                if (d->isel >= d->nids) d->isel = d->nids - 1;
                ids_ensure_visible(d);
                ids_reload(d);
            }
            SetFocus(d->ilist);
            return 0;
        }
        if (LOWORD(w) == IDOK && d->kind == 4 && !ident_create(h, d)) return 0;
        if (LOWORD(w) == IDOK && d->kind == 5) {
            if (d->isel < 0 || d->isel >= d->nids) return 0;
            lstrcpynA(d->new_id, d->ids[d->isel].id, sizeof d->new_id);
        }
        if (LOWORD(w) == IDOK && d->kind == 2) {
            GetWindowTextW(d->field, d->text, 2048);
        }
        if (LOWORD(w) == IDOK && d->kind == 3 && !save_accept(h, d)) return 0;
        d->result = LOWORD(w);
        d->done = 1;
        return 0;
    case WM_CLOSE:
        if (d) { d->result = d->cancel_id; d->done = 1; }
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}

/* ------------------------------------------------------------------ */
/* The popup menu (Sites, the right-click menu).                       */
/* ------------------------------------------------------------------ */

#define MENU_CLASS  "NavGemMenu"
#define MENU_ROW    30
#define MENU_SEP    9

typedef struct {
    const wchar_t **items;   /* NULL = a separator */
    const int *enabled;      /* NULL = all enabled */
    int n, hot, chosen, done;
} gm_menu_t;

static int menu_row_y(const gm_menu_t *m, int i)
{
    int k, y = 6;
    for (k = 0; k < i; k++) y += m->items[k] ? MENU_ROW : MENU_SEP;
    return y;
}

static int menu_hit(const gm_menu_t *m, int y)
{
    int k;
    for (k = 0; k < m->n; k++) {
        int top = menu_row_y(m, k), h = m->items[k] ? MENU_ROW : MENU_SEP;
        if (y >= top && y < top + h) return m->items[k] ? k : -1;
    }
    return -1;
}

static int menu_ok(const gm_menu_t *m, int i)
{
    return i >= 0 && i < m->n && m->items[i] && (!m->enabled || m->enabled[i]);
}

static LRESULT CALLBACK MenuProc(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    gm_menu_t *m = (gm_menu_t *)GetWindowLongPtrA(h, GWLP_USERDATA);
    switch (msg) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT r;
        int k;
        HBRUSH b;
        GetClientRect(h, &r);
        b = CreateSolidBrush(GM_WHITE); FillRect(dc, &r, b); DeleteObject(b);
        b = CreateSolidBrush(GM_FIELD_EDGE); FrameRect(dc, &r, b); DeleteObject(b);
        SetBkMode(dc, TRANSPARENT);
        SelectObject(dc, gm_font(14, FW_NORMAL, 0, 0));
        for (k = 0; m && k < m->n; k++) {
            RECT row;
            int y = menu_row_y(m, k);
            if (!m->items[k]) {
                RECT s; SetRect(&s, 10, y + 4, r.right - 10, y + 5);
                b = CreateSolidBrush(GM_BTN_EDGE); FillRect(dc, &s, b); DeleteObject(b);
                continue;
            }
            SetRect(&row, 5, y, r.right - 5, y + MENU_ROW);
            if (k == m->hot && menu_ok(m, k)) gm_fill_round(dc, &row, 6, GM_HOT, 255);
            SetTextColor(dc, menu_ok(m, k) ? GM_TEXT : GM_TEXT_OFF);
            row.left += 14;
            DrawTextW(dc, m->items[k], -1, &row, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_EXPANDTABS);
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_MOUSEMOVE:
        if (m) {
            int k = menu_hit(m, GET_Y_LPARAM(l));
            if (k != m->hot) { m->hot = k; InvalidateRect(h, NULL, FALSE); }
        }
        return 0;
    case WM_LBUTTONUP:
        if (m) {
            int k = menu_hit(m, GET_Y_LPARAM(l));
            if (menu_ok(m, k)) { m->chosen = k + 1; m->done = 1; }
        }
        return 0;
    }
    return DefWindowProcA(h, msg, w, l);
}

int gm_menu(HWND owner, int x, int y, const wchar_t **items, const int *enabled, int n)
{
    gm_menu_t m;
    HWND h;
    HDC dc;
    int k, wmax = 160, hgt = 12;
    MSG msg;
    static int reg;
    if (!reg) {
        WNDCLASSA wc;
        memset(&wc, 0, sizeof wc);
        wc.hInstance = GetModuleHandleA(NULL);
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.style = CS_DROPSHADOW;
        wc.lpfnWndProc = MenuProc;
        wc.lpszClassName = MENU_CLASS;
        RegisterClassA(&wc);
        reg = 1;
    }
    memset(&m, 0, sizeof m);
    m.items = items; m.enabled = enabled; m.n = n; m.hot = -1;
    dc = GetDC(NULL);
    SelectObject(dc, gm_font(14, FW_NORMAL, 0, 0));
    for (k = 0; k < n; k++) {
        if (items[k]) {
            SIZE s;
            GetTextExtentPoint32W(dc, items[k], lstrlenW(items[k]), &s);
            if (s.cx + 60 > wmax) wmax = s.cx + 60;
            hgt += MENU_ROW;
        } else hgt += MENU_SEP;
    }
    ReleaseDC(NULL, dc);
    h = CreateWindowExA(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, MENU_CLASS, "", WS_POPUP,
                        x, y, wmax, hgt, owner ? GetAncestor(owner, GA_ROOT) : NULL, NULL,
                        GetModuleHandleA(NULL), NULL);
    if (!h) return 0;
    SetWindowLongPtrA(h, GWLP_USERDATA, (LONG_PTR)&m);
    ShowWindow(h, SW_SHOWNOACTIVATE);
    SetCapture(h);
    while (!m.done) {
        if (!GetMessageA(&msg, NULL, 0, 0)) { PostQuitMessage((int)msg.wParam); break; }
        if (msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN) {
            int step = 0;
            if (msg.wParam == VK_ESCAPE) { m.done = 1; continue; }
            if (msg.wParam == VK_RETURN) { if (menu_ok(&m, m.hot)) m.chosen = m.hot + 1; m.done = 1; continue; }
            if (msg.wParam == VK_DOWN) step = 1;
            if (msg.wParam == VK_UP) step = -1;
            if (step) {
                int t, k2 = m.hot;
                for (t = 0; t < n; t++) {
                    k2 = (k2 < 0 && step < 0) ? n - 1 : (k2 + step + n) % n;
                    if (menu_ok(&m, k2)) break;
                }
                m.hot = k2;
                InvalidateRect(h, NULL, FALSE);
            }
            continue;
        }
        if (msg.message == WM_CHAR || msg.message == WM_SYSCHAR) continue;
        if ((msg.message == WM_LBUTTONDOWN || msg.message == WM_RBUTTONDOWN) && msg.hwnd == h) {
            POINT pt; RECT r;
            pt.x = GET_X_LPARAM(msg.lParam); pt.y = GET_Y_LPARAM(msg.lParam);
            GetClientRect(h, &r);
            if (!PtInRect(&r, pt)) { m.done = 1; continue; }     /* a click outside closes it */
            continue;
        }
        if (msg.message == WM_LBUTTONUP && msg.hwnd == h) {
            POINT pt; RECT r;
            pt.x = GET_X_LPARAM(msg.lParam); pt.y = GET_Y_LPARAM(msg.lParam);
            GetClientRect(h, &r);
            if (!PtInRect(&r, pt)) continue;
        }
        if (GetCapture() != h && !m.done) {
            if (msg.message == WM_LBUTTONDOWN || msg.message == WM_RBUTTONDOWN || msg.message == WM_NCLBUTTONDOWN) {
                m.done = 1; continue;
            }
        }
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    ReleaseCapture();
    DestroyWindow(h);
    return m.chosen;
}

static void register_once(void)
{
    static int done;
    WNDCLASSA wc;
    if (done) return;
    memset(&wc, 0, sizeof wc);
    wc.hInstance = GetModuleHandleA(NULL);
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.style = CS_DROPSHADOW;
    wc.lpfnWndProc = DlgProc;  wc.lpszClassName = DLG_CLASS;  RegisterClassA(&wc);
    wc.style = 0;
    wc.lpfnWndProc = TextProc; wc.lpszClassName = TEXT_CLASS; RegisterClassA(&wc);
    wc.hCursor = LoadCursor(NULL, IDC_HAND);
    wc.lpfnWndProc = BtnProc;  wc.lpszClassName = BTN_CLASS;  RegisterClassA(&wc);
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.lpfnWndProc = PinsProc; wc.lpszClassName = PINS_CLASS; RegisterClassA(&wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = IdsProc;  wc.lpszClassName = IDS_CLASS;  RegisterClassA(&wc);
    done = 1;
}

/* Run the dialog modally. */
static int run_modal(HWND owner, HWND dlg, gm_dlg *d, HWND first_focus)
{
    MSG msg;
    HWND top = owner ? GetAncestor(owner, GA_ROOT) : NULL;
    int quit = 0;
    WPARAM quit_code = 0;
    if (top) EnableWindow(top, FALSE);
    ShowWindow(dlg, SW_SHOW);
    SetForegroundWindow(dlg);
    SetFocus(first_focus ? first_focus : dlg);
    while (!d->done) {
        if (!GetMessageA(&msg, NULL, 0, 0)) { quit = 1; quit_code = msg.wParam; break; }
        if ((msg.message == WM_KEYDOWN) && (msg.hwnd == dlg || IsChild(dlg, msg.hwnd))) {
            if (msg.wParam == VK_RETURN) {
                HWND f = GetFocus();
                int id = d->def_id;
                if (f && IsChild(dlg, f)) {
                    char cls[32];
                    GetClassNameA(f, cls, sizeof cls);
                    if (!lstrcmpA(cls, BTN_CLASS)) id = GetDlgCtrlID(f);   /* Enter presses the focused button */
                }
                if (IsWindowEnabled(GetDlgItem(dlg, id)) || id == d->def_id)
                    SendMessageA(dlg, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), 0);
                continue;
            }
            if (msg.wParam == VK_ESCAPE) { d->result = d->cancel_id; d->done = 1; continue; }
            if (msg.wParam == VK_TAB) {
                HWND n = GetNextWindow(GetFocus() && IsChild(dlg, GetFocus()) ? GetFocus() : dlg, GW_HWNDNEXT);
                HWND start = n;
                while (n && (!IsWindowEnabled(n) || !(GetWindowLongA(n, GWL_STYLE) & WS_VISIBLE))) {
                    n = GetNextWindow(n, GW_HWNDNEXT);
                    if (n == start) break;
                }
                if (!n) n = GetWindow(dlg, GW_CHILD);
                if (n) { SetFocus(n); InvalidateRect(dlg, NULL, TRUE); }
                continue;
            }
        }
        if (msg.message == WM_CHAR && (msg.wParam == '\r' || msg.wParam == 27) &&
            (msg.hwnd == dlg || IsChild(dlg, msg.hwnd))) continue;
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    if (top) EnableWindow(top, TRUE);
    DestroyWindow(dlg);
    if (top) SetActiveWindow(top);
    if (quit) PostQuitMessage((int)quit_code);
    return d->result;
}

static HWND make_frame(HWND owner, gm_dlg *d, int w, int h)
{
    int x = 0, y = 0;
    HWND dlg;
    register_once();
    suite_center_popup(owner, w, h, &x, &y);
    dlg = CreateWindowExW(WS_EX_TOOLWINDOW, L"" DLG_CLASS, d->caption, WS_POPUP | WS_CLIPCHILDREN,
                          x, y, w, h, owner ? GetAncestor(owner, GA_ROOT) : NULL, NULL,
                          GetModuleHandleA(NULL), NULL);
    if (dlg) SetWindowLongPtrA(dlg, GWLP_USERDATA, (LONG_PTR)d);
    return dlg;
}

int gm_message(HWND owner, const char *caption, const char *body, int width, int ok_cancel)
{
    return gm_message_ex(owner, caption, body, width, "OK", ok_cancel ? "Cancel" : NULL);
}

int gm_message_ex(HWND owner, const char *caption, const char *body, int width,
                  const char *ok_label, const char *cancel_label)
{
    gm_dlg *d = (gm_dlg *)calloc(1, sizeof *d);
    wchar_t *wb = to_w(body), *wc = to_w(caption ? caption : SUITE_APP_TITLE);
    wchar_t *wok = to_w(ok_label ? ok_label : "OK"), *wcan = to_w(cancel_label ? cancel_label : "Cancel");
    int ok_cancel = cancel_label != NULL, bw = BTN_W;
    HWND dlg, txt, ok, cancel = NULL;
    RECT tr;
    int tw, th, h, rc;
    HDC dc;
    if (!d || !wb || !wc || !wok || !wcan) { free(d); free(wb); free(wc); free(wok); free(wcan); return IDCANCEL; }
    if (width <= 0) width = 480;
    {   /* a longer label widens both buttons */
        HDC mdc = GetDC(NULL);
        SIZE s1, s2;
        SelectObject(mdc, gm_font(14, FW_SEMIBOLD, 0, 0));
        GetTextExtentPoint32W(mdc, wok, lstrlenW(wok), &s1);
        GetTextExtentPoint32W(mdc, wcan, lstrlenW(wcan), &s2);
        ReleaseDC(NULL, mdc);
        if (s1.cx + 36 > bw) bw = s1.cx + 36;
        if (ok_cancel && s2.cx + 36 > bw) bw = s2.cx + 36;
    }
    lstrcpynW(d->caption, wc, 128);
    d->def_id = IDOK;
    d->cancel_id = ok_cancel ? IDCANCEL : IDOK;
    tw = width - 2 * PAD - 24;
    SetRect(&tr, 0, 0, tw, 0);
    dc = GetDC(NULL);
    SelectObject(dc, gm_font(14, FW_NORMAL, 0, 0));
    DrawTextW(dc, wb, -1, &tr, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX | DT_EXPANDTABS);
    ReleaseDC(NULL, dc);
    th = tr.bottom + 2;
    if (th > 560) th = 560;
    h = HEAD_H + PAD + 12 + th + 12 + 18 + BTN_H + 18;
    dlg = make_frame(owner, d, width, h);
    if (!dlg) { free(d); free(wb); free(wc); free(wok); free(wcan); return IDCANCEL; }
    txt = CreateWindowExW(0, L"" TEXT_CLASS, wb, WS_CHILD | WS_VISIBLE, PAD + 12, HEAD_H + PAD + 12, tw, th,
                          dlg, (HMENU)(INT_PTR)2001, GetModuleHandleA(NULL), NULL);
    (void)txt;
    ok = mkbtn(dlg, IDOK, wok, 1);
    if (ok_cancel) {
        cancel = mkbtn(dlg, IDCANCEL, wcan, 0);
        MoveWindow(ok, width - PAD - 2 * bw - 10, h - 18 - BTN_H, bw, BTN_H, FALSE);
        MoveWindow(cancel, width - PAD - bw, h - 18 - BTN_H, bw, BTN_H, FALSE);
    } else {
        MoveWindow(ok, (width - bw) / 2, h - 18 - BTN_H, bw, BTN_H, FALSE);
    }
    rc = run_modal(owner, dlg, d, ok);
    free(d); free(wb); free(wc); free(wok); free(wcan);
    return rc;
}

/* A field inside the card: the EDIT (no border of its own) in a pill
 * the dialog paints. */
static HWND make_field(HWND dlg, gm_dlg *d, int x, int y, int w, const wchar_t *text, int masked)
{
    HWND e = CreateWindowExW(0, L"EDIT", text ? text : L"",
                             WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | (masked ? ES_PASSWORD : 0),
                             x + 14, y + 8, w - 28, 22, dlg, (HMENU)(INT_PTR)ID_FIELD,
                             GetModuleHandleA(NULL), NULL);
    SetPropA(e, "NavW31.KeepFont", (HANDLE)1);
    SendMessageW(e, WM_SETFONT, (WPARAM)gm_font(15, FW_NORMAL, 0, 0), TRUE);
    SendMessageW(e, EM_LIMITTEXT, 2000, 0);
    if (masked) SendMessageW(e, EM_SETPASSWORDCHAR, (WPARAM)L'*', 0);
    SetRect(&d->pill, x, y, x + w, y + 38);
    d->field = e;
    return e;
}

static HWND make_text(HWND dlg, int id, const wchar_t *t, int x, int y, int w, int h, int soft)
{
    HWND s = CreateWindowExW(0, L"" TEXT_CLASS, t, WS_CHILD | WS_VISIBLE, x, y, w, h, dlg,
                             (HMENU)(INT_PTR)id, GetModuleHandleA(NULL), NULL);
    if (soft) SetWindowLongPtrA(s, GWLP_USERDATA, 1);
    return s;
}

static int text_height(const wchar_t *t, int w, int px)
{
    RECT r;
    HDC dc = GetDC(NULL);
    SetRect(&r, 0, 0, w, 0);
    SelectObject(dc, gm_font(px, FW_NORMAL, 0, 0));
    DrawTextW(dc, t, -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    ReleaseDC(NULL, dc);
    return r.bottom;
}

int gm_prompt(HWND owner, const char *caption, const char *label, const char *context,
              const char *initial, int masked, const char *const *chip_label,
              const char *const *chip_value, int nchips, char **out_utf8)
{
    gm_dlg *d = (gm_dlg *)calloc(1, sizeof *d);
    wchar_t *wc = to_w(caption), *wl = to_w(label), *wx = to_w(context), *wi = to_w(initial);
    const int w = 540, inner = w - 2 * PAD - 32;
    int lh, xh = 0, y, h, i, rc;
    HWND dlg, ok, cancel;
    *out_utf8 = NULL;
    if (!d || !wc || !wl || !wx || !wi) { free(d); free(wc); free(wl); free(wx); free(wi); return 0; }
    if (nchips > 8) nchips = 8;
    d->kind = 2;
    lstrcpynW(d->caption, wc, 128);
    d->def_id = IDOK;
    d->cancel_id = IDCANCEL;
    lh = text_height(wl, inner, 14) + 2;
    if (context && context[0]) xh = text_height(wx, inner, 13) + 2;
    h = HEAD_H + PAD + 16 + lh + (xh ? 6 + xh : 0) + 12 + (nchips ? 38 : 0) + 38 + 16 + 18 + BTN_H + 18;
    dlg = make_frame(owner, d, w, h);
    if (!dlg) { free(d); free(wc); free(wl); free(wx); free(wi); return 0; }
    y = HEAD_H + PAD + 16;
    make_text(dlg, 2001, wl, PAD + 16, y, inner, lh, 0);
    y += lh;
    if (xh) { y += 6; make_text(dlg, ID_FOLDER, wx, PAD + 16, y, inner, xh, 1); y += xh; }
    y += 12;
    if (nchips) {
        int x = PAD + 16;
        HDC dc = GetDC(NULL);
        make_text(dlg, 2005, L"Sites:", x, y + 7, 44, 20, 1);
        x += 48;
        SelectObject(dc, gm_font(14, FW_SEMIBOLD, 0, 0));
        for (i = 0; i < nchips; i++) {
            wchar_t *cl = to_w(chip_label[i]);
            SIZE s;
            HWND b;
            if (!cl) continue;
            GetTextExtentPoint32W(dc, cl, lstrlenW(cl), &s);
            b = mkbtn(dlg, ID_CHIP0 + i, cl, 0);
            SetWindowLongPtrA(b, GWLP_USERDATA, BF_ONCARD);
            MoveWindow(b, x, y, s.cx + 30, 30, FALSE);
            x += s.cx + 30 + 8;
            d->chip_value[i] = chip_value[i];
            free(cl);
        }
        ReleaseDC(NULL, dc);
        d->nchips = nchips;
        y += 38;
    }
    make_field(dlg, d, PAD + 16, y, inner, wi, masked);
    y += 38 + 16;
    SetRect(&d->card, PAD, HEAD_H + PAD, w - PAD, y);
    ok = mkbtn(dlg, IDOK, L"OK", 1);
    cancel = mkbtn(dlg, IDCANCEL, L"Cancel", 0);
    MoveWindow(ok, w - PAD - 2 * BTN_W - 10, h - 18 - BTN_H, BTN_W, BTN_H, FALSE);
    MoveWindow(cancel, w - PAD - BTN_W, h - 18 - BTN_H, BTN_W, BTN_H, FALSE);
    SendMessageW(d->field, EM_SETSEL, 0, -1);
    rc = run_modal(owner, dlg, d, d->field);
    if (rc == IDOK && d->text[0]) {
        int n = WideCharToMultiByte(CP_UTF8, 0, d->text, -1, NULL, 0, NULL, NULL);
        *out_utf8 = (char *)malloc(n + 1);
        if (*out_utf8) WideCharToMultiByte(CP_UTF8, 0, d->text, -1, *out_utf8, n, NULL, NULL);
    }
    free(d); free(wc); free(wl); free(wx); free(wi);
    return *out_utf8 != NULL;
}

int gm_save_dialog(HWND owner, const wchar_t *name, const wchar_t *dir, wchar_t *path_out, size_t cap)
{
    gm_dlg *d = (gm_dlg *)calloc(1, sizeof *d);
    const int w = 580, inner = w - 2 * PAD - 32;
    int y, h, rc;
    HWND dlg, ok, cancel, chg;
    if (path_out && cap) path_out[0] = 0;
    if (!d) return 0;
    d->kind = 3;
    lstrcpynW(d->caption, L"Save As", 128);
    d->def_id = IDOK;
    d->cancel_id = IDCANCEL;
    lstrcpynW(d->dir, dir, MAX_PATH);
    h = HEAD_H + PAD + 16 + 22 + 38 + 18 + 22 + 34 + 16 + 18 + BTN_H + 18;
    dlg = make_frame(owner, d, w, h);
    if (!dlg) { free(d); return 0; }
    y = HEAD_H + PAD + 16;
    make_text(dlg, 2001, L"File name:", PAD + 16, y, inner, 22, 0);
    y += 22;
    make_field(dlg, d, PAD + 16, y, inner, name, 0);
    y += 38 + 18;
    make_text(dlg, 2006, L"Save in:", PAD + 16, y, inner, 22, 0);
    y += 22;
    d->folder_text = make_text(dlg, ID_FOLDER, d->dir, PAD + 16, y + 8, inner - 150, 20, 1);
    chg = mkbtn(dlg, ID_CHGFOLDER, L"Change folder...", 0);
    SetWindowLongPtrA(chg, GWLP_USERDATA, BF_ONCARD);
    MoveWindow(chg, w - PAD - 16 - 140, y, 140, 34, FALSE);
    y += 34 + 16;
    SetRect(&d->card, PAD, HEAD_H + PAD, w - PAD, y);
    ok = mkbtn(dlg, IDOK, L"Save", 1);
    cancel = mkbtn(dlg, IDCANCEL, L"Cancel", 0);
    MoveWindow(ok, w - PAD - 2 * BTN_W - 10, h - 18 - BTN_H, BTN_W, BTN_H, FALSE);
    MoveWindow(cancel, w - PAD - BTN_W, h - 18 - BTN_H, BTN_W, BTN_H, FALSE);
    SendMessageW(d->field, EM_SETSEL, 0, -1);
    rc = run_modal(owner, dlg, d, d->field);
    if (rc == IDOK && d->path[0]) lstrcpynW(path_out, d->path, (int)cap);
    free(d);
    return rc == IDOK && path_out[0] != 0;
}

/* ------------------------------------------------------------------ */
/* Settings > Gemini...: identities and recorded certificates.         */
/* ------------------------------------------------------------------ */

void gemini_pins_dialog(HWND owner)
{
    gm_dlg *d = (gm_dlg *)calloc(1, sizeof *d);
    HWND dlg, close, inew;
    const int w = 600, h = 740;
    const int ltop = HEAD_H + 10 + 74, lh = 2 * IDS_ROW_H;
    int ptop, pbot;
    if (!d) return;
    d->kind = 1;
    lstrcpynW(d->caption, L"Gemini Settings", 128);
    d->def_id = IDCANCEL;
    d->cancel_id = IDCANCEL;
    d->sel = -1;
    d->isel = -1;
    dlg = make_frame(owner, d, w, h);
    if (!dlg) { free(d); return; }
    /* identities */
    d->ilist = CreateWindowExW(0, L"" IDS_CLASS, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                               PAD + 12, ltop, w - 2 * PAD - 24, lh,
                               dlg, (HMENU)(INT_PTR)2007, GetModuleHandleA(NULL), NULL);
    inew = mkbtn(dlg, ID_INEW, L"New identity...", 0);
    d->idelete = mkbtn(dlg, ID_IDELETE, L"Delete", 0);
    MoveWindow(inew, PAD, ltop + lh + 12 + 10, 150, BTN_H, FALSE);
    MoveWindow(d->idelete, PAD + 150 + 10, ltop + lh + 12 + 10, BTN_W, BTN_H, FALSE);
    /* recorded certificates */
    ptop = ltop + lh + 12 + 10 + BTN_H + 16 + 74;
    pbot = h - 18 - BTN_H - 16 - 12;
    d->list = CreateWindowExW(0, L"" PINS_CLASS, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                              PAD + 12, ptop, w - 2 * PAD - 24, pbot - ptop,
                              dlg, (HMENU)(INT_PTR)2002, GetModuleHandleA(NULL), NULL);
    d->forget = mkbtn(dlg, ID_FORGET, L"Forget", 0);
    close = mkbtn(dlg, IDCANCEL, L"Close", 1);
    MoveWindow(d->forget, PAD, h - 18 - BTN_H, BTN_W, BTN_H, FALSE);
    MoveWindow(close, w - PAD - BTN_W, h - 18 - BTN_H, BTN_W, BTN_H, FALSE);
    ids_reload(d);
    pins_reload(d);
    if (d->npins) d->sel = 0;
    EnableWindow(d->forget, d->sel >= 0 && !d->pins[d->sel].built_in);
    run_modal(owner, dlg, d, d->nids ? d->ilist : inew);
    free(d);
}

/* ------------------------------------------------------------------ */
/* New Gemini Identity, Use an Identity.                               */
/* ------------------------------------------------------------------ */

/* A row of choice chips at x, y; returns the row's right edge. */
static int chip_row(HWND dlg, int id0, const wchar_t **labels, int n, int x, int y, int maxw, HWND *out, int chosen)
{
    HDC dc = GetDC(NULL);
    int i;
    SelectObject(dc, gm_font(14, FW_SEMIBOLD, 0, 0));
    for (i = 0; i < n; i++) {
        SIZE s;
        int bw;
        GetTextExtentPoint32W(dc, labels[i], lstrlenW(labels[i]), &s);
        bw = s.cx + 32;
        if (bw > maxw) bw = maxw;
        out[i] = mkbtn(dlg, id0 + i, labels[i], 0);
        SetWindowLongPtrA(out[i], GWLP_USERDATA, BF_ONCARD | (i == chosen ? BF_PRIMARY : 0));
        MoveWindow(out[i], x, y, bw, 30, FALSE);
        x += bw + 8;
    }
    ReleaseDC(NULL, dc);
    return x;
}

/* The two scope labels: "All of host" and "Only host/part" (shortened to
 * what a chip can show). */
static void scope_labels(const char *host, const char *part, wchar_t *all, wchar_t *only, int cap)
{
    wchar_t wh[256], wp[512];
    MultiByteToWideChar(CP_UTF8, 0, host ? host : "", -1, wh, 256);
    wh[255] = 0;
    MultiByteToWideChar(CP_UTF8, 0, part ? part : "/", -1, wp, 512);
    wp[511] = 0;
    if (lstrlenW(wh) > 40) { wh[37] = 0; lstrcatW(wh, L"..."); }
    if (lstrlenW(wh) + lstrlenW(wp) > 52) {
        int keep = 52 - lstrlenW(wh) - 3;
        if (keep < 4) keep = 4;
        wp[keep] = 0;
        lstrcatW(wp, L"...");
    }
    _snwprintf(all, cap, L"All of %s", wh);
    all[cap - 1] = 0;
    _snwprintf(only, cap, L"Only %s%s", wh, wp);
    only[cap - 1] = 0;
}

int gm_identity_new(HWND owner, const char *host, const char *part, int *only_part, char *id_out, size_t cap)
{
    gm_dlg *d = (gm_dlg *)calloc(1, sizeof *d);
    const int w = 580, inner = w - 2 * PAD - 32;
    static const wchar_t *note =
        L"Sites you use this identity with see this name. It does not need to be your real name: "
        L"a pseudonym is fine. The identity is kept only on this computer, in your Windows profile, "
        L"and cannot be copied or backed up.";
    const wchar_t *years[3] = { L"1 year", L"5 years", L"10 years" };
    wchar_t all[128], only[128];
    const wchar_t *scopes[2];
    int nh, y, h, rc, two_scopes;
    HWND dlg, ok, cancel;
    if (id_out && cap) id_out[0] = 0;
    if (!d) return 0;
    d->kind = 4;
    lstrcpynW(d->caption, L"New Gemini Identity", 128);
    d->def_id = IDOK;
    d->cancel_id = IDCANCEL;
    d->years = 5;
    d->has_scope = host && host[0];
    two_scopes = d->has_scope && part && part[0] && strcmp(part, "/") != 0;
    nh = text_height(note, inner, 13) + 2;
    h = HEAD_H + PAD + 16 + 22 + 38 + 8 + nh + 16 + 22 + 30 + (d->has_scope ? 16 + 22 + 30 : 0) + 16 + 18 + BTN_H + 18;
    dlg = make_frame(owner, d, w, h);
    if (!dlg) { free(d); return 0; }
    y = HEAD_H + PAD + 16;
    make_text(dlg, 2001, L"Name:", PAD + 16, y, inner, 22, 0);
    y += 22;
    make_field(dlg, d, PAD + 16, y, inner, L"", 0);
    SendMessageW(d->field, EM_LIMITTEXT, GEMINI_IDENT_NAME_MAX, 0);
    y += 38 + 8;
    make_text(dlg, 2008, note, PAD + 16, y, inner, nh, 1);
    y += nh + 16;
    make_text(dlg, 2009, L"Valid for:", PAD + 16, y, inner, 22, 0);
    y += 22;
    chip_row(dlg, ID_YEARS0, years, 3, PAD + 16, y, inner, d->year_btn, 1);
    y += 30;
    if (d->has_scope) {
        y += 16;
        make_text(dlg, 2010, L"Use it for:", PAD + 16, y, inner, 22, 0);
        y += 22;
        scope_labels(host, part, all, only, 128);
        scopes[0] = all; scopes[1] = only;
        chip_row(dlg, ID_SCOPE0, scopes, two_scopes ? 2 : 1, PAD + 16, y, two_scopes ? inner / 2 - 4 : inner, d->scope_btn, 0);
        if (!two_scopes) d->scope_btn[1] = d->scope_btn[0];
        y += 30;
    }
    y += 16;
    SetRect(&d->card, PAD, HEAD_H + PAD, w - PAD, y);
    ok = mkbtn(dlg, IDOK, L"Create", 1);
    cancel = mkbtn(dlg, IDCANCEL, L"Cancel", 0);
    MoveWindow(ok, w - PAD - 2 * BTN_W - 10, h - 18 - BTN_H, BTN_W, BTN_H, FALSE);
    MoveWindow(cancel, w - PAD - BTN_W, h - 18 - BTN_H, BTN_W, BTN_H, FALSE);
    rc = run_modal(owner, dlg, d, d->field);
    if (rc == IDOK && d->new_id[0]) {
        if (id_out) lstrcpynA(id_out, d->new_id, (int)cap);
        if (only_part) *only_part = two_scopes ? d->only_part : 0;
    }
    rc = (rc == IDOK && d->new_id[0]);
    free(d);
    return rc;
}

int gm_identity_pick(HWND owner, const char *caption, const char *host, const char *part,
                     const char *exclude_id, int *only_part, char *id_out, size_t cap)
{
    gm_dlg *d = (gm_dlg *)calloc(1, sizeof *d);
    const int w = 600, inner = w - 2 * PAD - 32;
    wchar_t all[128], only[128], *wcap;
    const wchar_t *scopes[2];
    int y, h, rc, rows, two_scopes;
    HWND dlg, ok, cancel, inew;
    if (id_out && cap) id_out[0] = 0;
    if (!d) return 0;
    d->kind = 5;
    wcap = to_w(caption ? caption : "Use an Identity");
    lstrcpynW(d->caption, wcap ? wcap : L"Use an Identity", 128);
    free(wcap);
    d->def_id = IDOK;
    d->cancel_id = IDCANCEL;
    d->isel = 0;
    if (exclude_id) lstrcpynA(d->exclude_id, exclude_id, sizeof d->exclude_id);
    d->has_scope = host && host[0];
    two_scopes = d->has_scope && part && part[0] && strcmp(part, "/") != 0;
    rows = gemini_ident_list(d->ids, 32) - (exclude_id && exclude_id[0] ? 1 : 0);
    if (rows < 1) rows = 1;
    if (rows > 3) rows = 3;
    h = HEAD_H + PAD + 12 + rows * IDS_ROW_H + (d->has_scope ? 16 + 22 + 30 : 0) + 16 + 18 + BTN_H + 18;
    dlg = make_frame(owner, d, w, h);
    if (!dlg) { free(d); return 0; }
    y = HEAD_H + PAD + 12;
    d->ilist = CreateWindowExW(0, L"" IDS_CLASS, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                               PAD + 8, y, w - 2 * PAD - 16, rows * IDS_ROW_H,
                               dlg, (HMENU)(INT_PTR)2007, GetModuleHandleA(NULL), NULL);
    y += rows * IDS_ROW_H;
    if (d->has_scope) {
        y += 16;
        make_text(dlg, 2010, L"Use it for:", PAD + 16, y, inner, 22, 0);
        y += 22;
        scope_labels(host, part, all, only, 128);
        scopes[0] = all; scopes[1] = only;
        chip_row(dlg, ID_SCOPE0, scopes, two_scopes ? 2 : 1, PAD + 16, y, two_scopes ? inner / 2 - 4 : inner, d->scope_btn, 0);
        if (!two_scopes) d->scope_btn[1] = d->scope_btn[0];
        y += 30;
    }
    y += 16;
    SetRect(&d->card, PAD, HEAD_H + PAD, w - PAD, y);
    inew = mkbtn(dlg, ID_INEW, L"New identity...", 0);
    ok = mkbtn(dlg, IDOK, L"Use", 1);
    cancel = mkbtn(dlg, IDCANCEL, L"Cancel", 0);
    MoveWindow(inew, PAD, h - 18 - BTN_H, 150, BTN_H, FALSE);
    MoveWindow(ok, w - PAD - 2 * BTN_W - 10, h - 18 - BTN_H, BTN_W, BTN_H, FALSE);
    MoveWindow(cancel, w - PAD - BTN_W, h - 18 - BTN_H, BTN_W, BTN_H, FALSE);
    ids_reload(d);
    rc = run_modal(owner, dlg, d, d->ilist);
    if (rc == IDOK && d->new_id[0]) {
        if (id_out) lstrcpynA(id_out, d->new_id, (int)cap);
        if (only_part) *only_part = two_scopes ? d->only_part : 0;
        rc = 1;
    } else if (rc == ID_INEW) {
        rc = 2;
    } else {
        rc = 0;
    }
    free(d);
    return rc;
}
