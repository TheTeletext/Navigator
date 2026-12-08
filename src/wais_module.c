/*
 * wais_module.c - WAIS Search module: GUI + Z39.50-1988 orchestration.
 *
 * Navigator 2.1 (docs/2026-11-30_NAVIGATOR_21_WAIS_TAB.md): the tab in
 * the manner of the period Windows WAIS clients.
 *   Row 1: Sources (the WAIS-era word for a site list; picking one only
 *          fills Server, Port and Database), the three fields, editable by
 *          hand beyond any preset, and the Connect/Disconnect toggle.
 *   Row 2: "Tell me about:" with the query box below it; Enter runs it.
 *   RUN:   a large Windows 3.1 push button at the right of rows 2 and 3,
 *          the globe-in-a-lens art (IDB_W31_WAIS_RUN) over RUN in big bold
 *          letters.
 *   Row 3: the Web tab's Back and Forward buttons (web_toolbar), a titled
 *          box with View and Save for the selected document, the protocol.
 *   Below: the results, a list under recessed Score / Type / Title
 *          headers. A line is selected with the mouse or the arrow keys
 *          and opened with Enter or a double-click, as a Gopher item is;
 *          only its type icon and title take the highlight, never the
 *          score. The score is ten lamp segments relative to the top hit
 *          of the list. A document opens in the text pane in the list's
 *          place; Back returns to the list, Forward to the document.
 * The Doc # field and the old View button are gone (2.1).
 *
 * The orchestration drives the preserved freeWAIS-sf 2.2.14 protocol
 * code in src/wais/ directly inline (Navigator has no subprocess split
 * per BLUEPRINT 2 "Backend binary model"), mirroring the cli_search /
 * cli_fetch pattern from MGTWAIS/source/src/wais_cli_engine.c.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * This file is part of Teletext Navigator.
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 */

/* win_platform.h MUST come first: it includes winsock2.h before windows.h. */
#include "win_platform.h"
#include <commdlg.h>     /* the Save As dialog (before the WAIS headers: WORD) */

#include "wais_module.h"
#include "suite_w31.h"   /* the Connect/Disconnect toggle, buttons, icons */
#include "suite_shell.h"
#include "suite_sites.h" /* the Sources list (SITES_TAB_WAIS) */
#include "suite_config.h"/* the Downloads directory, for Save */
#include "suite_res.h"   /* IDB_W31_* */
#include "web_toolbar.h" /* Back and Forward, as the Web tab's */
#include "glyph_text.h"  /* letters Ubuntu Mono lacks (2026-12-07) */
#include "wais_title.h"  /* documents named in the title first (2026-12-01) */

#include "wais/cdialect.h"
#include "wais/cutil.h"
#include "wais/zutil.h"
#include "wais/wprot.h"
#include "wais/wutil.h"
#include "wais/wmessage.h"
#include "wais/sockets.h"
#include "wais/ui.h"

/* ztype1.h (via ui.h) does `#define WORD "sw"` for the Z39.50-1988 type-code
 * system, which clobbers the Windows WORD typedef and breaks LOWORD/HIWORD
 * macros used in WM_COMMAND handling. Restore Windows definition; the
 * protocol .c files are compiled separately and never see windows.h. */
#undef WORD

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

/* freeWAIS-sf transport uses g_wais_socket as the active socket. The
 * background probe writes to this directly so init_connection and
 * interpret_message can recv on it. */
extern SOCKET g_wais_socket;

/* Server bindings at startup: the first Source, Wikipedia (2.1). */
#define WAIS_DEFAULT_HOST    "wais.teletext.ca"
#define WAIS_DEFAULT_PORT    "210"
#define WAIS_DEFAULT_DB      "wikipedia"
#define WAIS_MAX_DOCS        40
#define WAIS_CHARS_PER_PAGE  10000
#define WAIS_DOC_MAX_BYTES   (1024 * 1024)

/* Module-local control IDs (1000+). The ids the 2.0 checks drive keep
 * their numbers: 1001 the query box, 1002 the button that runs it (RUN,
 * was Search), 1003-1006 the fields and the toggle. */
#define IDC_WAIS_SEARCH_EDIT     1001
#define IDC_WAIS_SEARCH_BTN      1002   /* RUN */
#define IDC_WAIS_SERVER_EDIT     1003
#define IDC_WAIS_PORT_EDIT       1004
#define IDC_WAIS_DB_EDIT         1005
#define IDC_WAIS_CONNECT_BTN     1006
#define IDC_WAIS_BACK_BTN        1007
#define IDC_WAIS_FWD_BTN         1008
/* 1009, the Doc # field, retired in 2.1 */
#define IDC_WAIS_VIEW_BTN        1010   /* now in the Retrieve Document box */
#define IDC_WAIS_OUTPUT          1011
#define IDC_WAIS_DISCONNECT_BTN  1012
#define IDC_WAIS_SOURCES         1013
#define IDC_WAIS_RESULTS         1014
#define IDC_WAIS_SAVE_BTN        1015

/* The module's own panels: the RUN button's, the Retrieve Document box
 * and the results (headers above the list). Each owns its children,
 * paints their owner-drawn parts and hands every WM_COMMAND to the
 * content panel, as web_toolbar's panel does. They are panels rather than
 * a BS_GROUPBOX among siblings because the Windows 3.1 hook gives every
 * child WS_CLIPSIBLINGS (suite_w31.c, CbtProc). */
#define WAIS_PANEL_CLASS  "NavWaisPanel"
#define WP_RUN            1
#define WP_GROUP          2
#define WP_RESULTS        3

#define WAIS_RUN_W        104     /* the RUN button */
#define WAIS_NAV_W        (3 + 2 * WTB_BTN_W + 3)
#define WAIS_GROUP_W      176     /* the Retrieve Document box */
#define WAIS_GROUP_BTN_W  75
#define WAIS_GROUP_BTN_H  23
#define WAIS_HDR_H        20      /* the recessed column headers */

/* The Score column: ten lamp segments (operator, 2026-11-30, ref60). */
#define WAIS_SEGS         10
#define WAIS_SEG_W        7
#define WAIS_SEG_PITCH    9
#define WAIS_COL_SCORE    (8 + WAIS_SEGS * WAIS_SEG_PITCH + 6)
#define WAIS_COL_TYPE     42      /* "Type" whole in its box, padding both sides (was 36) */
/* Lit: the Gopher+ lamp's own green (suite_shell.c lamp_paint, the lit
 * word), so the two indicators match. Unlit: button gray. */
#define WAIS_LAMP_LIT     RGB(0x49, 0xFF, 0x78)
#define WAIS_LAMP_UNLIT   RGB(0xC0, 0xC0, 0xC0)
#define WAIS_SEL_BAR      RGB(0x00, 0x00, 0x80)   /* Gopher's GOPHER_COL_SEL */

/* Live control handles. */
static HWND g_w_content;
static HWND g_w_search_lbl, g_w_search_edit, g_w_search_btn;   /* "Tell me about:", query, RUN */
static HWND g_w_sources_lbl, g_w_sources;
static HWND g_w_server_lbl, g_w_server_edit;
static HWND g_w_port_lbl,   g_w_port_edit;
static HWND g_w_db_lbl,     g_w_db_edit;
static HWND g_w_connect_btn, g_w_disconnect_btn;   /* 2026-11-11: Disconnect
                                                     retired (one toggle); NULL */
static HWND g_w_proto_lbl;
static HWND g_w_nav_panel, g_w_back_btn, g_w_fwd_btn;
static HWND g_w_run_panel;
static HWND g_w_group, g_w_view_btn, g_w_save_btn;
static HWND g_w_results_panel, g_w_list;
#define WM_WAIS_FOCUS (WM_USER + 64)   /* to the results panel, posted on activate: the shell takes the focus after it */
static HWND g_w_output;

static HFONT g_w_font_list = NULL;   /* the Gopher menu face (Ubuntu Mono 18 px) */
static HFONT g_w_font_run  = NULL;   /* RUN: MS Sans Serif bold, 24 px */
static int   g_w_row_h     = 20;

/* UI session gate. The Z39.50-1988 wire is stateless (each Search/View
 * opens its own connection), but the UI exposes a Connect/Disconnect
 * session like ARPANET FTP-Mail. Pre-connect: only Sources/Server/Port/
 * Database/Connect reachable. Connected: the query, RUN, the list and its
 * buttons, Disconnect reachable; Sources and the fields locked. */
static BOOL g_w_connected = FALSE;
static BOOL g_w_tab_shown = FALSE;   /* between activate and deactivate */
static BOOL g_w_filling   = FALSE;   /* a Source is filling the fields */

/* Subclasses. */
static WNDPROC g_orig_search_proc = NULL;
static WNDPROC g_orig_output_proc = NULL;
static WNDPROC g_orig_list_proc   = NULL;
/* each field's own previous WndProc, as a property (2026-11-26) */
#define WAIS_FIELD_OLD "NavWaisFieldOld"

/* True once the controls have been created. On subsequent activations we
 * just ShowWindow them back so all in-progress state (query, results,
 * selection, document, server/port/db values, scroll position) survives
 * module switches. */
static BOOL g_w_controls_created = FALSE;

/* Active server bindings (committed by Connect, used by Search/View). */
static char g_w_active_host[256];
static char g_w_active_port[16];
static char g_w_active_db[128];

/* The views: the results list or the document. */
static char *g_w_document_text = NULL;   /* the shown document, cleaned */
static int   g_w_doc_index     = -1;     /* its row in the results, -1 none */
static int   g_w_current_view  = 0;      /* 0 none, 1 results, 2 document */

static SearchResponseAPDU *g_w_response = NULL;
static WAISSearchResponse *g_w_info     = NULL;
static int                 g_w_count    = 0;
static long                g_w_top_score = 0;   /* the list's highest score */
/* Documents named in the title first (2026-12-01,
 * docs/2026-12-01_WAIS_Title_Promotion_Build.md): the display order.
 * g_w_order[row] = the hit's index in the server's list; rows below
 * g_w_promoted are the title matches. Identity when the setting is off or
 * nothing matched. Everything that turns a row into a hit goes through
 * wais_hit(), so the paint, the status line, View, Save and the
 * document-on-show test all follow it. The lamps do not: g_w_top_score is
 * the highest score of the whole list, whatever the order. */
static int                 g_w_order[WAIS_MAX_DOCS];
static int                 g_w_promoted = 0;

/* Forward declarations. */
static void wais_on_search(HWND content);
static void wais_on_view(HWND content);
static void wais_on_save(HWND content);
static void wais_on_connect(HWND content);
static void wais_on_disconnect(HWND content);
static void wais_show_view(int which);
static void wais_apply_view(void);
static void wais_update_buttons(void);
static void wais_set_output_text(const char *utf8);
static void wais_clear_results(void);
static void wais_status(HWND content, const char *text);
static void wais_set_connected_state(BOOL connected);
static void wais_cancel_job(BOOL discard);
static int  wais_job_running(void);
static void wais_status_selected(void);

/* ------------------------------------------------------------------ */
/* Status line helper: set and flush so the user sees the transition. */
/* ------------------------------------------------------------------ */

static void wais_status(HWND content, const char *text)
{
    HWND main_window;
    suite_set_status(text);
    main_window = GetParent(content);
    if (main_window) UpdateWindow(main_window);
}

/* UTF-8 (a title from the server) to the ANSI code page the status line
 * takes; letters it cannot hold become '?'. */
static void wais_utf8_to_ansi(const char *in, char *out, int cap)
{
    wchar_t w[512];
    int n;
    out[0] = '\0';
    if (!in) return;
    n = MultiByteToWideChar(CP_UTF8, 0, in, -1, w, 512);
    if (n <= 0) { strncpy(out, in, (size_t)cap - 1); out[cap - 1] = '\0'; return; }
    w[511] = 0;
    if (!WideCharToMultiByte(CP_ACP, 0, w, -1, out, cap, "?", NULL)) out[0] = '\0';
    out[cap - 1] = '\0';
}

/* ------------------------------------------------------------------ */
/* The results: one row per hit.                                       */
/* ------------------------------------------------------------------ */

/* Row i of the list (the display order) to its hit. */
static WAISDocumentHeader *wais_hit(int i)
{
    if (!g_w_info || !g_w_info->DocHeaders || i < 0 || i >= g_w_count) return NULL;
    if (i < WAIS_MAX_DOCS) i = g_w_order[i];
    return g_w_info->DocHeaders[i];
}

static void wais_order_identity(void)
{
    int i;
    for (i = 0; i < WAIS_MAX_DOCS; i++) g_w_order[i] = i;
    g_w_promoted = 0;
}

static int wais_selected(void)
{
    LRESULT s;
    if (!g_w_list || g_w_count <= 0) return -1;
    s = SendMessageA(g_w_list, LB_GETCURSEL, 0, 0);
    return (s == LB_ERR || s >= g_w_count) ? -1 : (int)s;
}

static const char *wais_hit_title(WAISDocumentHeader *h)
{
    const char *t = (h && h->Headline) ? trim_junk(h->Headline) : NULL;
    return (t && *t) ? t : "(no title)";
}

/* The score as lit lamp segments (operator, 2026-11-30): the top hit of
 * the list lights all ten; any other hit lights score / top * 10,
 * rounded half up; a non-zero score lights at least one; zero none. */
static int wais_lamps_for(long score, long top)
{
    long long n;
    if (score <= 0 || top <= 0) return 0;
    if (score >= top) return WAIS_SEGS;
    n = ((long long)score * 2 * WAIS_SEGS + top) / (2LL * top);
    if (n < 1) n = 1;
    if (n > WAIS_SEGS) n = WAIS_SEGS;
    return (int)n;
}

/* The Type column: the Gopher tab's 16-colour item icons, by the WAIS
 * document type the server names. Every hit is TEXT today; the others are
 * here so a server with pictures or sounds shows them as Gopher does. */
static int wais_icon_for_type(const char *t)
{
    if (!t || !*t)                         return IDB_W31_GT_TEXT;
    if (_strnicmp(t, "TEXT", 4) == 0)      return IDB_W31_GT_TEXT;   /* TEXT, TEXT-HTML */
    if (_stricmp(t, "WSRC") == 0)          return IDB_W31_GT_SEARCH; /* a source description */
    if (_stricmp(t, "GIF") == 0  || _stricmp(t, "JPEG") == 0 || _stricmp(t, "PICT") == 0 ||
        _stricmp(t, "TIFF") == 0 || _stricmp(t, "PNG") == 0  || _stricmp(t, "BMP") == 0 ||
        _stricmp(t, "IMAGE") == 0)         return IDB_W31_GT_IMAGE;
    if (_stricmp(t, "HTML") == 0)          return IDB_W31_GT_WEB;
    if (_stricmp(t, "WAV") == 0 || _stricmp(t, "AU") == 0 || _stricmp(t, "SND") == 0)
                                           return IDB_W31_GT_SOUND;
    if (_stricmp(t, "MPEG") == 0 || _stricmp(t, "QT") == 0) return IDB_W31_GT_VIDEO;
    if (_stricmp(t, "ZIP") == 0 || _stricmp(t, "BINARY") == 0) return IDB_W31_GT_BINARY;
    return IDB_W31_GT_UNKNOWN;
}

static const char *wais_type_name(const char *t)
{
    switch (wais_icon_for_type(t)) {
    case IDB_W31_GT_TEXT:   return "Text document";
    case IDB_W31_GT_IMAGE:  return "Picture";
    case IDB_W31_GT_SOUND:  return "Sound";
    case IDB_W31_GT_VIDEO:  return "Video";
    case IDB_W31_GT_WEB:    return "Web page";
    case IDB_W31_GT_SEARCH: return "Source description";
    default:                return "Document";
    }
}

static const char *wais_hit_type(WAISDocumentHeader *h)
{
    return (h && h->Types && h->Types[0]) ? h->Types[0] : "TEXT";
}

/* One row: the lamps (never highlighted), the type icon, the title. As
 * the Gopher tab: white ground, black title; the current line carries the
 * navy bar under its icon and title only, the title white on it. */
static void wais_paint_row(const DRAWITEMSTRUCT *d)
{
    HDC      hdc = d->hDC;
    RECT     rc  = d->rcItem, r;
    int      i   = (int)d->itemID;
    BOOL     sel = (d->itemState & ODS_SELECTED) != 0;
    WAISDocumentHeader *h;
    HBRUSH   white = g_w31_br_window ? g_w31_br_window : (HBRUSH)GetStockObject(WHITE_BRUSH);
    int      k, lit, segh, sy, ix, iy, tx;
    HGDIOBJ  oldf;
    wchar_t  wt[600];
    int      wn, borrow;
    RECT     tr;
    HBITMAP  bmp;

    /* the focus alone changes nothing (the Gopher list draws no focus box) */
    if (!(d->itemAction & (ODA_DRAWENTIRE | ODA_SELECT))) return;
    FillRect(hdc, &rc, white);
    h = wais_hit(i);
    if (!h) return;

    /* Score: ten segments, always all drawn, black outline */
    lit  = wais_lamps_for(h->Score, g_w_top_score);
    segh = (rc.bottom - rc.top) - 6;
    if (segh < 8) segh = 8;
    sy = rc.top + ((rc.bottom - rc.top) - segh) / 2;
    for (k = 0; k < WAIS_SEGS; k++) {
        HBRUSH b = CreateSolidBrush(k < lit ? WAIS_LAMP_LIT : WAIS_LAMP_UNLIT);
        r.left = rc.left + 8 + k * WAIS_SEG_PITCH; r.right = r.left + WAIS_SEG_W;
        r.top = sy; r.bottom = sy + segh;
        FillRect(hdc, &r, b);
        DeleteObject(b);
        FrameRect(hdc, &r, (HBRUSH)GetStockObject(BLACK_BRUSH));
    }

    /* Title text, measured first for the bar */
    oldf = SelectObject(hdc, g_w_font_list ? g_w_font_list : g_hFontUI);
    wn = MultiByteToWideChar(CP_UTF8, 0, wais_hit_title(h), -1, wt, 600);
    if (wn <= 0) { wcscpy(wt, L"(no title)"); }
    wt[599] = 0;
    ix = rc.left + WAIS_COL_SCORE + (WAIS_COL_TYPE - 16) / 2;
    iy = rc.top + ((rc.bottom - rc.top) - 16) / 2;
    tx = rc.left + WAIS_COL_SCORE + WAIS_COL_TYPE + 4;
    tr.left = tx; tr.top = rc.top; tr.right = rc.right - 6; tr.bottom = rc.bottom;
    borrow = gt_borrows(hdc, wt, (int)wcslen(wt));   /* a title without such letters draws as before */
    if (sel) {
        RECT m = tr;
        if (borrow) m.right = tr.left + gt_text_width(hdc, wt, (int)wcslen(wt));
        else DrawTextW(hdc, wt, -1, &m, DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS | DT_CALCRECT);
        if (m.right > tr.right) m.right = tr.right;
        r.left = ix - 4; r.right = m.right + 4; r.top = rc.top; r.bottom = rc.bottom;
        {
            HBRUSH nb = CreateSolidBrush(WAIS_SEL_BAR);
            FillRect(hdc, &r, nb);
            DeleteObject(nb);
        }
    }
    bmp = w31_icon(wais_icon_for_type(wais_hit_type(h)));
    if (bmp) w31_draw_icon(hdc, bmp, ix, iy);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, sel ? RGB(0xFF, 0xFF, 0xFF) : RGB(0, 0, 0));
    if (borrow) gt_text_ellipsis(hdc, &tr, wt, (int)wcslen(wt));
    else DrawTextW(hdc, wt, -1, &tr, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(hdc, oldf);
}

/* The recessed column headers, over the list's columns (the list's 2 px
 * well puts its client area 2 px in). */
static void wais_paint_headers(HDC hdc, int w)
{
    static const char *names[3] = { "Score", "Type", "Title" };
    int x[4];
    int i;
    HGDIOBJ oldf = SelectObject(hdc, g_w31_font_bold);
    x[0] = 2;
    x[1] = 2 + WAIS_COL_SCORE;
    x[2] = 2 + WAIS_COL_SCORE + WAIS_COL_TYPE;
    x[3] = w - 2;
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(0, 0, 0));
    for (i = 0; i < 3; i++) {
        RECT r, t;
        r.left = x[i]; r.right = x[i + 1] - (i < 2 ? 2 : 0);
        r.top = 0; r.bottom = WAIS_HDR_H - 2;
        if (r.right <= r.left) continue;
        w31_sunken(hdc, &r);
        t = r; t.left += 5;
        DrawTextA(hdc, names[i], -1, &t, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_LEFT);
    }
    SelectObject(hdc, oldf);
}

/* The Retrieve Document box: an etched outline, its title over it. */
static void wais_paint_group(HWND h, HDC hdc, const RECT *rc)
{
    char title[64];
    SIZE sz;
    RECT fr = *rc, tr;
    HGDIOBJ oldf = SelectObject(hdc, g_w31_font_bold);
    GetWindowTextA(h, title, sizeof title);
    GetTextExtentPoint32A(hdc, title, (int)strlen(title), &sz);
    fr.top += sz.cy / 2;
    DrawEdge(hdc, &fr, EDGE_ETCHED, BF_RECT);
    tr.left = 8; tr.right = 8 + sz.cx + 6; tr.top = 0; tr.bottom = sz.cy;
    FillRect(hdc, &tr, g_w31_br_face);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(0, 0, 0));
    tr.left += 3;
    DrawTextA(hdc, title, -1, &tr, DT_SINGLELINE | DT_NOPREFIX | DT_LEFT | DT_TOP);
    SelectObject(hdc, oldf);
}

static void wais_paint_run(const DRAWITEMSTRUCT *d)
{
    w31_button_t b;
    ZeroMemory(&b, sizeof b);
    b.text       = "RUN";
    b.icon       = w31_icon(IDB_W31_WAIS_RUN);
    b.font       = g_w_font_run;
    b.pressed    = (d->itemState & ODS_SELECTED) != 0;
    b.focused    = (d->itemState & ODS_FOCUS) != 0;
    b.disabled   = (d->itemState & ODS_DISABLED) != 0;
    b.is_default = TRUE;          /* Enter in the query box runs it */
    w31_draw_button(d->hDC, &d->rcItem, &b);
}

/* The keyboard's place in each state. Without a connection Connect, which
 * Enter presses: words typed at the gray query field must not land in Server
 * (2026-12-07). */
static void wais_focus_home(void)
{
    if (!g_w_tab_shown) return;
    SetFocus(!g_w_connected ? g_w_connect_btn : g_w_current_view == 2 ? g_w_output
             : g_w_count > 0 ? g_w_list : g_w_search_edit);
}

static LRESULT CALLBACK WaisPanelProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    int kind = (int)GetWindowLongPtrA(h, GWLP_USERDATA);
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(h, &ps);
        RECT r;
        GetClientRect(h, &r);
        FillRect(hdc, &r, g_w31_br_face);
        if (kind == WP_GROUP)   wais_paint_group(h, hdc, &r);
        if (kind == WP_RESULTS) wais_paint_headers(hdc, r.right);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_DRAWITEM: {
        const DRAWITEMSTRUCT *d = (const DRAWITEMSTRUCT *)l;
        if (d && d->CtlType == ODT_BUTTON && d->hwndItem == g_w_search_btn) { wais_paint_run(d); return TRUE; }
        if (d && d->CtlType == ODT_LISTBOX && d->hwndItem == g_w_list)     { wais_paint_row(d); return TRUE; }
        break;
    }
    case WM_MEASUREITEM: {
        MEASUREITEMSTRUCT *mi = (MEASUREITEMSTRUCT *)l;
        if (mi && mi->CtlType == ODT_LISTBOX) { mi->itemHeight = (UINT)g_w_row_h; return TRUE; }
        break;
    }
    case WM_CTLCOLORLISTBOX:
        return (LRESULT)(g_w31_br_window ? g_w31_br_window : GetStockObject(WHITE_BRUSH));
    case WM_WAIS_FOCUS:
        wais_focus_home();
        return 0;
    case WM_COMMAND:
        /* to the content panel, which hands it to wais_module_on_command */
        return SendMessageA(GetParent(h), WM_COMMAND, w, l);
    }
    return DefWindowProcA(h, m, w, l);
}

static HWND wais_panel(HWND content, HINSTANCE hInst, int kind, const char *title)
{
    static int registered;
    HWND p;
    if (!registered) {
        WNDCLASSA wc;
        memset(&wc, 0, sizeof wc);
        wc.lpfnWndProc   = WaisPanelProc;
        wc.hInstance     = hInst;
        wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
        wc.lpszClassName = WAIS_PANEL_CLASS;
        RegisterClassA(&wc);
        registered = 1;
    }
    p = CreateWindowA(WAIS_PANEL_CLASS, title ? title : "",
                      WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN,
                      0, 0, 100, 50, content, NULL, hInst, NULL);
    if (p) SetWindowLongPtrA(p, GWLP_USERDATA, (LONG_PTR)kind);
    return p;
}

/* Up/Down/PgUp/PgDn from a field go to the view on show: the list moves
 * its current line, the document scrolls. */
static void wais_forward_nav_key(WPARAM vk)
{
    if (g_w_list && IsWindowVisible(g_w_list)) {      /* the panel itself is always shown */
        SendMessageA(g_w_list, WM_KEYDOWN, vk, 0);
        return;
    }
    if (!g_w_output) return;
    switch (vk) {
    case VK_UP:    SendMessageA(g_w_output, WM_VSCROLL, SB_LINEUP,   0); break;
    case VK_DOWN:  SendMessageA(g_w_output, WM_VSCROLL, SB_LINEDOWN, 0); break;
    case VK_PRIOR: SendMessageA(g_w_output, WM_VSCROLL, SB_PAGEUP,   0); break;
    case VK_NEXT:  SendMessageA(g_w_output, WM_VSCROLL, SB_PAGEDOWN, 0); break;
    }
}

/* ------------------------------------------------------------------ */
/* Subclass: the query box. Enter runs the query.                      */
/* ------------------------------------------------------------------ */

static LRESULT CALLBACK SearchEditSub(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_GETDLGCODE) {
        MSG *pmsg = (MSG *)l;
        LRESULT base = CallWindowProcA(g_orig_search_proc, h, m, w, l);
        if (pmsg && pmsg->message == WM_KEYDOWN &&
            (pmsg->wParam == VK_RETURN ||
             pmsg->wParam == VK_UP    || pmsg->wParam == VK_DOWN ||
             pmsg->wParam == VK_PRIOR || pmsg->wParam == VK_NEXT ||
             (pmsg->wParam == VK_ESCAPE && wais_job_running())))
            return base | DLGC_WANTMESSAGE;
        return base;
    }
    if (m == WM_KEYDOWN) {
        switch (w) {
        case VK_RETURN: wais_on_search(GetParent(h)); return 0;
        case VK_ESCAPE: if (wais_job_running()) { wais_cancel_job(FALSE); wais_status(GetParent(h), "Cancelling..."); } return 0;
        /* Up/Down/PgUp/PgDn go to the view (the list's current line, or
         * the document's scroll) without leaving the box. Left/Right stay
         * normal so the caret can move within the text. */
        case VK_UP: case VK_DOWN: case VK_PRIOR: case VK_NEXT:
            wais_forward_nav_key(w); return 0;
        }
    }
    if (m == WM_CHAR && w == '\r') return 0;
    return CallWindowProcA(g_orig_search_proc, h, m, w, l);
}

/* ------------------------------------------------------------------ */
/* Subclass: the results list. Enter opens the current line, as a      */
/* Gopher item; Esc cancels a search or a retrieval under way.         */
/* ------------------------------------------------------------------ */

static LRESULT CALLBACK ListSub(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_GETDLGCODE) {
        MSG *pmsg = (MSG *)l;
        LRESULT base = CallWindowProcA(g_orig_list_proc, h, m, w, l);
        if (pmsg && pmsg->message == WM_KEYDOWN &&
            (pmsg->wParam == VK_RETURN ||
             (pmsg->wParam == VK_ESCAPE && wais_job_running())))
            return base | DLGC_WANTMESSAGE;
        return base | DLGC_WANTARROWS;
    }
    if (m == WM_KEYDOWN) {
        if (w == VK_RETURN) { wais_on_view(g_w_content); return 0; }
        if (w == VK_ESCAPE) {
            if (wais_job_running()) { wais_cancel_job(FALSE); wais_status(g_w_content, "Cancelling..."); }
            return 0;
        }
    }
    if (m == WM_CHAR && (w == '\r' || w == 27)) return 0;
    return CallWindowProcA(g_orig_list_proc, h, m, w, l);
}

/* ------------------------------------------------------------------ */
/* Subclass: output edit (the document). Arrow / page / home / end keys */
/* scroll the view instead of moving the caret; caret is hidden on     */
/* focus so the pane reads as a read-only viewer, not an editor.       */
/* ------------------------------------------------------------------ */

static LRESULT CALLBACK OutputSub(HWND h, UINT m, WPARAM w, LPARAM l)
{
    /* R1.2: the empty output while not connected carries the watermark */
    if (m == WM_PAINT && !g_w_connected && GetWindowTextLengthA(h) == 0)
        return w31_paint_with_watermark(h, g_orig_output_proc, w, l);   /* clipped, 2026-11-27 */
    switch (m) {
    case WM_GETDLGCODE: {
        LRESULT base = CallWindowProcA(g_orig_output_proc, h, m, w, l);
        return base | DLGC_WANTARROWS;
    }
    case WM_SETFOCUS: {
        LRESULT r = CallWindowProcA(g_orig_output_proc, h, m, w, l);
        HideCaret(h);
        return r;
    }
    case WM_LBUTTONDOWN: {
        LRESULT r;
        /* 2026-11-24: a click on the empty output while not connected (the
         * power watermark, R1.2) connects, as the other tabs' panes do */
        if (!g_w_connected && GetWindowTextLengthA(h) == 0 &&
            w31_connect_click(g_w_connect_btn))
            return 0;
        r = CallWindowProcA(g_orig_output_proc, h, m, w, l);
        HideCaret(h);
        return r;
    }
    case WM_KEYDOWN:
        switch (w) {
        case VK_UP:    SendMessageA(h, WM_VSCROLL, SB_LINEUP,    0); return 0;
        case VK_DOWN:  SendMessageA(h, WM_VSCROLL, SB_LINEDOWN,  0); return 0;
        case VK_PRIOR: SendMessageA(h, WM_VSCROLL, SB_PAGEUP,    0); return 0;
        case VK_NEXT:  SendMessageA(h, WM_VSCROLL, SB_PAGEDOWN,  0); return 0;
        case VK_HOME:  SendMessageA(h, WM_VSCROLL, SB_TOP,       0); return 0;
        case VK_END:   SendMessageA(h, WM_VSCROLL, SB_BOTTOM,    0); return 0;
        case VK_LEFT:  SendMessageA(h, WM_HSCROLL, SB_LINELEFT,  0); return 0;
        case VK_ESCAPE: if (wais_job_running()) { wais_cancel_job(FALSE); wais_status(GetParent(h), "Cancelling..."); } return 0;
        case VK_RIGHT: SendMessageA(h, WM_HSCROLL, SB_LINERIGHT, 0); return 0;
        }
        break;
    case WM_CONTEXTMENU: {
        /* A clean two-item viewer menu instead of the edit control's own
         * (Paste is never offered, even as a disabled item). */
        HMENU menu = CreatePopupMenu();
        DWORD sel_start = 0, sel_end = 0;
        BOOL has_sel;
        POINT pt;
        int cmd;

        SendMessageA(h, EM_GETSEL, (WPARAM)&sel_start, (LPARAM)&sel_end);
        has_sel = (sel_end > sel_start);

        AppendMenuA(menu, MF_STRING | (has_sel ? 0 : MF_GRAYED), 1, "Copy\tCtrl+C");
        AppendMenuA(menu, MF_SEPARATOR, 0, NULL);
        AppendMenuA(menu, MF_STRING, 2, "Select All\tCtrl+A");

        pt.x = (int)(short)LOWORD(l);
        pt.y = (int)(short)HIWORD(l);
        if (pt.x == -1 && pt.y == -1) {
            RECT rc;
            GetWindowRect(h, &rc);
            pt.x = rc.left + 40;
            pt.y = rc.top + 40;
        }
        /* the Windows 3.1 popup since 2026-11-13 (w31_track_popup, suite_w31.c) */
        cmd = w31_track_popup(menu,
                              TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_TOPALIGN | TPM_LEFTALIGN,
                              pt.x, pt.y, h);
        DestroyMenu(menu);

        if (cmd == 1) SendMessageA(h, WM_COPY, 0, 0);
        else if (cmd == 2) SendMessageA(h, EM_SETSEL, 0, (LPARAM)-1);
        return 0;
    }
    }
    return CallWindowProcA(g_orig_output_proc, h, m, w, l);
}

/* ------------------------------------------------------------------ */
/* Subclass: Server/Port/Database. Up/Down/PgUp/PgDn go to the view.   */
/* ------------------------------------------------------------------ */

static LRESULT CALLBACK FieldScrollSub(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_GETDLGCODE) {
        MSG *pmsg = (MSG *)l;
        LRESULT base = CallWindowProcA((WNDPROC)GetPropA(h, WAIS_FIELD_OLD), h, m, w, l);
        if (pmsg && pmsg->message == WM_KEYDOWN &&
            (pmsg->wParam == VK_UP    || pmsg->wParam == VK_DOWN ||
             pmsg->wParam == VK_PRIOR || pmsg->wParam == VK_NEXT))
            return base | DLGC_WANTMESSAGE;
        return base;
    }
    if (m == WM_KEYDOWN &&
        (w == VK_UP || w == VK_DOWN || w == VK_PRIOR || w == VK_NEXT)) {
        wais_forward_nav_key(w);
        return 0;
    }
    if (m == WM_NCDESTROY) {
        WNDPROC old = (WNDPROC)RemovePropA(h, WAIS_FIELD_OLD);
        return old ? CallWindowProcA(old, h, m, w, l) : DefWindowProcA(h, m, w, l);
    }
    return CallWindowProcA((WNDPROC)GetPropA(h, WAIS_FIELD_OLD), h, m, w, l);
}

/* ------------------------------------------------------------------ */
/* Sources: picking one fills Server, Port and Database (never connects */
/* or searches); typing in a field shows the Source it now names, or   */
/* none, as the other tabs' Site lists do.                             */
/* ------------------------------------------------------------------ */

static int wais_source_of_fields(void)
{
    char host[256], port[16], db[128];
    int n, i;
    const suite_site_t *t = suite_sites_table(SITES_TAB_WAIS, &n);
    suite_site_addr_t a;
    if (!t) return -1;
    GetWindowTextA(g_w_server_edit, host, sizeof host);
    GetWindowTextA(g_w_port_edit,   port, sizeof port);
    GetWindowTextA(g_w_db_edit,     db,   sizeof db);
    for (i = 0; i < n; i++) {
        if (suite_sites_parse(t[i].address, &a) != SITES_OK) continue;
        if (_stricmp(a.host, host) == 0 && a.port == atoi(port)
            && strcmp(a.database, db) == 0)
            return i;
    }
    return -1;
}

static void wais_sources_sync(void)
{
    int sel;
    if (!g_w_sources || g_w_filling) return;
    sel = wais_source_of_fields();
    if ((int)SendMessageA(g_w_sources, CB_GETCURSEL, 0, 0) != sel)
        SendMessageA(g_w_sources, CB_SETCURSEL, (WPARAM)sel, 0);
}

static void wais_pick_source(int idx)
{
    int n;
    const suite_site_t *t = suite_sites_table(SITES_TAB_WAIS, &n);
    suite_site_addr_t a;
    char port[16];
    if (!t || idx < 0 || idx >= n) return;
    if (suite_sites_parse(t[idx].address, &a) != SITES_OK) return;
    _snprintf(port, sizeof port, "%d", a.port);
    port[sizeof port - 1] = '\0';
    g_w_filling = TRUE;
    SetWindowTextA(g_w_server_edit, a.host);
    SetWindowTextA(g_w_port_edit,   port);
    SetWindowTextA(g_w_db_edit,     a.database);
    g_w_filling = FALSE;
    wais_sources_sync();
}

/* ------------------------------------------------------------------ */
/* Free cached state.                                                  */
/* ------------------------------------------------------------------ */

static void wais_clear_results(void)
{
    if (g_w_list) SendMessageA(g_w_list, LB_RESETCONTENT, 0, 0);
    if (g_w_response) {
        freeWAISSearchResponse(g_w_response->DatabaseDiagnosticRecords);
        freeSearchResponseAPDU(g_w_response);
        g_w_response = NULL;
        g_w_info     = NULL;
    }
    g_w_count = 0;
    g_w_top_score = 0;
    wais_order_identity();
    if (g_w_document_text) { free(g_w_document_text); g_w_document_text = NULL; }
    g_w_doc_index = -1;
    g_w_current_view = 0;
    if (g_w_output) SetWindowTextA(g_w_output, "");
}

/* ------------------------------------------------------------------ */
/* The document pane: UTF-8 to wide, one blank line of air on top.     */
/* ------------------------------------------------------------------ */

static void wais_set_output_text(const char *utf8)
{
    int      src_len, wide_len;
    wchar_t *wide;

    if (!utf8 || !*utf8) { SetWindowTextW(g_w_output, L""); return; }

    src_len = (int)strlen(utf8);
    wide_len = MultiByteToWideChar(CP_UTF8, 0, utf8, src_len, NULL, 0);
    if (wide_len <= 0) { SetWindowTextA(g_w_output, utf8); return; }

    /* Reserve 2 extra wchars for the leading blank line ("\r\n") that
     * gives the body one full line of breathing room from the top edge
     * of the output pane, plus 1 for the NUL terminator. */
    wide = (wchar_t *)malloc((size_t)(wide_len + 3) * sizeof(wchar_t));
    if (!wide) { SetWindowTextA(g_w_output, utf8); return; }

    wide[0] = L'\r';
    wide[1] = L'\n';
    MultiByteToWideChar(CP_UTF8, 0, utf8, src_len, wide + 2, wide_len);
    wide[wide_len + 2] = L'\0';

    SetWindowTextW(g_w_output, wide);
    free(wide);

    /* Scroll the view to the top so the first line is visible after a
     * fresh text load. */
    SendMessageA(g_w_output, EM_SETSEL, 0, 0);
    SendMessageA(g_w_output, EM_SCROLLCARET, 0, 0);
}

/* ------------------------------------------------------------------ */
/* Which view is on show, and what can be pressed.                     */
/* ------------------------------------------------------------------ */

/* The results area (set by wais_module_resize): the Score / Type / Title
 * header bar is ALWAYS on show at its top, in every state (operator,
 * 2026-11-30); only what is under it changes. With the list on show the
 * results panel is the whole area (headers over the rows); otherwise the
 * panel is just the header bar and the text pane fills the rest. */
static RECT g_w_area;

static BOOL wais_list_on_show(void)
{
    return g_w_connected && g_w_current_view != 2;
}

static void wais_place_views(void)
{
    int  x = g_w_area.left, y = g_w_area.top;
    int  pw = g_w_area.right - g_w_area.left, ph = g_w_area.bottom - g_w_area.top;
    BOOL list = wais_list_on_show();
    if (!g_w_controls_created || pw <= 0 || ph <= WAIS_HDR_H) return;
    MoveWindow(g_w_results_panel, x, y, pw, list ? ph : WAIS_HDR_H, TRUE);
    MoveWindow(g_w_list, 0, WAIS_HDR_H, pw, ph - WAIS_HDR_H, TRUE);
    MoveWindow(g_w_output, x, y + WAIS_HDR_H, pw, ph - WAIS_HDR_H, TRUE);
    /* A small internal padding so the first line isn't clipped by the
     * EDIT control's edge, and text doesn't hug the sides. Set after
     * every move because the formatting rect resets when it moves. */
    {
        RECT fmt;
        GetClientRect(g_w_output, &fmt);
        fmt.top    += 8;
        fmt.left   += 6;
        fmt.right  -= 6;
        SendMessageA(g_w_output, EM_SETRECTNP, 0, (LPARAM)&fmt);
    }
}

/* Connected and not reading a document: the results (an empty list under
 * the headers before the first query). Otherwise the text pane under the
 * headers: the document, or, not connected, the empty pane with the power
 * watermark. */
static void wais_apply_view(void)
{
    BOOL list;
    if (!g_w_controls_created) return;
    list = wais_list_on_show();
    wais_place_views();
    if (g_w_tab_shown) {
        ShowWindow(g_w_results_panel, SW_SHOW);           /* the header bar, always */
        ShowWindow(g_w_list,          list ? SW_SHOW : SW_HIDE);
        ShowWindow(g_w_output,        list ? SW_HIDE : SW_SHOW);
    }
    wais_update_buttons();
}

static void wais_update_buttons(void)
{
    BOOL busy = wais_job_running();
    BOOL have_sel = wais_selected() >= 0;
    if (!g_w_controls_created) return;
    EnableWindow(g_w_search_btn, g_w_connected && !busy);
    EnableWindow(g_w_back_btn,   g_w_connected && g_w_current_view == 2);
    EnableWindow(g_w_fwd_btn,    g_w_connected && g_w_current_view != 2 && g_w_document_text != NULL);
    /* View is grayed while the selected document is the one on show
     * (operator, 2026-11-30): with the document view up, the list is
     * hidden and its selection IS that document, so there is nothing to
     * open. Back brings the list and View back. Save stays available. */
    EnableWindow(g_w_view_btn,   g_w_connected && !busy && have_sel && g_w_current_view != 2);
    EnableWindow(g_w_save_btn,   g_w_connected && !busy && have_sel);
}

static void wais_show_view(int which)
{
    if (which == 1) {
        g_w_current_view = 1;
        wais_apply_view();
        if (g_w_tab_shown && g_w_list) SetFocus(g_w_list);
    } else if (which == 2 && g_w_document_text) {
        wais_set_output_text(g_w_document_text);
        g_w_current_view = 2;
        wais_apply_view();
        if (g_w_tab_shown) SetFocus(g_w_output);
    }
}

/* The status line for the current line, as the Gopher tab's. */
static void wais_status_selected(void)
{
    int  row = wais_selected();
    WAISDocumentHeader *h = wais_hit(row);
    char title[256], s[400];
    /* a line listed first for its title says so (2026-12-01) */
    const char *mark = (row >= 0 && row < g_w_promoted) ? ", title matches" : "";
    if (!h || !g_w_tab_shown) return;
    wais_utf8_to_ansi(wais_hit_title(h), title, sizeof title);
    if (h->DocumentLength > 0)
        _snprintf(s, sizeof s, "%s: %s (%ld bytes)%s", wais_type_name(wais_hit_type(h)), title,
                  h->DocumentLength, mark);
    else
        _snprintf(s, sizeof s, "%s: %s%s", wais_type_name(wais_hit_type(h)), title, mark);
    s[sizeof s - 1] = '\0';
    wais_status(g_w_content, s);
}

/* ------------------------------------------------------------------ */
/* Toggle the UI between pre-connect and connected states. Mirrors    */
/* the ARPANET FTP-Mail session gate.                                  */
/* ------------------------------------------------------------------ */

static void wais_set_connected_state(BOOL connected)
{
    g_w_connected = connected;

    EnableWindow(g_w_sources,     !connected);
    EnableWindow(g_w_server_edit, !connected);
    EnableWindow(g_w_port_edit,   !connected);
    EnableWindow(g_w_db_edit,     !connected);
    /* 2026-11-11: one Connect/Disconnect toggle (docs/2026-11-11_W31_BUTTONS.md). */
    w31_toggle_set(g_w_connect_btn, connected);
    EnableWindow(g_w_search_edit, connected);
    wais_apply_view();
}

/* ------------------------------------------------------------------ */
/* Backgrounded Connect probe - implementation infrastructure.        */
/*                                                                     */
/* The freeWAIS-sf 2.2.x recv path is blocking with no timeouts. If a */
/* non-WAIS service (e.g. Google's HTTP front end on port 80) accepts */
/* the TCP connection but never speaks Z39.50-1988, the UI thread     */
/* would hang for minutes on the Init recv. The fix is twofold:        */
/*  (1) all probe network I/O runs on a worker thread, never the UI   */
/*      thread; the UI stays responsive throughout.                    */
/*  (2) every socket operation has a bounded timeout:                  */
/*      - TCP connect: WAIS_TIMEOUT_SECONDS (non-blocking + select).  */
/*      - Init recv:   WAIS_TIMEOUT_SECONDS (via SO_RCVTIMEO).         */
/*      - Search recv: WAIS_TIMEOUT_SECONDS (via SO_RCVTIMEO).         */
/* Cumulative max ~9s, well under the "about 8 seconds" backstop.     */
/*                                                                     */
/* Communication: worker writes outcome + status_msg into a heap-     */
/* allocated WAISProbeCtx, then InterlockedExchange's the `done` flag */
/* to 1. The UI thread polls via a SetTimer callback at 100ms and     */
/* processes the result when done == 1, then frees the ctx.            */
/* ------------------------------------------------------------------ */

#define WAIS_TIMEOUT_SECONDS  3
#define WAIS_PROBE_TIMER_ID   0xA001

typedef struct WAISProbeCtx {
    HWND          content;
    char          host[256];
    int           port;
    char          db[128];

    /* Worker writes these, then InterlockedExchange's `done` to 1.   */
    volatile LONG done;
    int           outcome;        /* 0 = connected; nonzero = failure */
    char          status_msg[400];
} WAISProbeCtx;

static WAISProbeCtx *g_w_probe          = NULL;
static UINT_PTR      g_w_probe_timer_id = 0;

/* TCP connect with bounded timeout. Returns INVALID_SOCKET on any
 * failure (refused, timed out, DNS). Same shape as arpa_connect_timeout
 * in the ARPANET module. */
static SOCKET wais_connect_timeout(const char *host, int port, int seconds)
{
    SOCKET             s;
    struct sockaddr_in addr;
    struct hostent    *he;
    unsigned long      a;
    u_long             mode;
    int                rc;
    fd_set             wfds, efds;
    struct timeval     tv;
    int                err = 0, errlen = sizeof(err), sel;

    memset(&addr, 0, sizeof(addr));
    a = inet_addr(host);
    if (a != INADDR_NONE) {
        addr.sin_addr.s_addr = a;
        addr.sin_family      = AF_INET;
    } else {
        he = gethostbyname(host);
        if (!he) return INVALID_SOCKET;
        addr.sin_family = he->h_addrtype;
        memcpy(&addr.sin_addr, he->h_addr_list[0], he->h_length);
    }
    addr.sin_port = htons((unsigned short)port);

    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == INVALID_SOCKET) return INVALID_SOCKET;

    mode = 1;
    if (ioctlsocket(s, FIONBIO, &mode) != 0) {
        closesocket(s);
        return INVALID_SOCKET;
    }

    rc = connect(s, (struct sockaddr *)&addr, sizeof(addr));
    if (rc != 0 && WSAGetLastError() != WSAEWOULDBLOCK) {
        closesocket(s);
        return INVALID_SOCKET;
    }
    if (rc != 0) {
        FD_ZERO(&wfds); FD_SET(s, &wfds);
        FD_ZERO(&efds); FD_SET(s, &efds);
        tv.tv_sec  = seconds;
        tv.tv_usec = 0;
        sel = select(0, NULL, &wfds, &efds, &tv);
        if (sel <= 0 || FD_ISSET(s, &efds)) {
            closesocket(s);
            return INVALID_SOCKET;
        }
        if (getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&err, &errlen) != 0 || err != 0) {
            closesocket(s);
            return INVALID_SOCKET;
        }
    }

    mode = 0;
    ioctlsocket(s, FIONBIO, &mode);
    return s;
}

/* Worker thread: runs the three-stage probe. ZERO UI access from here;
 * results go through ctx, polled by the UI thread. */
static DWORD WINAPI wais_probe_worker(LPVOID arg)
{
    WAISProbeCtx       *ctx        = (WAISProbeCtx *)arg;
    SOCKET              s          = INVALID_SOCKET;
    char               *req        = NULL, *resp = NULL;
    long                msglen     = BUFSZ, reqlen;
    long                init_result;
    char                userInfo[500], hostname[80];
    DWORD               tmo_ms     = WAIS_TIMEOUT_SECONDS * 1000;
    SearchResponseAPDU *response   = NULL;

    /* Stage (a): TCP connect with bounded timeout. */
    s = wais_connect_timeout(ctx->host, ctx->port, WAIS_TIMEOUT_SECONDS);
    if (s == INVALID_SOCKET) {
        ctx->outcome = 1;
        _snprintf(ctx->status_msg, sizeof(ctx->status_msg),
                  "Cannot connect to %s:%d.", ctx->host, ctx->port);
        goto done;
    }

    /* All recvs from here on are bounded by SO_RCVTIMEO. */
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&tmo_ms, sizeof(tmo_ms));

    /* Wire into freeWAIS-sf: init_connection and interpret_message read
     * g_wais_socket internally. The FILE* arg is ignored by the Win
     * port (see sockets_win.c). */
    g_wais_socket = s;

    req  = (char *)s_malloc((size_t)msglen);
    resp = (char *)s_malloc((size_t)msglen);
    if (!req || !resp) {
        ctx->outcome = 4;
        _snprintf(ctx->status_msg, sizeof(ctx->status_msg), "Out of memory.");
        goto cleanup;
    }

    mygethostname(hostname, 80);
    _snprintf(userInfo, sizeof(userInfo),
              SUITE_UA_PRODUCT "/" SUITE_VERSION_STR " %s", hostname);

    /* Stage (b): Init exchange. recv is bounded by SO_RCVTIMEO; if the
     * peer never speaks (HTTP front end, etc.), init_connection returns
     * a non-positive result after ~WAIS_TIMEOUT_SECONDS. */
    init_result = init_connection(req, resp, msglen, stderr, userInfo);
    if (init_result <= 0) {
        ctx->outcome = 2;
        _snprintf(ctx->status_msg, sizeof(ctx->status_msg),
                  "%s:%d does not speak WAIS Z39.50-1988.",
                  ctx->host, ctx->port);
        goto cleanup;
    }

    /* Stage (c): probe Search against the typed database. Single-letter
     * benign query, 1-record limit. Branch on SearchResponseAPDU
     * .SearchStatus per zprot.h: TRUE = db accepted (regardless of hit
     * count); FALSE / no-response / parse-fail = db invalid. */
    reqlen = msglen;
    if (!generate_search_apdu(req + HEADER_LENGTH, &reqlen,
                              "x", ctx->db, NULL, (long)1)) {
        ctx->outcome = 4;
        _snprintf(ctx->status_msg, sizeof(ctx->status_msg),
                  "Failed to build probe Search Request.");
        goto cleanup;
    }
    if (interpret_message(req, msglen - reqlen, resp, msglen,
                          stderr, (boolean)false) == 0) {
        ctx->outcome = 3;
        _snprintf(ctx->status_msg, sizeof(ctx->status_msg),
                  "Database \"%s\" not found on %s:%d.",
                  ctx->db, ctx->host, ctx->port);
        goto cleanup;
    }

    readSearchResponseAPDU(&response, resp + HEADER_LENGTH);
    if (response && response->SearchStatus) {
        ctx->outcome = 0;
        _snprintf(ctx->status_msg, sizeof(ctx->status_msg),
                  "Connected to %s:%d, database \"%s\".",
                  ctx->host, ctx->port, ctx->db);
    } else {
        ctx->outcome = 3;
        _snprintf(ctx->status_msg, sizeof(ctx->status_msg),
                  "Database \"%s\" not found on %s:%d.",
                  ctx->db, ctx->host, ctx->port);
    }
    if (response) freeSearchResponseAPDU(response);

cleanup:
    if (req)  s_free(req);
    if (resp) s_free(resp);
    if (s != INVALID_SOCKET) closesocket(s);
    g_wais_socket = INVALID_SOCKET;

done:
    InterlockedExchange(&ctx->done, 1);
    return 0;
}

/* UI-thread polling timer: triggers on a 100ms cadence while a probe
 * is in flight. When the worker has set done = 1, this fires the UI
 * transition exactly once and frees the ctx. */
static void CALLBACK wais_probe_timer_proc(HWND hwnd, UINT msg,
                                           UINT_PTR id, DWORD time)
{
    WAISProbeCtx *ctx;
    (void)msg; (void)time;

    if (!g_w_probe || !g_w_probe->done) return;

    KillTimer(hwnd, id);
    g_w_probe_timer_id = 0;

    ctx = g_w_probe;
    g_w_probe = NULL;

    wais_status(ctx->content, ctx->status_msg);

    if (ctx->outcome == 0) {
        wais_set_connected_state(TRUE);
        if (g_w_tab_shown) {                  /* a query kept from before: Enter runs it, typing replaces it */
            SetFocus(g_w_search_edit);
            SendMessageA(g_w_search_edit, EM_SETSEL, 0, -1);
        }
    } else {
        /* Failure path: stay pre-connect, the toggle back to Connect. */
        w31_toggle_set(g_w_connect_btn, FALSE);
        /* grayed during the probe, the toggle had lost the keyboard */
        if (g_w_tab_shown && !GetFocus() && GetForegroundWindow() == GetAncestor(g_w_connect_btn, GA_ROOT))
            SetFocus(g_w_connect_btn);
    }

    free(ctx);
}

/* ------------------------------------------------------------------ */
/* Connect: three-stage reachability + validity probe.                */
/*                                                                     */
/*  (a) TCP connect to server:port. On failure: stay pre-connect,     */
/*      local message "Cannot connect to <server>:<port>."             */
/*  (b) Z39.50-1988 Init exchange. On failure: stay pre-connect,      */
/*      local message "<server>:<port> does not speak WAIS            */
/*      Z39.50-1988."                                                  */
/*  (c) Probe Search Request against the typed database with a benign */
/*      single-letter query and a 1-record limit. If the server       */
/*      returns no response, returns SearchStatus = FALSE, or fails    */
/*      to parse, the database is invalid: stay pre-connect, local    */
/*      message "Database \"<db>\" not found on <server>:<port>."     */
/*      Z39.50-1988 carries no database name in Init, so a real        */
/*      Search exchange is the only honest way to validate the db.    */
/*      A valid database with zero hits still reads as connected      */
/*      because the server returns a well-formed SearchResponse with  */
/*      SearchStatus = TRUE and ResultCount = 0.                       */
/*                                                                     */
/* Only after all three stages pass does the UI flip to connected.    */
/* The probe socket closes immediately; Search and View still open    */
/* their own per-operation sockets, same stateless pattern as the     */
/* ARPANET FTP-Mail module.                                            */
/* ------------------------------------------------------------------ */

static void wais_on_connect(HWND content)
{
    char          host[256], port[16], db[128];
    int           port_int;
    HANDLE        thr;
    WAISProbeCtx *ctx;

    /* Single probe in flight at a time. The Connect button is also */
    /* disabled below; this is the belt to that suspenders.          */
    if (g_w_probe) return;
    if (wais_job_running()) {
        wais_status(content, "WAIS is busy: press Esc to cancel.");
        return;
    }

    GetWindowTextA(g_w_server_edit, host, sizeof(host));
    GetWindowTextA(g_w_port_edit,   port, sizeof(port));
    GetWindowTextA(g_w_db_edit,     db,   sizeof(db));

    if (!host[0] || !port[0] || !db[0]) {
        wais_status(content, "Server, port, and database are required.");
        return;
    }
    port_int = atoi(port);
    if (port_int <= 0 || port_int > 65535) {
        wais_status(content, "Port must be 1-65535.");
        return;
    }

    strncpy(g_w_active_host, host, sizeof(g_w_active_host) - 1);
    strncpy(g_w_active_port, port, sizeof(g_w_active_port) - 1);
    strncpy(g_w_active_db,   db,   sizeof(g_w_active_db)   - 1);
    g_w_active_host[sizeof(g_w_active_host)-1] = '\0';
    g_w_active_port[sizeof(g_w_active_port)-1] = '\0';
    g_w_active_db[sizeof(g_w_active_db)-1]     = '\0';

    ctx = (WAISProbeCtx *)calloc(1, sizeof(*ctx));
    if (!ctx) {
        wais_status(content, "Out of memory.");
        return;
    }
    ctx->content = content;
    ctx->port    = port_int;
    strncpy(ctx->host, g_w_active_host, sizeof(ctx->host) - 1);
    strncpy(ctx->db,   g_w_active_db,   sizeof(ctx->db)   - 1);

    g_w_probe = ctx;

    /* The toggle reads Disconnect but stays grayed while the probe runs:
     * the EXCEPTION to cancel-while-connecting (2026-11-11). The probe is
     * bounded (about 9 s) but runs freeWAIS on the process-global
     * g_wais_socket, so abandoning it would let a second probe race the
     * first on that socket. The UI stays responsive (worker thread). */
    w31_toggle_busy(g_w_connect_btn);
    wais_status(content, "Connecting...");

    thr = CreateThread(NULL, 0, wais_probe_worker, ctx, 0, NULL);
    if (!thr) {
        wais_status(content, "Cannot start probe thread.");
        w31_toggle_set(g_w_connect_btn, FALSE);
        free(ctx);
        g_w_probe = NULL;
        return;
    }
    CloseHandle(thr);   /* detach; worker runs to completion on its own */

    /* Poll the worker's done flag at 100ms; the timer proc handles UI
     * transition exactly once when the worker finishes. */
    g_w_probe_timer_id = SetTimer(content, WAIS_PROBE_TIMER_ID,
                                  100, wais_probe_timer_proc);
}

/* ------------------------------------------------------------------ */
/* Disconnect: stateless wire (nothing to QUIT in Z39.50-1988), so    */
/* this is purely a UI reset. Clears the results and document, the    */
/* cached search/document state. Returns the UI to pre-connect with   */
/* Server/Port/Database editable again. The query stays in its field, */
/* gray and locked, for the next connection (operator, 2026-12-07,    */
/* docs/2026-12-07_Navigator_Dictionary_WAIS_DisabledField.md).       */
/* ------------------------------------------------------------------ */

static void wais_on_disconnect(HWND content)
{
    /* a search or view in flight: cancel it and drop its result */
    wais_cancel_job(TRUE);
    SetWindowTextA(g_w_output, "");

    wais_clear_results();
    g_w_current_view = 0;

    wais_status(content, "Disconnected.");
    wais_set_connected_state(FALSE);
    wais_focus_home();
}

/* ------------------------------------------------------------------ */
/* Search: open Z39.50-1988, send Search APDU, parse, render results. */
/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/* Search and document view on a worker thread (2026-11-11,           */
/* docs/2026-11-11_STATUS_PROGRESS.md). They used to run on the UI    */
/* thread, freezing the window for the whole exchange. Now one WAIS   */
/* job at a time (search OR view; never while the Connect probe runs: */
/* all three use freeWAIS's single g_wais_socket) runs on a worker;   */
/* a 100 ms timer on the UI thread shows its stage and, for a view,   */
/* a true percentage against the document's DocumentLength, and       */
/* applies the result exactly once when it is done.                   */
/*   Cancel: Esc (the query box, the results list, the document), and */
/*   Disconnect. The UI thread never closes the socket (the worker    */
/*   owns it): it sets the job's cancel flag and shutdown()s the      */
/*   socket, which makes the worker's blocked recv return; the worker */
/*   then closes it itself through close_connection as always.        */
/*   A view job works on its own copy of the document id, so a        */
/*   Disconnect that clears the results cannot free it under it.      */
/* ------------------------------------------------------------------ */

#define WAIS_JOB_TIMER_ID  0xA002
#define WAIS_JOB_SEARCH    1
#define WAIS_JOB_VIEW      2
#define WAIS_JOB_SAVE      3                /* a retrieval written to a file (2.1) */

typedef struct WAISJob {
    int           kind;
    HWND          content;
    char          host[256];
    int           port;
    char          db[128];
    char          query[1024];            /* search */
    int           title_first;            /* search: Settings > WAIS..., read at RUN */
    any          *docID;                  /* view: the job's own copy */
    long          doc_size;               /* view: DocumentLength, 0 unknown */
    char          type[64];               /* view */
    int           doc_index;              /* view, save: the row in the results */
    wchar_t       save_path[MAX_PATH];    /* save: where to write it */

    volatile LONG done;
    volatile LONG cancel;
    volatile LONG stage;                  /* 1 connecting, 2 init, 3 searching / loading */
    volatile LONG got;                    /* view: bytes received so far */

    int           outcome;                /* 0 ok, 1 failed, 2 cancelled */
    char          status_msg[200];
    SearchResponseAPDU *response;         /* search result, for the UI */
    char         *body;                   /* view result, raw */
    size_t        body_len;

    BOOL          discard;                /* UI only: Disconnect came; drop the result */
    LONG          shown_stage, shown_got; /* UI only */
} WAISJob;

static WAISJob  *g_w_job          = NULL;
static UINT_PTR  g_w_job_timer_id = 0;

static int wais_job_running(void) { return g_w_job != NULL; }

/* 2.1: the document pane is hidden while the list shows, so the tab's own
 * shown flag says it, not the pane's visibility. */
static BOOL wais_tab_active(void) { return g_w_tab_shown; }

/* Status text only while the WAIS tab is the one showing. */
static void wais_status_if_active(HWND content, const char *text)
{
    if (wais_tab_active()) wais_status(content, text);
}

static void wais_job_failed(WAISJob *j, const char *msg)
{
    j->outcome = InterlockedCompareExchange(&j->cancel, 0, 0) ? 2 : 1;
    strncpy(j->status_msg, msg, sizeof j->status_msg - 1);
    j->status_msg[sizeof j->status_msg - 1] = '\0';
}

/* Connect and Z39.50-1988 Init; NULL (and the job marked failed) on error. */
static FILE *wais_job_open(WAISJob *j, char *req, char *resp, long msglen)
{
    FILE *conn;
    char  userInfo[500], hostname[80], m[200];
    InterlockedExchange(&j->stage, 1);
    conn = connect_to_server(j->host, (long)j->port);
    if (!conn) {
        _snprintf(m, sizeof m, "Cannot connect to %s:%d.", j->host, j->port);
        m[sizeof m - 1] = '\0';
        wais_job_failed(j, m);
        return NULL;
    }
    if (InterlockedCompareExchange(&j->cancel, 0, 0)) {
        close_connection(conn);
        wais_job_failed(j, "Cancelled.");
        return NULL;
    }
    mygethostname(hostname, 80);
    _snprintf(userInfo, sizeof(userInfo),
              SUITE_UA_PRODUCT "/" SUITE_VERSION_STR " %s", hostname);
    InterlockedExchange(&j->stage, 2);
    if (init_connection(req, resp, msglen, conn, userInfo) <= 0) {
        close_connection(conn);
        wais_job_failed(j, "Z39.50-1988 Init failed.");
        return NULL;
    }
    return conn;
}

static void wais_job_search(WAISJob *j)
{
    long  msglen = BUFSZ, reqlen;
    char *req  = (char *)s_malloc((size_t)msglen);
    char *resp = (char *)s_malloc((size_t)msglen);
    FILE *conn;
    SearchResponseAPDU *response = NULL;
    if (!req || !resp) { wais_job_failed(j, "Out of memory."); goto out; }
    conn = wais_job_open(j, req, resp, msglen);
    if (!conn) goto out;
    InterlockedExchange(&j->stage, 3);
    reqlen = msglen;
    if (!generate_search_apdu(req + HEADER_LENGTH, &reqlen,
                              j->query, j->db, NULL, (long)WAIS_MAX_DOCS)) {
        wais_job_failed(j, "Failed to generate Search APDU.");
        close_connection(conn);
        goto out;
    }
    if (interpret_message(req, msglen - reqlen, resp, msglen,
                          conn, (boolean)false) == 0) {
        wais_job_failed(j, "No response from server.");
        close_connection(conn);
        goto out;
    }
    readSearchResponseAPDU(&response, resp + HEADER_LENGTH);
    close_connection(conn);
    j->response = response;
    j->outcome = InterlockedCompareExchange(&j->cancel, 0, 0) ? 2 : 0;
out:
    if (req)  s_free(req);
    if (resp) s_free(resp);
}

static void wais_job_view(WAISJob *j)
{
    long     msglen = BUFSZ, reqlen, count;
    char    *req  = (char *)s_malloc((size_t)msglen);
    char    *resp = (char *)s_malloc((size_t)msglen);
    FILE    *conn = NULL;
    char    *body = NULL;
    size_t   body_len = 0, body_cap;
    boolean  skipped_separator = (boolean)false;
    SearchResponseAPDU *rr = NULL;
    WAISSearchResponse *ri;
    long     doc_size = j->doc_size;

    if (!req || !resp) { wais_job_failed(j, "Out of memory."); goto out; }
    conn = wais_job_open(j, req, resp, msglen);
    if (!conn) goto out;
    InterlockedExchange(&j->stage, 3);

    body_cap = (doc_size > 0 && doc_size < WAIS_DOC_MAX_BYTES)
               ? (size_t)doc_size + 1024 : 16384;
    body = (char *)malloc(body_cap);
    if (!body) { wais_job_failed(j, "Out of memory."); close_connection(conn); goto out; }

    for (count = 0;
         (doc_size == 0) || (count * WAIS_CHARS_PER_PAGE < doc_size);
         count++)
    {
        long end_byte = (doc_size > 0)
                        ? MINIMUM((count + 1) * WAIS_CHARS_PER_PAGE, doc_size)
                        : (count + 1) * WAIS_CHARS_PER_PAGE;

        if (InterlockedCompareExchange(&j->cancel, 0, 0)) break;
        reqlen = msglen;
        if (!generate_retrieval_apdu(req + HEADER_LENGTH, &reqlen,
                                     j->docID, CT_byte,
                                     count * WAIS_CHARS_PER_PAGE, end_byte,
                                     j->type, j->db))
            break;

        if (interpret_message(req, msglen - reqlen, resp, msglen,
                              conn, (boolean)false) == 0)
            break;

        readSearchResponseAPDU(&rr, resp + HEADER_LENGTH);
        ri = rr ? (WAISSearchResponse *)rr->DatabaseDiagnosticRecords : NULL;

        if (ri && ri->Text) {
            WAISDocumentText *text = ri->Text[0];
            if (text && text->DocumentText) {
                char *bytes = text->DocumentText->bytes;
                long  size  = text->DocumentText->size;
                long  start = 0, k;

                if (count == 0 && !skipped_separator) {
                    /* Keep from the first "----" record-separator line, so
                     * the document's own header box renders as a frame
                     * (the standalone cli_engine pattern). */
                    for (k = 0; k < size - 4; k++) {
                        if (bytes[k]=='-' && bytes[k+1]=='-' &&
                            bytes[k+2]=='-' && bytes[k+3]=='-') {
                            start = k;
                            break;
                        }
                    }
                    skipped_separator = (boolean)true;
                }

                if (size > start) {
                    size_t add = (size_t)(size - start);
                    if (body_len + add + 1 > body_cap) {
                        size_t new_cap = body_cap * 2;
                        char *nb;
                        while (new_cap < body_len + add + 1) new_cap *= 2;
                        if (new_cap > WAIS_DOC_MAX_BYTES) new_cap = WAIS_DOC_MAX_BYTES;
                        if (body_len + add + 1 > new_cap) add = new_cap - body_len - 1;
                        nb = (char *)realloc(body, new_cap);
                        if (nb) { body = nb; body_cap = new_cap; } else break;
                    }
                    memcpy(body + body_len, bytes + start, add);
                    body_len += add;
                }
            }
        }

        if (rr) {
            freeWAISSearchResponse(rr->DatabaseDiagnosticRecords);
            freeSearchResponseAPDU(rr);
            rr = NULL;
        }

        /* progress: the document's bytes requested so far, against its
         * DocumentLength (a true total) */
        InterlockedExchange(&j->got, (LONG)end_byte);

        if (doc_size == 0) break;
        if (body_len >= WAIS_DOC_MAX_BYTES) break;
    }

    if (rr) {
        freeWAISSearchResponse(rr->DatabaseDiagnosticRecords);
        freeSearchResponseAPDU(rr);
    }
    close_connection(conn);
    if (InterlockedCompareExchange(&j->cancel, 0, 0)) {
        free(body);
        wais_job_failed(j, "Cancelled.");
        goto out;
    }
    j->body = body;
    j->body_len = body_len;
    j->outcome = 0;
out:
    if (req)  s_free(req);
    if (resp) s_free(resp);
}

static DWORD WINAPI wais_job_worker(LPVOID arg)
{
    WAISJob *j = (WAISJob *)arg;
    if (j->kind == WAIS_JOB_SEARCH) wais_job_search(j);
    else                            wais_job_view(j);
    InterlockedExchange(&j->done, 1);
    return 0;
}

/* Cancel the running job, if any: flag it and unblock its recv. */
static void wais_cancel_job(BOOL discard)
{
    if (!g_w_job) return;
    InterlockedExchange(&g_w_job->cancel, 1);
    if (discard) g_w_job->discard = TRUE;
    if (g_wais_socket != INVALID_SOCKET) shutdown(g_wais_socket, SD_BOTH);
}

static void wais_job_buttons(BOOL busy)
{
    (void)busy;                     /* wais_update_buttons reads g_w_job */
    wais_update_buttons();
}

static void wais_job_free(WAISJob *j)
{
    if (!j) return;
    if (j->response) {
        if (j->response->DatabaseDiagnosticRecords)
            freeWAISSearchResponse(j->response->DatabaseDiagnosticRecords);
        freeSearchResponseAPDU(j->response);
    }
    if (j->docID) freeAny(j->docID);
    free(j->body);
    free(j);
}

/* A retrieved body as the pane shows it and Save writes it: line ends
 * made CR LF, ESC bytes dropped. NULL on no memory. */
static char *wais_clean_body(const char *body, size_t n, size_t *out_n)
{
    char  *clean = (char *)malloc(n * 2 + 1);
    size_t ci = 0, k;
    if (!clean) return NULL;
    for (k = 0; k < n; k++) {
        unsigned char c = (unsigned char)body[k];
        if (c == 27) continue;
        if (c == '\n' && (k == 0 || body[k - 1] != '\r')) {
            clean[ci++] = '\r';
            clean[ci++] = '\n';
        } else {
            clean[ci++] = (char)c;
        }
    }
    clean[ci] = '\0';
    if (out_n) *out_n = ci;
    return clean;
}

/* Write a file whole, or leave none behind. */
static BOOL wais_write_file(const wchar_t *path, const char *bytes, size_t n)
{
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD  written = 0;
    BOOL   ok;
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    ok = WriteFile(h, bytes, (DWORD)n, &written, NULL) && written == (DWORD)n;
    CloseHandle(h);
    if (!ok) DeleteFileW(path);
    return ok;
}

static void wais_saved_status(const wchar_t *path, size_t n, BOOL ok)
{
    const wchar_t *name = wcsrchr(path, L'\\');
    char  a[MAX_PATH], s[MAX_PATH + 64];
    name = name ? name + 1 : path;
    if (!WideCharToMultiByte(CP_ACP, 0, name, -1, a, sizeof a, "?", NULL)) a[0] = '\0';
    a[sizeof a - 1] = '\0';
    if (ok) _snprintf(s, sizeof s, "Saved %s (%lu bytes).", a, (unsigned long)n);
    else    _snprintf(s, sizeof s, "Could not save %s.", a);
    s[sizeof s - 1] = '\0';
    wais_status(g_w_content, s);
}

static void CALLBACK wais_job_timer_proc(HWND hwnd, UINT msg, UINT_PTR id, DWORD t)
{
    WAISJob *j = g_w_job;
    char     status[200];
    (void)msg; (void)t;
    if (!j) { KillTimer(hwnd, id); g_w_job_timer_id = 0; return; }

    if (!InterlockedCompareExchange(&j->done, 0, 0)) {
        LONG st  = InterlockedCompareExchange(&j->stage, 0, 0);
        LONG got = InterlockedCompareExchange(&j->got, 0, 0);
        if (InterlockedCompareExchange(&j->cancel, 0, 0)) return;
        if (st != j->shown_stage || got != j->shown_got) {
            j->shown_stage = st; j->shown_got = got;
            if (st == 1)      wais_status_if_active(j->content, "Connecting...");
            else if (st == 2) wais_status_if_active(j->content, "Initializing Z39.50-1988...");
            else if (st == 3 && j->kind == WAIS_JOB_SEARCH)
                wais_status_if_active(j->content, "Searching...");
            else if (st == 3) {
                if (j->doc_size > 0) {
                    int pct = (int)((long long)got * 100 / j->doc_size);
                    _snprintf(status, sizeof status, "Loading document: %ld of %ld bytes",
                              (long)got, (long)j->doc_size);
                    suite_set_progress(SUITE_ID_BTN_WAIS, pct);
                } else {
                    _snprintf(status, sizeof status, "Loading document: %ld bytes", (long)got);
                }
                status[sizeof status - 1] = '\0';
                wais_status_if_active(j->content, status);
            }
        }
        return;
    }

    /* done: apply exactly once */
    KillTimer(hwnd, id);
    g_w_job_timer_id = 0;
    g_w_job = NULL;
    suite_set_progress(SUITE_ID_BTN_WAIS, -1);

    if (j->discard) {                         /* Disconnect came: nothing to show */
        wais_job_free(j);
        wais_job_buttons(FALSE);
        return;
    }
    if (j->outcome == 2) {
        wais_status_if_active(j->content, "Cancelled.");
    } else if (j->outcome != 0) {
        wais_status_if_active(j->content, j->status_msg);
    } else if (j->kind == WAIS_JOB_SEARCH) {
        long i;
        g_w_response = j->response;
        j->response  = NULL;                  /* owned by the module now */
        g_w_info = g_w_response
                   ? (WAISSearchResponse *)g_w_response->DatabaseDiagnosticRecords
                   : NULL;
        g_w_count = 0;
        g_w_top_score = 0;
        wais_order_identity();
        if (g_w_info && g_w_info->DocHeaders) {
            for (i = 0; g_w_info->DocHeaders[i] != 0; i++) {
                if (g_w_info->DocHeaders[i]->Score > g_w_top_score)
                    g_w_top_score = g_w_info->DocHeaders[i]->Score;
            }
            g_w_count = (int)i;
            /* Documents named in the title first (2026-12-01): order the
             * rows by the words actually sent (j->query, not the box, which
             * may have changed meanwhile). Server order inside each tier;
             * no score changes. A list longer than the tab asks for keeps
             * the server's order. */
            if (j->title_first && g_w_count > 1 && g_w_count <= WAIS_MAX_DOCS) {
                const char *heads[WAIS_MAX_DOCS];
                for (i = 0; i < g_w_count; i++) {
                    WAISDocumentHeader *h = g_w_info->DocHeaders[i];
                    heads[i] = (h && h->Headline) ? trim_junk(h->Headline) : NULL;
                }
                g_w_promoted = wais_title_order(j->query, heads, g_w_count, g_w_order);
            }
            for (i = 0; i < g_w_count; i++)
                SendMessageA(g_w_list, LB_ADDSTRING, 0, (LPARAM)i);
        }
        /* the bar on the first hit, as a Gopher menu opens */
        if (g_w_count > 0) SendMessageA(g_w_list, LB_SETCURSEL, 0, 0);
        g_w_current_view = 1;
        wais_apply_view();
        if (g_w_promoted > 0)
            _snprintf(status, sizeof status,
                      "Search: Done (%d document%s; %d title match%s listed first)",
                      g_w_count, g_w_count == 1 ? "" : "s",
                      g_w_promoted, g_w_promoted == 1 ? "" : "es");
        else
            _snprintf(status, sizeof status, "Search: Done (%d document%s)", g_w_count,
                      g_w_count == 1 ? "" : "s");
        status[sizeof status - 1] = '\0';
        wais_status_if_active(j->content, status);
        if (wais_tab_active() && g_w_count > 0) SetFocus(g_w_list);
    } else if (j->kind == WAIS_JOB_SAVE) {
        size_t n = 0;
        char  *clean = wais_clean_body(j->body, j->body_len, &n);
        BOOL   ok = clean && wais_write_file(j->save_path, clean, n);
        free(clean);
        if (wais_tab_active()) wais_saved_status(j->save_path, n, ok);
    } else {
        size_t n = 0;
        char  *clean = wais_clean_body(j->body, j->body_len, &n);
        if (clean) {
            if (g_w_document_text) free(g_w_document_text);
            g_w_document_text = clean;
            g_w_doc_index = j->doc_index;
            wais_show_view(2);
        }
        wais_status_if_active(j->content, "Document: Done");
    }
    wais_job_free(j);
    wais_job_buttons(FALSE);
}

static void wais_start_job(HWND content, WAISJob *j)
{
    HANDLE thr;
    int    port_int = atoi(g_w_active_port);
    if (port_int <= 0) port_int = 210;
    j->content = content;
    j->port = port_int;
    strncpy(j->host, g_w_active_host, sizeof j->host - 1);
    strncpy(j->db,   g_w_active_db,   sizeof j->db - 1);
    g_w_job = j;
    wais_job_buttons(TRUE);
    wais_status(content, "Connecting...");
    thr = CreateThread(NULL, 0, wais_job_worker, j, 0, NULL);
    if (!thr) {
        g_w_job = NULL;
        wais_job_free(j);
        wais_job_buttons(FALSE);
        wais_status(content, "Cannot start the WAIS thread.");
        return;
    }
    CloseHandle(thr);
    g_w_job_timer_id = SetTimer(content, WAIS_JOB_TIMER_ID, 100, wais_job_timer_proc);
}

/* RUN (or Enter in the query box): read the query, start the job; the
 * timer applies the result. */
static void wais_on_search(HWND content)
{
    char     query[1024];
    WAISJob *j;
    if (!g_w_connected) return;
    if (g_w_job || g_w_probe) {
        wais_status(content, "WAIS is busy: press Esc to cancel.");
        return;
    }
    GetWindowTextA(g_w_search_edit, query, sizeof(query));
    if (!query[0]) {
        wais_status(content, "Type what to look for under Tell me about:, then press RUN.");
        return;
    }
    wais_clear_results();
    wais_apply_view();
    j = (WAISJob *)calloc(1, sizeof *j);
    if (!j) { wais_status(content, "Out of memory."); return; }
    j->kind = WAIS_JOB_SEARCH;
    strncpy(j->query, query, sizeof j->query - 1);
    /* the setting in force when the search starts; a list on show is
     * never re-sorted (operator, 2026-12-01) */
    j->title_first = suite_config_wais_title_first();
    j->shown_stage = -1;
    wais_start_job(content, j);
}

/* A retrieval job for the current line (View, or Save with a path). */
static WAISJob *wais_retrieval_job(int kind, int idx)
{
    WAISDocumentHeader *h = wais_hit(idx);
    WAISJob *j;
    if (!h) return NULL;
    j = (WAISJob *)calloc(1, sizeof *j);
    if (!j) return NULL;
    j->kind      = kind;
    j->doc_index = idx;
    j->docID     = duplicateAny(h->DocumentID);
    j->doc_size  = h->DocumentLength;
    strncpy(j->type, wais_hit_type(h), sizeof j->type - 1);
    j->shown_stage = -1;
    if (!j->docID) { free(j); return NULL; }
    return j;
}

/* View, Enter or a double-click: open the current line in the pane. */
static void wais_on_view(HWND content)
{
    int      idx = wais_selected();
    WAISJob *j;
    if (!g_w_connected) return;
    if (g_w_job || g_w_probe) {
        wais_status(content, "WAIS is busy: press Esc to cancel.");
        return;
    }
    if (idx < 0) { wais_status(content, "Select a document first."); return; }
    /* the one already read: from memory, as Forward would */
    if (idx == g_w_doc_index && g_w_document_text) {
        wais_show_view(2);
        wais_status(content, "Document: Done");
        return;
    }
    j = wais_retrieval_job(WAIS_JOB_VIEW, idx);
    if (!j) { wais_status(content, "Out of memory."); return; }
    wais_start_job(content, j);
}

/* A file name from the title: the letters the file system refuses, and
 * control characters, become spaces; runs of spaces close up; at most 60
 * characters; ".txt" after. "document.txt" if nothing is left. */
static void wais_propose_name(const char *title_utf8, wchar_t *out, size_t cap)
{
    wchar_t w[512];
    int     n, i, o = 0;
    BOOL    space = FALSE;
    n = MultiByteToWideChar(CP_UTF8, 0, title_utf8 ? title_utf8 : "", -1, w, 512);
    if (n <= 0) w[0] = 0;
    w[511] = 0;
    for (i = 0; w[i] && o < 60; i++) {
        wchar_t c = w[i];
        if (c < 32 || wcschr(L"\\/:*?\"<>|", c)) c = L' ';
        if (c == L' ') { if (o > 0 && !space) { out[o++] = L' '; space = TRUE; } }
        else           { out[o++] = c; space = FALSE; }
    }
    while (o > 0 && (out[o - 1] == L' ' || out[o - 1] == L'.')) o--;
    out[o] = 0;
    if (!o) wcscpy(out, L"document");
    if (wcslen(out) + 5 < cap) wcscat(out, L".txt");
}

/* The Save As dialog sits over Navigator, on Navigator's monitor. */
static UINT_PTR CALLBACK wais_save_hook(HWND h, UINT m, WPARAM w, LPARAM l)
{
    (void)w; (void)l;
    if (m == WM_INITDIALOG) {
        RECT r;
        int  x, y;
        GetWindowRect(h, &r);
        suite_center_popup(g_w_content, r.right - r.left, r.bottom - r.top, &x, &y);
        SetWindowPos(h, NULL, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    return 0;
}

/* Save: the Windows 3.1 Save As dialog (the common dialog's own old-style
 * template, chosen by a hook without OFN_EXPLORER), in the configured
 * Downloads directory, the name from the title, as .txt. The text is
 * written as the pane shows it (CR LF, the server's UTF-8 bytes). */
static void wais_on_save(HWND content)
{
    int            idx = wais_selected();
    WAISDocumentHeader *h = wais_hit(idx);
    OPENFILENAMEW  ofn;
    wchar_t        path[MAX_PATH], dir[MAX_PATH];
    WAISJob       *j;
    if (!g_w_connected) return;
    if (g_w_job || g_w_probe) {
        wais_status(content, "WAIS is busy: press Esc to cancel.");
        return;
    }
    if (!h) { wais_status(content, "Select a document first."); return; }

    suite_config_downloads_dir_w(dir, MAX_PATH);
    suite_config_ensure_dir_w(dir);
    wais_propose_name(wais_hit_title(h), path, MAX_PATH);

    memset(&ofn, 0, sizeof ofn);
    ofn.lStructSize     = sizeof ofn;
    ofn.hwndOwner       = GetAncestor(content, GA_ROOT);
    ofn.lpstrFilter     = L"Text Files (*.txt)\0*.txt\0All Files (*.*)\0*.*\0";
    ofn.nFilterIndex    = 1;
    ofn.lpstrFile       = path;
    ofn.nMaxFile        = MAX_PATH;
    ofn.lpstrInitialDir = dir;
    ofn.lpstrTitle      = L"Save As";
    ofn.lpstrDefExt     = L"txt";
    ofn.Flags           = OFN_ENABLEHOOK | OFN_OVERWRITEPROMPT | OFN_HIDEREADONLY |
                          OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_LONGNAMES;
    ofn.lpfnHook        = wais_save_hook;
    if (!GetSaveFileNameW(&ofn)) {
        wais_status(content, CommDlgExtendedError() ? "The Save As dialog could not open."
                                                    : "Save cancelled.");
        return;
    }

    /* the document on show: from memory, no second retrieval */
    if (idx == g_w_doc_index && g_w_document_text) {
        size_t n = strlen(g_w_document_text);
        wais_saved_status(path, n, wais_write_file(path, g_w_document_text, n));
        return;
    }
    j = wais_retrieval_job(WAIS_JOB_SAVE, idx);
    if (!j) { wais_status(content, "Out of memory."); return; }
    wcsncpy(j->save_path, path, MAX_PATH - 1);
    wais_start_job(content, j);
}

/* ------------------------------------------------------------------ */
/* Layout.                                                             */
/* ------------------------------------------------------------------ */

void wais_module_resize(HWND content, int w, int h)
{
    const int margin = 16;
    const int row_h  = 26;
    const int y1     = 14;                       /* Sources and the fields   */
    const int y2     = 50;                       /* "Tell me about:"         */
    const int y3     = 102;                      /* Back/Forward, the box    */
    const int y4     = y3 + WTB_GOPHER_HEIGHT + 10;   /* the results / document */
    int x, run_x, gx, ph, pw;

    (void)content;
    if (!g_w_output) return;

    /* Row 1: Sources, Server, Port, Database, then the toggle. */
    x = margin;
    MoveWindow(g_w_sources_lbl, x, y1 + 4, 56, 20, TRUE);  x += 58;
    MoveWindow(g_w_sources,     x, y1 + 2, 170, 200, TRUE); x += 170 + 16;
    MoveWindow(g_w_server_lbl,  x, y1 + 4, 46, 20, TRUE);  x += 48;
    MoveWindow(g_w_server_edit, x, y1, 200, row_h, TRUE);   x += 200 + 12;
    MoveWindow(g_w_port_lbl,    x, y1 + 4, 32, 20, TRUE);  x += 34;
    MoveWindow(g_w_port_edit,   x, y1, 50, row_h, TRUE);    x += 50 + 12;
    MoveWindow(g_w_db_lbl,      x, y1 + 4, 62, 20, TRUE);  x += 64;
    MoveWindow(g_w_db_edit,     x, y1, 130, row_h, TRUE);   x += 130 + 12;
    /* the toggle right after the Database field (operator, 2026-11-30) */
    MoveWindow(g_w_connect_btn, x, y1 + (row_h - W31_TOGGLE_H) / 2,
               W31_TOGGLE_W, W31_TOGGLE_H, TRUE);

    /* RUN: the right of rows 2 and 3. */
    run_x = w - margin - WAIS_RUN_W;
    MoveWindow(g_w_run_panel, run_x, y2, WAIS_RUN_W, y3 + WTB_GOPHER_HEIGHT - y2, TRUE);
    MoveWindow(g_w_search_btn, 0, 0, WAIS_RUN_W, y3 + WTB_GOPHER_HEIGHT - y2, TRUE);

    /* Row 2: the label, the query box below it. */
    MoveWindow(g_w_search_lbl,  margin, y2, 120, 18, TRUE);
    MoveWindow(g_w_search_edit, margin, y2 + 18, run_x - 12 - margin, row_h, TRUE);

    /* Row 3: Back and Forward (the Web tab's), the Retrieve Document box,
     * the protocol. */
    MoveWindow(g_w_nav_panel, margin, y3, WAIS_NAV_W, WTB_GOPHER_HEIGHT, TRUE);
    MoveWindow(g_w_back_btn, 3, 3, WTB_BTN_W, WTB_BTN_H, TRUE);
    MoveWindow(g_w_fwd_btn,  3 + WTB_BTN_W, 3, WTB_BTN_W, WTB_BTN_H, TRUE);
    gx = margin + WAIS_NAV_W + 12;
    MoveWindow(g_w_group, gx, y3, WAIS_GROUP_W, WTB_GOPHER_HEIGHT, TRUE);
    MoveWindow(g_w_view_btn, 10, 20, WAIS_GROUP_BTN_W, WAIS_GROUP_BTN_H, TRUE);
    MoveWindow(g_w_save_btn, 10 + WAIS_GROUP_BTN_W + 6, 20, WAIS_GROUP_BTN_W, WAIS_GROUP_BTN_H, TRUE);
    MoveWindow(g_w_proto_lbl, gx + WAIS_GROUP_W + 16, y3 + 22, 200, 20, TRUE);

    /* The results area: the header bar on top, always; the list or the
     * document pane under it (wais_place_views). */
    pw = w - 2 * margin;
    ph = h - y4 - margin;
    if (ph < WAIS_HDR_H + 40) ph = WAIS_HDR_H + 40;
    g_w_area.left = margin; g_w_area.top = y4;
    g_w_area.right = margin + pw; g_w_area.bottom = y4 + ph;
    wais_place_views();
}

/* ------------------------------------------------------------------ */
/* Activate: build all controls inside the content panel.              */
/* ------------------------------------------------------------------ */

/* Everything shown with the tab; the results panel and the document pane
 * are shown by wais_apply_view, one at a time. */
static HWND *wais_plain_controls(int *n)
{
    static HWND a[20];
    int k = 0;
    a[k++] = g_w_sources_lbl;  a[k++] = g_w_sources;
    a[k++] = g_w_server_lbl;   a[k++] = g_w_server_edit;
    a[k++] = g_w_port_lbl;     a[k++] = g_w_port_edit;
    a[k++] = g_w_db_lbl;       a[k++] = g_w_db_edit;
    a[k++] = g_w_connect_btn;
    a[k++] = g_w_search_lbl;   a[k++] = g_w_search_edit;
    a[k++] = g_w_run_panel;
    a[k++] = g_w_nav_panel;    a[k++] = g_w_group;
    a[k++] = g_w_proto_lbl;
    *n = k;
    return a;
}

static void wais_make_fonts(void)
{
    if (!g_w_font_list) {
        /* The Gopher tab's menu face, so the two lists read alike
         * (gopher_module.c: Ubuntu Mono, embedded, 18 px). */
        g_w_font_list = CreateFontA(-18, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, "Ubuntu Mono");
        if (!g_w_font_list)
            g_w_font_list = CreateFontA(16, 0, 0, 0, FW_NORMAL, 0, 0, 0,
                DEFAULT_CHARSET, 0, 0, 0, FIXED_PITCH, "Consolas");
    }
    if (!g_w_font_run) {
        /* RUN in big bold letters: MS Sans Serif bold at 24 px, the
         * 18-point size the period bitmap face ships, so it stays crisp. */
        g_w_font_run = CreateFontA(-24, 0, 0, 0, FW_BOLD, 0, 0, 0, ANSI_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, NONANTIALIASED_QUALITY,
            DEFAULT_PITCH | FF_SWISS, "MS Sans Serif");
    }
    {
        HDC dc = GetDC(NULL);
        HGDIOBJ old = SelectObject(dc, g_w_font_list ? g_w_font_list : g_hFontUI);
        TEXTMETRICA tm;
        GetTextMetricsA(dc, &tm);
        g_w_row_h = tm.tmHeight + 2;            /* as the Gopher rows */
        if (g_w_row_h < 18) g_w_row_h = 18;     /* the 16 px icon */
        SelectObject(dc, old);
        ReleaseDC(NULL, dc);
    }
}

void wais_module_activate(HWND content)
{
    HINSTANCE hInst = (HINSTANCE)GetWindowLongPtrA(content, GWLP_HINSTANCE);
    RECT rc;
    HWND *all;
    int  n, i;

    g_w_content = content;

    /* Re-activation path: controls already exist, just show them and
     * preserve everything. */
    if (g_w_controls_created) {
        all = wais_plain_controls(&n);
        for (i = 0; i < n; i++) ShowWindow(all[i], SW_SHOW);
        g_w_tab_shown = TRUE;
        wais_apply_view();
        PostMessageA(g_w_results_panel, WM_WAIS_FOCUS, 0, 0);
        return;
    }

    if (!g_w_active_host[0]) {
        strcpy(g_w_active_host, WAIS_DEFAULT_HOST);
        strcpy(g_w_active_port, WAIS_DEFAULT_PORT);
        strcpy(g_w_active_db,   WAIS_DEFAULT_DB);
    }
    wais_make_fonts();

    /* Row 1 */
    g_w_sources_lbl = CreateWindowA("STATIC", "Sources:",
        WS_CHILD | WS_VISIBLE | SS_LEFTNOWORDWRAP, 0, 0, 56, 20, content, NULL, hInst, NULL);
    g_w_sources = CreateWindowA("COMBOBOX", "",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
        0, 0, 170, 200, content, (HMENU)(INT_PTR)IDC_WAIS_SOURCES, hInst, NULL);
    suite_sites_fill_combo(g_w_sources, SITES_TAB_WAIS);
    g_w_server_lbl = CreateWindowA("STATIC", "Server:",
        WS_CHILD | WS_VISIBLE, 0, 0, 46, 20, content, NULL, hInst, NULL);
    g_w_server_edit = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", g_w_active_host,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
        0, 0, 200, 26, content, (HMENU)(INT_PTR)IDC_WAIS_SERVER_EDIT, hInst, NULL);
    g_w_port_lbl = CreateWindowA("STATIC", "Port:",
        WS_CHILD | WS_VISIBLE, 0, 0, 32, 20, content, NULL, hInst, NULL);
    g_w_port_edit = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", g_w_active_port,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_NUMBER,
        0, 0, 50, 26, content, (HMENU)(INT_PTR)IDC_WAIS_PORT_EDIT, hInst, NULL);
    g_w_db_lbl = CreateWindowA("STATIC", "Database:",
        WS_CHILD | WS_VISIBLE, 0, 0, 62, 20, content, NULL, hInst, NULL);
    g_w_db_edit = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", g_w_active_db,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
        0, 0, 130, 26, content, (HMENU)(INT_PTR)IDC_WAIS_DB_EDIT, hInst, NULL);
    g_w_connect_btn = CreateWindowA("BUTTON", "Connect",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        0, 0, W31_TOGGLE_W, W31_TOGGLE_H, content, (HMENU)(INT_PTR)IDC_WAIS_CONNECT_BTN, hInst, NULL);
    g_w_disconnect_btn = NULL;   /* merged into the Connect toggle, 2026-11-11 */
    w31_connect_on_enter(g_w_server_edit, g_w_connect_btn);   /* Navigator 2.0 part 7 */
    w31_connect_on_enter(g_w_port_edit,   g_w_connect_btn);
    w31_connect_on_enter(g_w_connect_btn, g_w_connect_btn);

    /* Row 2 and RUN */
    g_w_search_lbl = CreateWindowA("STATIC", "Tell me about:",
        WS_CHILD | WS_VISIBLE | SS_LEFTNOWORDWRAP, 0, 0, 120, 18, content, NULL, hInst, NULL);
    g_w_search_edit = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
        0, 0, 200, 26, content, (HMENU)(INT_PTR)IDC_WAIS_SEARCH_EDIT, hInst, NULL);
    g_w_run_panel = wais_panel(content, hInst, WP_RUN, NULL);
    g_w_search_btn = CreateWindowA("BUTTON", "RUN",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
        0, 0, WAIS_RUN_W, 100, g_w_run_panel, (HMENU)(INT_PTR)IDC_WAIS_SEARCH_BTN, hInst, NULL);

    /* Row 3: Back and Forward as the Web tab draws them, then the box */
    g_w_nav_panel = web_toolbar_create(content, hInst);
    g_w_back_btn  = web_toolbar_button(g_w_nav_panel, IDC_WAIS_BACK_BTN, "Back",    WTB_ICON_BACK);
    g_w_fwd_btn   = web_toolbar_button(g_w_nav_panel, IDC_WAIS_FWD_BTN,  "Forward", WTB_ICON_FORWARD);
    g_w_group = wais_panel(content, hInst, WP_GROUP, "Retrieve Document");
    g_w_view_btn = CreateWindowA("BUTTON", "View",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        0, 0, WAIS_GROUP_BTN_W, WAIS_GROUP_BTN_H, g_w_group, (HMENU)(INT_PTR)IDC_WAIS_VIEW_BTN, hInst, NULL);
    g_w_save_btn = CreateWindowA("BUTTON", "Save",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        0, 0, WAIS_GROUP_BTN_W, WAIS_GROUP_BTN_H, g_w_group, (HMENU)(INT_PTR)IDC_WAIS_SAVE_BTN, hInst, NULL);
    g_w_proto_lbl = CreateWindowA("STATIC", "Protocol: Z39.50-1988",
        WS_CHILD | WS_VISIBLE, 0, 0, 200, 20, content, NULL, hInst, NULL);

    /* The results: headers painted by the panel, the list under them */
    g_w_results_panel = wais_panel(content, hInst, WP_RESULTS, NULL);
    ShowWindow(g_w_results_panel, SW_HIDE);
    g_w_list = CreateWindowExA(WS_EX_CLIENTEDGE, "LISTBOX", "",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY |
        LBS_OWNERDRAWFIXED | LBS_NOINTEGRALHEIGHT,
        0, WAIS_HDR_H, 200, 200, g_w_results_panel, (HMENU)(INT_PTR)IDC_WAIS_RESULTS, hInst, NULL);

    /* The document pane: multi-line, read-only, horizontal + vertical scroll. */
    g_w_output = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
        WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL |
        ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | ES_AUTOHSCROLL,
        0, 0, 200, 200, content, (HMENU)(INT_PTR)IDC_WAIS_OUTPUT, hInst, NULL);
    SendMessageA(g_w_output, EM_SETLIMITTEXT, (WPARAM)262144, 0);

    if (g_hFontUI) {
        HWND ui[] = { g_w_sources_lbl, g_w_sources, g_w_server_lbl, g_w_server_edit,
                      g_w_port_lbl, g_w_port_edit, g_w_db_lbl, g_w_db_edit, g_w_connect_btn,
                      g_w_search_lbl, g_w_search_edit, g_w_back_btn, g_w_fwd_btn,
                      g_w_view_btn, g_w_save_btn, g_w_proto_lbl };
        for (i = 0; i < (int)(sizeof ui / sizeof ui[0]); i++)
            SendMessageA(ui[i], WM_SETFONT, (WPARAM)g_hFontUI, TRUE);
    }
    if (g_hFontOutput)
        SendMessageA(g_w_output, WM_SETFONT, (WPARAM)g_hFontOutput, TRUE);

    g_orig_search_proc = (WNDPROC)SetWindowLongPtrA(
        g_w_search_edit, GWLP_WNDPROC, (LONG_PTR)SearchEditSub);
    g_orig_output_proc = (WNDPROC)SetWindowLongPtrA(
        g_w_output,      GWLP_WNDPROC, (LONG_PTR)OutputSub);
    g_orig_list_proc   = (WNDPROC)SetWindowLongPtrA(
        g_w_list,        GWLP_WNDPROC, (LONG_PTR)ListSub);
    /* 2026-11-26 (docs/2026-11-26_WORLD_NEWS_TICKER_RENAMES_BAR_LOCK_WAIS.md
     * s1.2): each field chains to ITS OWN previous WndProc. */
    SetPropA(g_w_server_edit, WAIS_FIELD_OLD, (HANDLE)SetWindowLongPtrA(
        g_w_server_edit, GWLP_WNDPROC, (LONG_PTR)FieldScrollSub));
    SetPropA(g_w_port_edit, WAIS_FIELD_OLD, (HANDLE)SetWindowLongPtrA(
        g_w_port_edit, GWLP_WNDPROC, (LONG_PTR)FieldScrollSub));
    SetPropA(g_w_db_edit, WAIS_FIELD_OLD, (HANDLE)SetWindowLongPtrA(
        g_w_db_edit, GWLP_WNDPROC, (LONG_PTR)FieldScrollSub));

    g_w_controls_created = TRUE;
    g_w_tab_shown = TRUE;
    wais_sources_sync();                       /* Wikipedia, the defaults */

    GetClientRect(content, &rc);
    wais_module_resize(content, rc.right - rc.left, rc.bottom - rc.top);

    /* Initial UI state: pre-connect. */
    wais_set_connected_state(FALSE);
    PostMessageA(g_w_results_panel, WM_WAIS_FOCUS, 0, 0);
}

/* ------------------------------------------------------------------ */
/* Deactivate: hide, keep everything (see [[feedback-module-state-     */
/* preserved]]).                                                       */
/* ------------------------------------------------------------------ */

void wais_module_deactivate(HWND content)
{
    HWND *all;
    int  n, i;
    (void)content;
    if (!g_w_controls_created) return;
    g_w_tab_shown = FALSE;
    all = wais_plain_controls(&n);
    for (i = 0; i < n; i++) ShowWindow(all[i], SW_HIDE);
    ShowWindow(g_w_results_panel, SW_HIDE);
    ShowWindow(g_w_output,        SW_HIDE);
}

/* ------------------------------------------------------------------ */
/* on_command dispatch.                                                */
/* ------------------------------------------------------------------ */

BOOL wais_module_on_command(HWND content, WPARAM wParam, LPARAM lParam)
{
    int id    = LOWORD(wParam);
    int notif = HIWORD(wParam);

    switch (id) {
    case IDC_WAIS_SEARCH_BTN:                       /* RUN */
        if (notif == BN_CLICKED || notif == BN_DOUBLECLICKED) { wais_on_search(content); return TRUE; }
        break;
    case IDC_WAIS_CONNECT_BTN:      /* the toggle: its label says which */
        if (notif == BN_CLICKED) {
            if (g_w_connected) wais_on_disconnect(content);
            else               wais_on_connect(content);
            return TRUE;
        }
        break;
    case IDC_WAIS_DISCONNECT_BTN:
        if (notif == BN_CLICKED) { wais_on_disconnect(content); return TRUE; }
        break;
    case IDC_WAIS_VIEW_BTN:
        if (notif == BN_CLICKED) { wais_on_view(content); return TRUE; }
        break;
    case IDC_WAIS_SAVE_BTN:
        if (notif == BN_CLICKED) { wais_on_save(content); return TRUE; }
        break;
    case IDC_WAIS_BACK_BTN:
        if (notif == BN_CLICKED) {
            if (g_w_current_view == 2) wais_show_view(1);
            return TRUE;
        }
        break;
    case IDC_WAIS_FWD_BTN:
        if (notif == BN_CLICKED) {
            if (g_w_current_view != 2 && g_w_document_text) wais_show_view(2);
            return TRUE;
        }
        break;
    case IDC_WAIS_RESULTS:
        if (notif == LBN_SELCHANGE) { wais_update_buttons(); wais_status_selected(); return TRUE; }
        if (notif == LBN_DBLCLK)    { wais_on_view(content); return TRUE; }
        return TRUE;
    case IDC_WAIS_SOURCES:
        /* act once the list is closed, as the other tabs' Site lists do */
        if ((notif == CBN_SELCHANGE && !SendMessageA((HWND)lParam, CB_GETDROPPEDSTATE, 0, 0))
            || notif == CBN_CLOSEUP) {
            int sel = (int)SendMessageA((HWND)lParam, CB_GETCURSEL, 0, 0);
            if (sel >= 0 && !g_w_connected) wais_pick_source(sel);
            else wais_sources_sync();
        }
        return TRUE;
    case IDC_WAIS_SERVER_EDIT:
    case IDC_WAIS_PORT_EDIT:
    case IDC_WAIS_DB_EDIT:
        if (notif == EN_CHANGE) { wais_sources_sync(); return TRUE; }
        break;
    }
    return FALSE;
}

BOOL wais_module_has_unsaved(void)
{
    return FALSE;
}
