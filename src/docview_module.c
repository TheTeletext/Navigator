/*
 * docview_module.c - The Document module: PDF (B2) and DjVu (B3) documents,
 *                    drawn by the sandboxed render helper.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * This file is part of Teletext Navigator.
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 *
 * docs/2026-12-06_Document_Viewer_B1.md (the host) and
 * docs/2026-12-06_Document_Viewer_B2.md (the view),
 * docs/2026-12-06_Document_Viewer_B3.md (DjVu in the same view). See
 * docview_module.h.
 *
 * ARPANET's lifecycle (arpamail_module.c): the panel is made on the first
 * activation and only hidden when another module is chosen; it goes with
 * the main window. The document is kept across a switch away and back,
 * and replaced by the next one the Web tab opens.
 *
 * The B1 lines stay, with the same text, so B1's gate still reads them:
 *   STATIC 8201 "PDF document" / "DjVu document"
 *   STATIC 8202 "<N> bytes of <PDF|DjVu> from <host>"
 *   STATIC 8203 the address it came from
 * They are hidden behind the view, and shown when a document fails.
 * STATIC 8204 says "This document could not be shown." then.
 *
 * The view (B2): a Windows 3.1 button strip (Previous, Next, "Page N
 * of M", Zoom Out, Zoom In, the zoom, Fit Page, Fit Width, Save..., Print...,
 * Info...) over a scrolling page. Every page is drawn by the document's own
 * helper (docrender_client.c: Navigator's exe in an AppContainer with no
 * capabilities, in a Job object) on a worker thread, one request at a
 * time; the newest wish waits while one is in flight. A helper that dies
 * or is late (the watchdog) leaves "This document could not be shown."
 * In a PDF, JPX images are decoded only for documents from a Teletext host
 * (doc_url_is_teletext); elsewhere they are grey boxes.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "docview_module.h"
#include "doc_kind.h"
#include "docrender_client.h"
#include "docrender_proto.h"
#include "suite_shell.h"
#include "suite_w31.h"
#include "suite_infodlg.h"
#include "suite_config.h"

#define DV_CLASS        "TeletextNavigatorDocument"
#define DV_PAGE_CLASS   "TeletextNavigatorDocumentPage"
#define IDC_DV_KIND     8201
#define IDC_DV_SUMMARY  8202
#define IDC_DV_URL      8203
#define IDC_DV_MESSAGE  8204
#define IDC_DV_PREV     8210        /* 8210..8220: the strip, in order */
#define IDC_DV_NEXT     8211
#define IDC_DV_PAGENO   8212        /* STATIC "Page N of M" */
#define IDC_DV_ZOOMOUT  8213
#define IDC_DV_ZOOMIN   8214
#define IDC_DV_ZOOM     8215        /* STATIC "100%" */
#define IDC_DV_FITPAGE  8216
#define IDC_DV_FITWIDTH 8217
#define IDC_DV_SAVE     8218
#define IDC_DV_PRINT    8219
#define IDC_DV_INFO     8220
#define IDC_DV_PAGE     8230
#define DV_NSTRIP       11

#define DV_MARGIN       16
#define DV_STRIP_H      35          /* 6 + 23 + 6 */
#define DV_BTN_H        23
#define DV_PAGE_GAP     12          /* grey around the page in the view */

#define WM_DV_OPENED    (WM_APP + 0x61)
#define WM_DV_PAGE      (WM_APP + 0x62)
#define WM_DV_PRINTED   (WM_APP + 0x63)
#define WM_DV_PRINTING  (WM_APP + 0x64)
#define DV_TIMER_FIT    0x6D01

#define DV_MSG_FAILED   "This document could not be shown."

/* zoom steps, per mille of 96 dpi; 400% is the top (and 6000 px a side) */
static const int g_dv_zooms[] = { 250, 500, 750, 1000, 1250, 1500, 2000, 3000, 4000 };
#define DV_NZOOMS ((int)(sizeof g_dv_zooms / sizeof g_dv_zooms[0]))

/* ---- the helper session, shared by the UI and at most one worker ------ */

typedef struct DvSession {
    volatile LONG refs;
    DrClient     *client;
} DvSession;

static void dv_session_release(DvSession *s)
{
    if (s && InterlockedDecrement(&s->refs) == 0) {
        dr_close(s->client);
        free(s);
    }
}

typedef struct DvJob {
    int            op;           /* 0 open, 1 render */
    HWND           reply;
    unsigned       gen;
    DvSession     *s;
    unsigned char *bytes;        /* open: a copy, the worker's */
    size_t         len;
    int            kind, jpx;
    int            page, mode, zoom, bw, bh;
} DvJob;

typedef struct DvResult {
    int         ok;
    int         alive;
    DrPageImage img;
} DvResult;

/* ---- module state ----------------------------------------------------- */

static HWND g_dv_panel = NULL, g_dv_kind = NULL, g_dv_summary = NULL, g_dv_url = NULL;
static HWND g_dv_msg = NULL, g_dv_view = NULL;
static HWND g_dv_btn[DV_NSTRIP];   /* IDC_DV_PREV + i */
static BOOL g_dv_shown = FALSE;

/* the document (owned) */
static int            g_dv_doc_kind = 0;
static unsigned char *g_dv_bytes    = NULL;
static size_t         g_dv_len      = 0;
static char           g_dv_from[1024];
static int            g_dv_jpx      = 0;

/* the view */
static unsigned    g_dv_gen      = 0;
static DvSession  *g_dv_sess     = NULL;
static int         g_dv_state    = 0;    /* 0 none, 1 opening, 2 ready, 3 failed */
static int         g_dv_pages    = 0;
static char        g_dv_title[512];
static int         g_dv_page     = 0;
static int         g_dv_mode     = DR_MODE_FIT_PAGE;
static int         g_dv_zoom     = 1000;
static BOOL        g_dv_busy     = FALSE; /* a worker or the print job has the session */
static BOOL        g_dv_want     = FALSE; /* a render is wished for after this one */
static BOOL        g_dv_printing = FALSE;
static BOOL        g_dv_page_bad = FALSE; /* the helper lives but could not draw this page */
static HBITMAP     g_dv_bmp      = NULL;
static int         g_dv_bw = 0, g_dv_bh = 0;
static float       g_dv_pw_pt = 0, g_dv_ph_pt = 0;
static int         g_dv_sx = 0, g_dv_sy = 0;  /* scroll position */

static void dv_request(void);
static void dv_update_strip(void);

/* ---- the worker --------------------------------------------------------- */

static DWORD WINAPI dv_worker(LPVOID arg)
{
    DvJob *j = (DvJob *)arg;
    char err[160];
    if (j->op == 0) {
        j->s->client = dr_open(j->bytes, j->len, j->kind, j->jpx, 0, err, sizeof err);
        free(j->bytes);
        /* the reply carries the worker's reference; the panel drops it */
        if (!PostMessageA(j->reply, WM_DV_OPENED, (WPARAM)j->gen, (LPARAM)j->s))
            dv_session_release(j->s);
    } else {
        DvResult *r = (DvResult *)calloc(1, sizeof *r);
        if (r) {
            r->ok = dr_render(j->s->client, j->page, j->mode, j->zoom, j->bw, j->bh, &r->img, err, sizeof err);
            r->alive = dr_alive(j->s->client);
        }
        dv_session_release(j->s);
        if (!r || !PostMessageA(j->reply, WM_DV_PAGE, (WPARAM)j->gen, (LPARAM)r)) {
            if (r) free(r->img.bgra);
            free(r);
        }
    }
    free(j);
    return 0;
}

static BOOL dv_start(DvJob *j)
{
    HANDLE t;
    InterlockedIncrement(&j->s->refs);
    t = CreateThread(NULL, 0, dv_worker, j, 0, NULL);
    if (!t) {
        InterlockedDecrement(&j->s->refs);
        free(j->bytes);
        free(j);
        return FALSE;
    }
    CloseHandle(t);
    return TRUE;
}

/* ---- B1 lines, status ------------------------------------------------- */

static void dv_fill(void)
{
    char host[256], line[512];
    if (!g_dv_panel) return;
    if (!g_dv_bytes) {
        SetWindowTextA(g_dv_kind, "No document");
        SetWindowTextA(g_dv_summary, "");
        SetWindowTextA(g_dv_url, "");
        return;
    }
    doc_url_host(g_dv_from, host, sizeof host);
    _snprintf(line, sizeof line, "%s document", doc_kind_name(g_dv_doc_kind));
    line[sizeof line - 1] = 0;
    SetWindowTextA(g_dv_kind, line);
    _snprintf(line, sizeof line, "%lu bytes of %s from %s",
              (unsigned long)g_dv_len, doc_kind_name(g_dv_doc_kind),
              host[0] ? host : "(unknown host)");
    line[sizeof line - 1] = 0;
    SetWindowTextA(g_dv_summary, line);
    SetWindowTextA(g_dv_url, g_dv_from);
}

static void dv_status(void)
{
    char host[256], m[400];
    if (!g_dv_shown) return;
    if (!g_dv_bytes) { suite_set_status("Ready"); return; }
    {
        if (g_dv_state == 3) { suite_set_status(DV_MSG_FAILED); return; }
        if (g_dv_state == 1) { suite_set_status("Opening the document..."); return; }
        if (g_dv_printing) return;              /* the print job reports itself */
    }
    doc_url_host(g_dv_from, host, sizeof host);
    _snprintf(m, sizeof m, "%s document from %s, %lu bytes.",
              doc_kind_name(g_dv_doc_kind), host[0] ? host : "(unknown host)",
              (unsigned long)g_dv_len);
    m[sizeof m - 1] = 0;
    suite_set_status(m);
}

/* ---- layout ---------------------------------------------------------- */

static BOOL dv_is_view(void)
{
    return g_dv_bytes && g_dv_state != 3;
}

static void dv_layout(void)
{
    static const int widths[DV_NSTRIP] = { 75, 75, 100, 75, 75, 48, 75, 75, 75, 75, 75 };
    RECT rc;
    int w, i, x;
    BOOL pdf, failed;
    if (!g_dv_panel) return;
    GetClientRect(g_dv_panel, &rc);
    w = rc.right - 2 * DV_MARGIN;
    if (w < 100) w = 100;
    pdf = dv_is_view();
    failed = g_dv_bytes && g_dv_state == 3;

    MoveWindow(g_dv_kind,    DV_MARGIN, DV_MARGIN,      w, 20, TRUE);
    MoveWindow(g_dv_summary, DV_MARGIN, DV_MARGIN + 28, w, 20, TRUE);
    MoveWindow(g_dv_url,     DV_MARGIN, DV_MARGIN + 56, w, 20, TRUE);
    MoveWindow(g_dv_msg,     DV_MARGIN, DV_MARGIN + 92, w, 20, TRUE);
    ShowWindow(g_dv_kind,    pdf ? SW_HIDE : SW_SHOW);
    ShowWindow(g_dv_summary, pdf ? SW_HIDE : SW_SHOW);
    ShowWindow(g_dv_url,     pdf ? SW_HIDE : SW_SHOW);
    ShowWindow(g_dv_msg,     failed ? SW_SHOW : SW_HIDE);

    /* the strip, in groups: pages | zoom | fits | Save Print Info */
    x = 8;
    for (i = 0; i < DV_NSTRIP; i++) {
        int gap = (i == 3 || i == 6 || i == 8) ? 14 : 4;
        if (i > 0) x += gap;
        if (i == 2 || i == 5)
            MoveWindow(g_dv_btn[i], x, 6 + 5, widths[i], DV_BTN_H - 5, TRUE);   /* STATIC text */
        else
            MoveWindow(g_dv_btn[i], x, 6, widths[i], DV_BTN_H, TRUE);
        ShowWindow(g_dv_btn[i], pdf ? SW_SHOW : SW_HIDE);
        x += widths[i];
    }
    MoveWindow(g_dv_view, 0, DV_STRIP_H, rc.right, rc.bottom > DV_STRIP_H ? rc.bottom - DV_STRIP_H : 0, TRUE);
    ShowWindow(g_dv_view, pdf ? SW_SHOW : SW_HIDE);
}

/* ---- the page view ----------------------------------------------------- */

static void dv_view_size(int *cw, int *ch)
{
    RECT rc;
    GetClientRect(g_dv_view, &rc);
    *cw = rc.right; *ch = rc.bottom;
}

static void dv_scroll_setup(void)
{
    SCROLLINFO si;
    int cw, ch, tw, th;
    if (!g_dv_view) return;
    dv_view_size(&cw, &ch);
    tw = g_dv_bmp ? g_dv_bw + 2 * DV_PAGE_GAP : 0;
    th = g_dv_bmp ? g_dv_bh + 2 * DV_PAGE_GAP : 0;
    if (g_dv_sx > tw - cw) g_dv_sx = tw - cw;
    if (g_dv_sy > th - ch) g_dv_sy = th - ch;
    if (g_dv_sx < 0) g_dv_sx = 0;
    if (g_dv_sy < 0) g_dv_sy = 0;
    ZeroMemory(&si, sizeof si);
    si.cbSize = sizeof si;
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL;
    si.nMin = 0;
    si.nMax = tw > 0 ? tw - 1 : 0; si.nPage = (UINT)cw; si.nPos = g_dv_sx;
    SetScrollInfo(g_dv_view, SB_HORZ, &si, TRUE);
    si.nMax = th > 0 ? th - 1 : 0; si.nPage = (UINT)ch; si.nPos = g_dv_sy;
    SetScrollInfo(g_dv_view, SB_VERT, &si, TRUE);
}

static void dv_set_image(DrPageImage *img)
{
    BITMAPINFO bi;
    void *bits = NULL;
    HDC dc;
    if (g_dv_bmp) { DeleteObject(g_dv_bmp); g_dv_bmp = NULL; }
    g_dv_bw = g_dv_bh = 0;
    if (!img || !img->bgra) return;
    ZeroMemory(&bi, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = img->w;
    bi.bmiHeader.biHeight = -img->h;            /* top-down */
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    dc = GetDC(NULL);
    g_dv_bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    ReleaseDC(NULL, dc);
    if (!g_dv_bmp || !bits) { if (g_dv_bmp) DeleteObject(g_dv_bmp); g_dv_bmp = NULL; return; }
    memcpy(bits, img->bgra, (size_t)img->w * img->h * 4);
    GdiFlush();
    g_dv_bw = img->w; g_dv_bh = img->h;
    g_dv_pw_pt = img->page_w_pt; g_dv_ph_pt = img->page_h_pt;
}

static void dv_view_paint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps), mem;
    HBITMAP back, oldb;
    RECT rc;
    HBRUSH grey = CreateSolidBrush(RGB(128, 128, 128));
    GetClientRect(hwnd, &rc);
    mem = CreateCompatibleDC(dc);
    back = CreateCompatibleBitmap(dc, rc.right > 0 ? rc.right : 1, rc.bottom > 0 ? rc.bottom : 1);
    oldb = (HBITMAP)SelectObject(mem, back);
    FillRect(mem, &rc, grey);
    if (g_dv_bmp) {
        int x = DV_PAGE_GAP - g_dv_sx, y = DV_PAGE_GAP - g_dv_sy;
        HDC src = CreateCompatibleDC(dc);
        HBITMAP o;
        RECT sh, fr;
        if (g_dv_bw + 2 * DV_PAGE_GAP <= rc.right) x = (rc.right - g_dv_bw) / 2;
        if (g_dv_bh + 2 * DV_PAGE_GAP <= rc.bottom) y = (rc.bottom - g_dv_bh) / 2;
        SetRect(&sh, x + 3, y + 3, x + g_dv_bw + 3, y + g_dv_bh + 3);   /* the shadow */
        FillRect(mem, &sh, (HBRUSH)GetStockObject(BLACK_BRUSH));
        o = (HBITMAP)SelectObject(src, g_dv_bmp);
        BitBlt(mem, x, y, g_dv_bw, g_dv_bh, src, 0, 0, SRCCOPY);
        SelectObject(src, o);
        DeleteDC(src);
        SetRect(&fr, x - 1, y - 1, x + g_dv_bw + 1, y + g_dv_bh + 1);
        FrameRect(mem, &fr, (HBRUSH)GetStockObject(BLACK_BRUSH));
    } else if (g_dv_state == 1 || g_dv_state == 2) {
        const char *t = g_dv_page_bad ? "This page could not be shown."
                      : (g_dv_state == 1 ? "Opening the document..." : "Drawing the page...");
        HFONT of;
        SetBkMode(mem, TRANSPARENT);
        SetTextColor(mem, RGB(255, 255, 255));
        of = (HFONT)SelectObject(mem, w31_system_font());
        DrawTextA(mem, t, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(mem, of);
    }
    BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldb);
    DeleteObject(back);
    DeleteDC(mem);
    DeleteObject(grey);
    EndPaint(hwnd, &ps);
}

static void dv_scroll(int bar, int code, int thumb)
{
    SCROLLINFO si;
    int pos, maxpos;
    ZeroMemory(&si, sizeof si);
    si.cbSize = sizeof si;
    si.fMask = SIF_ALL;
    GetScrollInfo(g_dv_view, bar, &si);
    pos = si.nPos;
    switch (code) {
    case SB_LINEUP:        pos -= 40; break;
    case SB_LINEDOWN:      pos += 40; break;
    case SB_PAGEUP:        pos -= (int)si.nPage; break;
    case SB_PAGEDOWN:      pos += (int)si.nPage; break;
    case SB_THUMBTRACK:
    case SB_THUMBPOSITION: pos = thumb; break;
    case SB_TOP:           pos = 0; break;
    case SB_BOTTOM:        pos = si.nMax; break;
    default: return;
    }
    maxpos = si.nMax - (int)si.nPage + 1;
    if (pos > maxpos) pos = maxpos;
    if (pos < 0) pos = 0;
    if (bar == SB_VERT) g_dv_sy = pos; else g_dv_sx = pos;
    dv_scroll_setup();
    InvalidateRect(g_dv_view, NULL, FALSE);
}

static void dv_goto(int page)
{
    if (g_dv_state != 2) return;
    if (page < 0) page = 0;
    if (page > g_dv_pages - 1) page = g_dv_pages - 1;
    if (page == g_dv_page) return;
    g_dv_page = page;
    g_dv_sy = 0;
    dv_update_strip();
    dv_request();
}

static LRESULT CALLBACK DvPageProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT:      dv_view_paint(hwnd); return 0;
    case WM_SIZE:
        dv_scroll_setup();
        InvalidateRect(hwnd, NULL, FALSE);
        if (g_dv_state == 2 && g_dv_mode != DR_MODE_ZOOM && g_dv_panel)
            SetTimer(g_dv_panel, DV_TIMER_FIT, 250, NULL);   /* re-fit once the size settles */
        return 0;
    case WM_VSCROLL: dv_scroll(SB_VERT, LOWORD(wp), HIWORD(wp)); return 0;
    case WM_HSCROLL: dv_scroll(SB_HORZ, LOWORD(wp), HIWORD(wp)); return 0;
    case WM_MOUSEWHEEL: {
        int d = GET_WHEEL_DELTA_WPARAM(wp), i, n = (d > 0 ? d : -d) / 40;
        if (n < 1) n = 1;
        for (i = 0; i < n; i++) dv_scroll(SB_VERT, d > 0 ? SB_LINEUP : SB_LINEDOWN, 0);
        return 0;
    }
    case WM_LBUTTONDOWN: SetFocus(hwnd); return 0;
    case WM_GETDLGCODE:  return DLGC_WANTALLKEYS | DLGC_WANTARROWS;
    case WM_KEYDOWN:
        switch (wp) {
        case VK_PRIOR: dv_goto(g_dv_page - 1); return 0;
        case VK_NEXT:  dv_goto(g_dv_page + 1); return 0;
        case VK_HOME:  dv_goto(0); return 0;
        case VK_END:   dv_goto(g_dv_pages - 1); return 0;
        case VK_UP:    dv_scroll(SB_VERT, SB_LINEUP, 0); return 0;
        case VK_DOWN:  dv_scroll(SB_VERT, SB_LINEDOWN, 0); return 0;
        case VK_LEFT:  dv_scroll(SB_HORZ, SB_LINEUP, 0); return 0;
        case VK_RIGHT: dv_scroll(SB_HORZ, SB_LINEDOWN, 0); return 0;
        }
        break;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

/* ---- the strip --------------------------------------------------------- */

static int dv_shown_zoom(void)
{
    if (g_dv_mode == DR_MODE_ZOOM) return g_dv_zoom;
    if (g_dv_bmp && g_dv_pw_pt > 0) return (int)(g_dv_bw * 1000.0f / (g_dv_pw_pt * 96.0f / 72.0f) + 0.5f);
    return 0;
}

static void dv_update_strip(void)
{
    char t[64];
    int z = dv_shown_zoom();
    BOOL ready = g_dv_state == 2, idle = ready && !g_dv_printing;
    if (!g_dv_panel) return;
    if (ready) _snprintf(t, sizeof t, "Page %d of %d", g_dv_page + 1, g_dv_pages);
    else       lstrcpyA(t, "Page - of -");
    t[sizeof t - 1] = 0;
    SetWindowTextA(g_dv_btn[2], t);
    if (z > 0) _snprintf(t, sizeof t, "%d%%", (z + 5) / 10); else t[0] = 0;
    t[sizeof t - 1] = 0;
    SetWindowTextA(g_dv_btn[5], t);
    EnableWindow(g_dv_btn[0], ready && g_dv_page > 0);
    EnableWindow(g_dv_btn[1], ready && g_dv_page < g_dv_pages - 1);
    EnableWindow(g_dv_btn[3], ready && (z == 0 || z > g_dv_zooms[0] + 5));
    EnableWindow(g_dv_btn[4], ready && (z == 0 || z < g_dv_zooms[DV_NZOOMS - 1] - 5));
    EnableWindow(g_dv_btn[6], ready);
    EnableWindow(g_dv_btn[7], ready);
    EnableWindow(g_dv_btn[8], g_dv_bytes != NULL);          /* Save: the original bytes */
    EnableWindow(g_dv_btn[9], idle);
    EnableWindow(g_dv_btn[10], ready);
}

static void dv_zoom_step(int dir)
{
    int z = dv_shown_zoom(), i, nz = 1000;
    if (dir > 0) {
        nz = g_dv_zooms[DV_NZOOMS - 1];
        for (i = 0; i < DV_NZOOMS; i++) if (g_dv_zooms[i] > z + 5) { nz = g_dv_zooms[i]; break; }
    } else {
        nz = g_dv_zooms[0];
        for (i = DV_NZOOMS - 1; i >= 0; i--) if (g_dv_zooms[i] < z - 5) { nz = g_dv_zooms[i]; break; }
    }
    g_dv_mode = DR_MODE_ZOOM;
    g_dv_zoom = nz;
    dv_update_strip();
    dv_request();
}

/* ---- requests and replies --------------------------------------------- */

static void dv_request(void)
{
    DvJob *j;
    int cw, ch;
    if (g_dv_state != 2 || !g_dv_sess) return;
    if (g_dv_busy) { g_dv_want = TRUE; return; }
    j = (DvJob *)calloc(1, sizeof *j);
    if (!j) return;
    dv_view_size(&cw, &ch);
    j->op = 1; j->reply = g_dv_panel; j->gen = g_dv_gen; j->s = g_dv_sess;
    j->page = g_dv_page; j->mode = g_dv_mode; j->zoom = g_dv_zoom;
    /* the box the fits fill: the view less the grey margins */
    j->bw = cw - 2 * DV_PAGE_GAP;
    j->bh = ch - 2 * DV_PAGE_GAP;
    if (j->bw < 50) j->bw = 50;
    if (j->bh < 50) j->bh = 50;
    g_dv_want = FALSE;
    g_dv_busy = TRUE;
    if (!dv_start(j)) g_dv_busy = FALSE;
}

static void dv_fail(void)
{
    g_dv_state = 3;
    if (g_dv_sess) { dr_kill(g_dv_sess->client); dv_session_release(g_dv_sess); g_dv_sess = NULL; }
    dv_set_image(NULL);
    if (g_dv_msg) SetWindowTextA(g_dv_msg, DV_MSG_FAILED);
    dv_layout();
    dv_update_strip();
    dv_status();
}

static void dv_on_opened(unsigned gen, DvSession *s)
{
    BOOL mine = (gen == g_dv_gen && s == g_dv_sess);
    DrClient *c = s->client;
    dv_session_release(s);                  /* the worker's reference */
    if (!mine) return;
    g_dv_busy = FALSE;
    if (!c) { dv_fail(); return; }
    g_dv_pages = dr_page_count(c);
    lstrcpynA(g_dv_title, dr_title(c), sizeof g_dv_title);
    g_dv_state = 2;
    g_dv_page = 0;
    dv_layout();
    dv_update_strip();
    dv_status();
    dv_request();
}

static void dv_on_page(unsigned gen, DvResult *r)
{
    if (gen != g_dv_gen) { if (r) free(r->img.bgra); free(r); return; }
    g_dv_busy = FALSE;
    if (!r || !r->alive) {
        if (r) free(r->img.bgra);
        free(r);
        dv_fail();
        return;
    }
    if (r->ok) { g_dv_page_bad = FALSE; dv_set_image(&r->img); }
    else       { g_dv_page_bad = TRUE;  dv_set_image(NULL); }
    free(r->img.bgra);
    free(r);
    dv_scroll_setup();
    InvalidateRect(g_dv_view, NULL, FALSE);
    dv_update_strip();
    if (g_dv_want) dv_request();
    else dv_status();
}

/* ---- Save, Info, Print ------------------------------------------------- */

static void dv_default_name(wchar_t *out, size_t cap)
{
    const char *slash = NULL, *e;
    char name[MAX_PATH];
    size_t n;
    for (e = g_dv_from; *e && *e != '?' && *e != '#'; e++) if (*e == '/') slash = e;
    if (slash && slash + 1 < e) {
        n = (size_t)(e - slash - 1);
        if (n >= sizeof name) n = sizeof name - 1;
        memcpy(name, slash + 1, n);
        name[n] = 0;
    } else {
        lstrcpyA(name, g_dv_doc_kind == DOC_DJVU ? "document.djvu" : "document.pdf");
    }
    for (n = 0; name[n]; n++)
        if (strchr("\\/:*?\"<>|%", name[n]) || (unsigned char)name[n] < 32) name[n] = '_';
    if (!MultiByteToWideChar(CP_UTF8, 0, name, -1, out, (int)cap)) lstrcpynW(out, L"document.pdf", (int)cap);
}

static void dv_info_box(const char *caption, const char *body)
{
    w31_info_t info;
    ZeroMemory(&info, sizeof info);
    info.caption = caption;
    info.body = body;
    info.buttons = W31INFO_OK;
    info.max_lines = 16;
    w31_info_dialog(GetAncestor(g_dv_panel, GA_ROOT), &info);
}

static void dv_save(void)
{
    OPENFILENAMEW ofn;
    wchar_t path[MAX_PATH];
    HANDLE f;
    DWORD put = 0;
    BOOL ok;
    unsigned char *bytes;
    size_t len = g_dv_len;
    BOOL djvu = g_dv_doc_kind == DOC_DJVU;
    if (!g_dv_bytes) return;
    /* a copy: the next document may arrive while the dialog is open */
    bytes = (unsigned char *)malloc(len);
    if (!bytes) { dv_info_box("Save Document", "The document could not be saved."); return; }
    memcpy(bytes, g_dv_bytes, len);
    dv_default_name(path, MAX_PATH);
    ZeroMemory(&ofn, sizeof ofn);
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner   = GetAncestor(g_dv_panel, GA_ROOT);
    ofn.lpstrFilter = djvu ? L"DjVu Files (*.djvu;*.djv)\0*.djvu;*.djv\0All Files (*.*)\0*.*\0"
                           : L"PDF Files (*.pdf)\0*.pdf\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile   = path;
    ofn.nMaxFile    = MAX_PATH;
    ofn.lpstrTitle  = L"Save Document";
    ofn.lpstrDefExt = djvu ? L"djvu" : L"pdf";
    ofn.Flags       = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
    if (!W31_UNHOOKED(GetSaveFileNameW(&ofn))) { free(bytes); return; }
    /* the bytes exactly as they came: nothing is re-written */
    f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    ok = f != INVALID_HANDLE_VALUE && WriteFile(f, bytes, (DWORD)len, &put, NULL) && put == len;
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    free(bytes);
    if (ok) {
        char m[MAX_PATH * 3 + 16], p8[MAX_PATH * 3];
        if (!WideCharToMultiByte(CP_ACP, 0, path, -1, p8, sizeof p8, NULL, NULL)) lstrcpyA(p8, "the chosen file");
        _snprintf(m, sizeof m, "Saved %s", p8);
        m[sizeof m - 1] = 0;
        suite_set_status(m);
    } else {
        if (f != INVALID_HANDLE_VALUE) DeleteFileW(path);
        dv_info_box("Save Document", "The document could not be saved.");
    }
}

static void dv_show_info(void)
{
    char body[2400], title[1024];
    wchar_t tw[512];
    double wi = g_dv_pw_pt / 72.0, hi = g_dv_ph_pt / 72.0;
    title[0] = 0;                       /* UTF-8 from the PDF; the box is ANSI */
    if (MultiByteToWideChar(CP_UTF8, 0, g_dv_title, -1, tw, 512))
        WideCharToMultiByte(CP_ACP, 0, tw, -1, title, sizeof title, NULL, NULL);
    title[sizeof title - 1] = 0;
    if (g_dv_doc_kind == DOC_DJVU) title[0] = 0;
    _snprintf(body, sizeof body,
              "Type: %s\r\n"
              "%s%s%s"
              "Pages: %d\r\n"
              "Page %d: %.2f x %.2f in (%.0f x %.0f mm)\r\n"
              "Size: %lu bytes\r\n"
              "From: %s\r\n"
              "\r\n"
              "%s"
              "Teletext Navigator draws this document in a separate process "
              "that has no network access and cannot change your files. "
              "%s",
              doc_kind_name(g_dv_doc_kind),
              g_dv_doc_kind == DOC_PDF ? "Title: " : "",
              g_dv_doc_kind == DOC_PDF ? (title[0] ? title : "(none)") : "",
              g_dv_doc_kind == DOC_PDF ? "\r\n" : "",
              g_dv_pages,
              g_dv_page + 1, wi, hi, wi * 25.4, hi * 25.4,
              (unsigned long)g_dv_len,
              g_dv_from,
              g_dv_doc_kind != DOC_PDF ? ""
                : g_dv_jpx ? "JPEG 2000 images: shown (a Teletext host)\r\n\r\n"
                           : "JPEG 2000 images: not shown; grey boxes in their place (not a Teletext host)\r\n\r\n",
              g_dv_doc_kind == DOC_PDF ? "Links, forms and scripts in the document are not run."
                                       : "Links in the document are not followed.");
    body[sizeof body - 1] = 0;
    dv_info_box("Document Info", body);
}

typedef struct DvPrint {
    HWND       reply;
    unsigned   gen;
    DvSession *s;
    HDC        dc;
    HGLOBAL    devmode, devnames;
    int        from, to;            /* 0-based, inclusive */
    wchar_t    name[300];
} DvPrint;

/* The print job, on its own thread: each page is drawn by the helper at
 * the printer's resolution (DR_MAX_PIXELS_SIDE a side at most) to fit the
 * printable area, and stretched there by GDI. */
static DWORD WINAPI dv_print_worker(LPVOID arg)
{
    DvPrint *p = (DvPrint *)arg;
    DOCINFOW di;
    int pg, ok = 1, alive;
    int pw = GetDeviceCaps(p->dc, HORZRES), ph = GetDeviceCaps(p->dc, VERTRES);
    ZeroMemory(&di, sizeof di);
    di.cbSize = sizeof di;
    di.lpszDocName = p->name;
    if (StartDocW(p->dc, &di) <= 0) ok = 0;
    for (pg = p->from; ok && pg <= p->to; pg++) {
        DrPageImage img;
        char err[160];
        int bw = pw > DR_MAX_PIXELS_SIDE ? DR_MAX_PIXELS_SIDE : pw;
        int bh = ph > DR_MAX_PIXELS_SIDE ? DR_MAX_PIXELS_SIDE : ph;
        PostMessageA(p->reply, WM_DV_PRINTING, (WPARAM)p->gen, (LPARAM)(pg + 1));
        if (!dr_render(p->s->client, pg, DR_MODE_FIT_PAGE, 0, bw, bh, &img, err, sizeof err)) { ok = 0; break; }
        if (StartPage(p->dc) <= 0) { free(img.bgra); ok = 0; break; }
        {
            BITMAPINFO bi;
            double sx = (double)pw / img.w, sy = (double)ph / img.h, s = sx < sy ? sx : sy;
            int dw = (int)(img.w * s), dh = (int)(img.h * s);
            ZeroMemory(&bi, sizeof bi);
            bi.bmiHeader.biSize = sizeof bi.bmiHeader;
            bi.bmiHeader.biWidth = img.w;
            bi.bmiHeader.biHeight = -img.h;
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            bi.bmiHeader.biCompression = BI_RGB;
            SetStretchBltMode(p->dc, HALFTONE);
            SetBrushOrgEx(p->dc, 0, 0, NULL);
            if (StretchDIBits(p->dc, (pw - dw) / 2, (ph - dh) / 2, dw, dh, 0, 0, img.w, img.h,
                              img.bgra, &bi, DIB_RGB_COLORS, SRCCOPY) == 0) ok = 0;
        }
        free(img.bgra);
        if (EndPage(p->dc) <= 0) ok = 0;
    }
    if (ok) EndDoc(p->dc); else AbortDoc(p->dc);
    DeleteDC(p->dc);
    if (p->devmode) GlobalFree(p->devmode);
    if (p->devnames) GlobalFree(p->devnames);
    alive = dr_alive(p->s->client);
    dv_session_release(p->s);
    PostMessageA(p->reply, WM_DV_PRINTED, (WPARAM)p->gen, (LPARAM)(ok ? 1 : (alive ? 0 : -1)));
    free(p);
    return 0;
}

static void dv_print(void)
{
    PRINTDLGW pd;
    DvPrint *p;
    HANDLE t;
    wchar_t nm[MAX_PATH];
    unsigned gen = g_dv_gen;
    BOOL chosen;
    if (g_dv_state != 2 || g_dv_busy || g_dv_printing || !g_dv_sess) return;
    ZeroMemory(&pd, sizeof pd);
    pd.lStructSize = sizeof pd;
    pd.hwndOwner   = GetAncestor(g_dv_panel, GA_ROOT);
    pd.Flags       = PD_RETURNDC | PD_NOSELECTION;
    pd.nMinPage    = 1;
    pd.nMaxPage    = (WORD)(g_dv_pages > 65535 ? 65535 : g_dv_pages);
    pd.nFromPage   = 1;
    pd.nToPage     = pd.nMaxPage;
    pd.nCopies     = 1;
    /* The session is taken before the dialog opens: a resize behind it must
     * not start a render beside the print job. And the next document may
     * arrive while it is open: then nothing is printed. */
    g_dv_busy = TRUE;
    chosen = W31_UNHOOKED(PrintDlgW(&pd));
    if (!chosen || !pd.hDC || gen != g_dv_gen || g_dv_state != 2 || !g_dv_sess) {
        if (pd.hDC) DeleteDC(pd.hDC);
        if (pd.hDevMode) GlobalFree(pd.hDevMode);
        if (pd.hDevNames) GlobalFree(pd.hDevNames);
        if (gen == g_dv_gen) { g_dv_busy = FALSE; if (g_dv_want) dv_request(); }
        return;
    }
    p = (DvPrint *)calloc(1, sizeof *p);
    if (!p) {
        g_dv_busy = FALSE;
        DeleteDC(pd.hDC);
        if (pd.hDevMode) GlobalFree(pd.hDevMode);
        if (pd.hDevNames) GlobalFree(pd.hDevNames);
        return;
    }
    p->reply = g_dv_panel; p->gen = g_dv_gen; p->s = g_dv_sess;
    p->dc = pd.hDC; p->devmode = pd.hDevMode; p->devnames = pd.hDevNames;
    if (pd.Flags & PD_PAGENUMS) {
        p->from = (int)pd.nFromPage - 1; p->to = (int)pd.nToPage - 1;
        if (p->from < 0) p->from = 0;
        if (p->to > g_dv_pages - 1) p->to = g_dv_pages - 1;
        if (p->to < p->from) p->to = p->from;
    } else {
        p->from = 0; p->to = g_dv_pages - 1;
    }
    dv_default_name(nm, MAX_PATH);
    _snwprintf(p->name, 299, L"Teletext Navigator - %s", nm);
    p->name[299] = 0;
    InterlockedIncrement(&p->s->refs);
    g_dv_printing = TRUE;
    g_dv_busy = TRUE;
    dv_update_strip();
    t = CreateThread(NULL, 0, dv_print_worker, p, 0, NULL);
    if (!t) {
        InterlockedDecrement(&p->s->refs);
        DeleteDC(p->dc);
        if (p->devmode) GlobalFree(p->devmode);
        if (p->devnames) GlobalFree(p->devnames);
        free(p);
        g_dv_printing = FALSE;
        g_dv_busy = FALSE;
        dv_update_strip();
        return;
    }
    CloseHandle(t);
}

/* ---- the panel ----------------------------------------------------------- */

static LRESULT CALLBACK DvProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_ERASEBKGND: {
        RECT rc;
        HBRUSH br = CreateSolidBrush(W31_FACE);
        GetClientRect(hwnd, &rc);
        FillRect((HDC)wp, &rc, br);
        DeleteObject(br);
        return 1;
    }
    case WM_SIZE:
        dv_layout();
        return 0;
    case WM_CTLCOLORSTATIC:
        return (LRESULT)w31_ctlcolor(msg, (HDC)wp, (HWND)lp);
    case WM_TIMER:
        if (wp == DV_TIMER_FIT) {
            KillTimer(hwnd, DV_TIMER_FIT);
            if (g_dv_state == 2 && g_dv_mode != DR_MODE_ZOOM) dv_request();
        }
        return 0;
    case WM_COMMAND:
        if (HIWORD(wp) == BN_CLICKED) {
            switch (LOWORD(wp)) {
            case IDC_DV_PREV:     dv_goto(g_dv_page - 1); break;
            case IDC_DV_NEXT:     dv_goto(g_dv_page + 1); break;
            case IDC_DV_ZOOMOUT:  dv_zoom_step(-1); break;
            case IDC_DV_ZOOMIN:   dv_zoom_step(+1); break;
            case IDC_DV_FITPAGE:  g_dv_mode = DR_MODE_FIT_PAGE;  g_dv_sx = g_dv_sy = 0; dv_request(); break;
            case IDC_DV_FITWIDTH: g_dv_mode = DR_MODE_FIT_WIDTH; g_dv_sx = 0; dv_request(); break;
            case IDC_DV_SAVE:     dv_save(); break;
            case IDC_DV_PRINT:    dv_print(); break;
            case IDC_DV_INFO:     dv_show_info(); break;
            default: return DefWindowProcA(hwnd, msg, wp, lp);
            }
            if (g_dv_view && IsWindowVisible(g_dv_view)) SetFocus(g_dv_view);
            return 0;
        }
        break;
    case WM_DV_OPENED:
        dv_on_opened((unsigned)wp, (DvSession *)lp);
        return 0;
    case WM_DV_PAGE:
        dv_on_page((unsigned)wp, (DvResult *)lp);
        return 0;
    case WM_DV_PRINTING:
        if ((unsigned)wp == g_dv_gen && g_dv_shown) {
            char m[96];
            _snprintf(m, sizeof m, "Printing page %d...", (int)lp);
            m[sizeof m - 1] = 0;
            suite_set_status(m);
        }
        return 0;
    case WM_DV_PRINTED:
        if ((unsigned)wp != g_dv_gen) return 0;
        g_dv_printing = FALSE;
        g_dv_busy = FALSE;
        if ((int)lp < 0) { dv_fail(); return 0; }
        if (g_dv_shown) suite_set_status((int)lp > 0 ? "Printed." : "The document could not be printed.");
        dv_update_strip();
        if (g_dv_want) dv_request();
        return 0;
    case WM_DESTROY:
        /* goes with the main window: the helper is ended, the bytes freed */
        g_dv_gen++;
        if (g_dv_sess) { dr_kill(g_dv_sess->client); dv_session_release(g_dv_sess); g_dv_sess = NULL; }
        dv_set_image(NULL);
        free(g_dv_bytes);
        g_dv_bytes = NULL;
        g_dv_len = 0;
        g_dv_panel = NULL;
        g_dv_view = NULL;
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static HWND dv_static(HINSTANCE hInst, int id)
{
    return CreateWindowA("STATIC", "", WS_CHILD | WS_VISIBLE | SS_LEFTNOWORDWRAP | SS_NOPREFIX,
        0, 0, 10, 10, g_dv_panel, (HMENU)(INT_PTR)id, hInst, NULL);
}

static void dv_create(HWND content)
{
    static BOOL registered = FALSE;
    static const char *labels[DV_NSTRIP] = { "Previous", "Next", "", "Zoom Out", "Zoom In", "",
                                             "Fit Page", "Fit Width", "Save...", "Print...", "Info..." };
    HINSTANCE hInst = GetModuleHandleA(NULL);
    RECT rc;
    int i;
    wchar_t v[32];
    if (!registered) {
        WNDCLASSEXA wc;
        ZeroMemory(&wc, sizeof wc);
        wc.cbSize        = sizeof wc;
        wc.lpfnWndProc   = DvProc;
        wc.hInstance     = hInst;
        wc.hCursor       = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
        wc.lpszClassName = DV_CLASS;
        RegisterClassExA(&wc);
        wc.lpfnWndProc   = DvPageProc;
        wc.lpszClassName = DV_PAGE_CLASS;
        RegisterClassExA(&wc);
        registered = TRUE;
    }
    /* [Document] RenderTimeoutMs: the watchdog, 15000 by default */
    suite_config_get_w(L"Document", L"RenderTimeoutMs", L"", v, 32);
    if (v[0]) dr_set_timeout((DWORD)_wtoi(v));

    GetClientRect(content, &rc);
    /* No WS_EX_CONTROLPARENT (the Archie trap of 2026-07-24). */
    g_dv_panel = CreateWindowExA(0, DV_CLASS, "",
        WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
        0, 0, rc.right - rc.left, rc.bottom - rc.top,
        content, NULL, hInst, NULL);
    if (!g_dv_panel) return;
    g_dv_kind    = dv_static(hInst, IDC_DV_KIND);
    g_dv_summary = dv_static(hInst, IDC_DV_SUMMARY);
    g_dv_url     = dv_static(hInst, IDC_DV_URL);
    g_dv_msg     = dv_static(hInst, IDC_DV_MESSAGE);
    for (i = 0; i < DV_NSTRIP; i++) {
        if (i == 2 || i == 5)
            g_dv_btn[i] = CreateWindowA("STATIC", "", WS_CHILD | SS_CENTER | SS_NOPREFIX,
                0, 0, 10, 10, g_dv_panel, (HMENU)(INT_PTR)(IDC_DV_PREV + i), hInst, NULL);
        else
            g_dv_btn[i] = CreateWindowA("BUTTON", labels[i], WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON,
                0, 0, 10, 10, g_dv_panel, (HMENU)(INT_PTR)(IDC_DV_PREV + i), hInst, NULL);
    }
    g_dv_view = CreateWindowExA(0, DV_PAGE_CLASS, "",
        WS_CHILD | WS_VSCROLL | WS_HSCROLL | WS_TABSTOP,
        0, 0, 10, 10, g_dv_panel, (HMENU)(INT_PTR)IDC_DV_PAGE, hInst, NULL);
    dv_layout();
    dv_fill();
    dv_update_strip();
}

void docview_module_activate(HWND content)
{
    RECT rc;
    if (!g_dv_panel) dv_create(content);
    if (!g_dv_panel) return;
    g_dv_shown = TRUE;
    GetClientRect(content, &rc);
    MoveWindow(g_dv_panel, 0, 0, rc.right - rc.left, rc.bottom - rc.top, TRUE);
    ShowWindow(g_dv_panel, SW_SHOW);
    dv_status();
}

void docview_module_deactivate(HWND content)
{
    (void)content;
    g_dv_shown = FALSE;
    if (g_dv_panel) ShowWindow(g_dv_panel, SW_HIDE);
}

void docview_module_resize(HWND content, int w, int h)
{
    (void)content;
    if (g_dv_panel) MoveWindow(g_dv_panel, 0, 0, w, h, TRUE);
}

BOOL docview_module_on_command(HWND content, WPARAM wParam, LPARAM lParam)
{
    (void)content; (void)wParam; (void)lParam;
    return FALSE;
}

BOOL docview_module_has_unsaved(void) { return FALSE; }

void docview_open(int kind, unsigned char *bytes, size_t len, const char *url)
{
    /* the previous document's helper goes now */
    g_dv_gen++;
    if (g_dv_sess) { dr_kill(g_dv_sess->client); dv_session_release(g_dv_sess); g_dv_sess = NULL; }
    if (g_dv_panel) KillTimer(g_dv_panel, DV_TIMER_FIT);
    g_dv_busy = FALSE;
    g_dv_want = FALSE;
    g_dv_printing = FALSE;
    g_dv_page_bad = FALSE;
    dv_set_image(NULL);
    g_dv_state = 0;
    g_dv_pages = 0;
    g_dv_title[0] = 0;
    g_dv_page = 0;
    g_dv_mode = DR_MODE_FIT_PAGE;
    g_dv_zoom = 1000;
    g_dv_sx = g_dv_sy = 0;
    g_dv_pw_pt = g_dv_ph_pt = 0;

    free(g_dv_bytes);
    g_dv_bytes    = bytes;
    g_dv_len      = bytes ? len : 0;
    g_dv_doc_kind = kind;
    _snprintf(g_dv_from, sizeof g_dv_from, "%s", url ? url : "");
    g_dv_from[sizeof g_dv_from - 1] = 0;
    g_dv_jpx = kind == DOC_PDF && doc_url_is_teletext(g_dv_from);
    if (g_dv_msg) SetWindowTextA(g_dv_msg, "");

    if (g_dv_bytes && g_dv_panel) {
        DvSession *s = (DvSession *)calloc(1, sizeof *s);
        DvJob *j = (DvJob *)calloc(1, sizeof *j);
        unsigned char *copy = (unsigned char *)malloc(g_dv_len);
        if (s && j && copy) {
            s->refs = 1;
            g_dv_sess = s;
            memcpy(copy, g_dv_bytes, g_dv_len);
            j->op = 0; j->reply = g_dv_panel; j->gen = g_dv_gen; j->s = s;
            j->bytes = copy; j->len = g_dv_len;
            j->kind = kind; j->jpx = g_dv_jpx;
            g_dv_state = 1;
            g_dv_busy = TRUE;
            if (!dv_start(j)) { g_dv_busy = FALSE; dv_fail(); }
        } else {
            free(s); free(j); free(copy);
            dv_fail();
        }
    }
    dv_fill();
    dv_layout();
    dv_update_strip();
    dv_status();
    if (g_dv_view) InvalidateRect(g_dv_view, NULL, FALSE);
}
