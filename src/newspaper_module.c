/*
 * newspaper_module.c - The Newspaper module: a Windows 3.1 strip
 *                      over a WebView2 host LOCKED to the Teletext reader.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * This file is part of Teletext Navigator.
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 *
 * History: ported in Navigator 1.8 (docs/2026-11-21_NEWSPAPER_CLIENT_N1.md,
 * never committed, reverted 2026-11-22) from the Newspaper of an earlier program
 * tab (AGPLv3, docs/2026-06-15_v0.2.0_NEWSPAPER_MODULE.md). Rebuilt
 * 2026-12-05 (docs/2026-12-05_Navigator_Newspaper_Module.md) as a
 * desktop_only SHELL MODULE, ARPANET's pattern (suite_shell.h
 * desktop_only): it fills the content area below the ribbon, is reached
 * from the Active Desktop's Newspaper icon (always the latest edition),
 * and is left with START or any ribbon button. PDF and DjVu links are NOT
 * routed here: they are for native viewers (a later mission), which may
 * plug in through newspaper_view.h or be modules of their own. No ribbon button, so the 1280 x 960 minimum
 * is untouched. (The standalone window of the same day's first build,
 * docs/2026-12-05_Navigator_Newspaper_Reader_Build.md, is superseded.)
 *
 * A DECLARED MODERN EXCEPTION, like the Gemini tab: BookReader's own page,
 * unchanged (no CSS or script restyling), inside the Windows 3.1 frame.
 * Every other part of Navigator stays on its own period engines.
 *
 *   - The reader is https://newspaper.teletext.ca/ (bare = the newest
 *     evening edition; ?issue=<id> for another). The WebView2 host is
 *     LOCKED to that origin before it exists (wv2_create_locked): other
 *     hosts, in the page or in any frame, are refused; no new windows; no
 *     DevTools, browser context menu or status bubble.
 *   - The strip: Back Issues... / Save PDF... / Print... / [the second
 *     view's button, hidden until a provider registers, newspaper_view.h],
 *     "Page N of M" at the right (a STATIC, readable cross-process).
 *   - Back Issues: the newest N evening editions (14 unless NAVIGATR.INI
 *     [Newspaper] BackIssues says otherwise) and the print replica, then
 *     "Older issues...", which opens the FTP tab at the archive folder.
 *   - Status messages go to Navigator's status bar while the module is
 *     shown, as every tab's do.
 *   - Switching away hides the WebView2 controller and keeps everything
 *     (the issue, the page, the picker); the view is destroyed only with
 *     the main window.
 *   - The WebView2 profile lives beside NAVIGATR.INI, so NAV_CONFIG_INI
 *     moves it for the gates (%LOCALAPPDATA%\Teletext Navigator\WebView2
 *     by default). Nothing modern exists until the window first opens.
 *   - NAV_NEWS_SELFTEST=1 (gates only): once the first issue has loaded,
 *     the body tries what the lock must refuse and writes the outcome to
 *     a hidden STATIC; see nm_selftest_*.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <objbase.h>
#include <commdlg.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "newspaper_module.h"
#include "newspaper_view.h"
#include "newspaper_service.h"
#include "newspaper_picker.h"
#include "newspaper_print.h"
#include "webview2_host_service.h"
#include "suite_shell.h"
#include "suite_w31.h"
#include "suite_infodlg.h"
#include "suite_config.h"

#define NM_CLASS  "TeletextNavigatorNewspaper"

/* The only place the reader lives. The service fetches https://<host>,
 * the view is locked to this origin. */
#define NM_ORIGIN               L"https://" NEWS_DEFAULT_HOST

/* The archive folder for "Older issues..." (the Electronic Edition on FTP). */
#define NM_FTP_ARCHIVE          "ftp://ftp.teletext.ca/pub/newspapers/teletext-electronic/"

/* Back Issues: how many evening editions (D2). */
#define NM_BACK_ISSUES_DEFAULT  14
#define NM_BACK_ISSUES_MAX      200

/* The strip, as on the BBS and RIPscrip tabs: 16 px margins, the 26 px
 * control row at y 14, the view from y 52; the status line at the bottom. */
#define NM_MARGIN               16
#define NM_ROW_Y                14
#define NM_ROW_H                26
#define NM_BAR_H                52
#define NM_BTN_W                95          /* W31_TOGGLE_W, the period size */
#define NM_BTN_H                23
#define NM_BTN_GAP              8
#define NM_PAGE_W               140
#define NM_WELL                 2           /* the sunken frame round the view */

/* Control IDs (8106-8110 as in 0.7.0 and N1). */
#define IDC_NM_BACK_ISSUES      8106
#define IDC_NM_SAVE_PDF         8107
#define IDC_NM_PRINT            8108
#define IDC_NM_PAGE             8109
#define IDC_NM_MSG              8110
#define IDC_NM_VIEW_ALT         8112        /* the second view's button (the seam) */
#define IDC_NM_SELFTEST         8113        /* NAV_NEWS_SELFTEST only */

#define WM_USER_NEWS_INDEX_READY (WM_USER + 71)
#define WM_USER_NEWS_INDEX_FAIL  (WM_USER + 72)
#define WM_USER_NEWS_MANIFEST    (WM_USER + 73)

#define NM_INDICATOR_TIMER_ID    1
#define NM_INDICATOR_TIMER_MS    500
#define NM_WATCHDOG_TIMER_ID     2
#define NM_WATCHDOG_MS           30000      /* the view never came up */
#define NM_SELFTEST_TIMER_ID     3

/* Why the view is not there. */
#define NM_ERR_NONE     0
#define NM_ERR_LOADER   1                   /* WebView2Loader.dll missing */
#define NM_ERR_RUNTIME  2                   /* no WebView2 Runtime        */
#define NM_ERR_START    3                   /* the runtime did not start, or the lock did not take */

typedef struct NmState {
    NewspaperService *svc;
    WV2Host          *wv2;
    HWND              hwnd;

    HWND              btn_back_issues;
    HWND              btn_save_pdf;
    HWND              btn_print;
    HWND              btn_alt;        /* the second view (hidden: no provider) */
    HWND              lbl_page;       /* "Page N of M" (STATIC)      */
    HWND              lbl_msg;        /* the runtime-missing message */
    HWND              lbl_selftest;   /* NAV_NEWS_SELFTEST result    */
    int               err;

    HANDLE            index_thread;
    BOOL              wv2_ready;
    BOOL              index_loaded;
    BOOL              index_failed;
    BOOL              navigated;
    BOOL              manifest_ready;  /* gates Save PDF and Print */
    BOOL              shown;           /* the shell is showing us   */

    char              current_id[16];
    int               current_leaf;    /* 0-based, MGT_BR.currentIndex() */
    int               current_total;   /* MGT_BR.book.getNumLeafs()      */

    news_view_kind    view;
    HWND              alt_hwnd;

    int               blocked_nav, blocked_frame, blocked_newwin;

    /* NAV_NEWS_SELFTEST */
    BOOL              selftest;
    int               st_step;
    char              st_open[16];
    char              st_after[16];

    NewspaperPicker  *picker;
} NmState;

static const news_alt_view *g_alt = NULL;

void newspaper_register_alt_view(const news_alt_view *provider) { g_alt = provider; }

static NmState *nm_get(HWND h)
{ return (NmState *)GetWindowLongPtrA(h, GWLP_USERDATA); }

static void nm_layout(HWND hwnd);
static void nm_navigate_to_issue(NmState *st, const char *issue_id);
static void nm_kick_manifest_fetch(NmState *st);
static void nm_set_view(NmState *st, news_view_kind v);

/* ------------------------------------------------------------------ */
/* Status: Navigator's status bar, only while the shell shows us.      */
/* ------------------------------------------------------------------ */

static void nm_status(NmState *st, const char *fmt, ...)
{
    char buf[400];
    va_list ap;
    if (!st || !st->shown) return;
    va_start(ap, fmt);
    _vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
    va_end(ap);
    buf[sizeof(buf) - 1] = '\0';
    suite_set_status(buf);
}

static const NewspaperIssue *nm_issue(NmState *st, const char *id)
{
    int i, n;
    if (!st || !st->svc || !id || !*id) return NULL;
    n = news_issue_count(st->svc);
    for (i = 0; i < n; i++) {
        const NewspaperIssue *it = news_issue_at(st->svc, i);
        if (it && strcmp(it->id, id) == 0) return it;
    }
    return NULL;
}

static void nm_status_issue(NmState *st)
{
    const NewspaperIssue *it = nm_issue(st, st ? st->current_id : NULL);
    if (!st) return;
    if (st->err) return;                      /* the body says why */
    if (it && it->title[0])      nm_status(st, "%s", it->title);
    else if (st->current_id[0])  nm_status(st, "%s", st->current_id);
    else if (st->index_failed)   nm_status(st, "Opening the newest edition of The Teletext...");
    else                         nm_status(st, "Opening The Teletext...");
}

static BOOL nm_is_latest(NmState *st)
{
    const char *latest = st && st->svc ? news_latest_id(st->svc) : NULL;
    return latest && *latest && st->current_id[0] && strcmp(latest, st->current_id) == 0;
}

/* ------------------------------------------------------------------ */
/* The second view (newspaper_view.h).                                 */
/* ------------------------------------------------------------------ */

static void nm_update_alt(NmState *st)
{
    BOOL avail;
    if (!st || !st->btn_alt) return;
    if (!g_alt || st->err) {                  /* no provider: nothing shows */
        ShowWindow(st->btn_alt, SW_HIDE);
        EnableWindow(st->btn_alt, FALSE);
        return;
    }
    avail = st->current_id[0] && g_alt->available &&
            g_alt->available(st->current_id, nm_is_latest(st));
    SetWindowTextA(st->btn_alt, st->view == NEWS_VIEW_ALT
                   ? g_alt->label_show_pages : g_alt->label_show_alt);
    EnableWindow(st->btn_alt, avail || st->view == NEWS_VIEW_ALT);
    ShowWindow(st->btn_alt, SW_SHOW);
}

static void nm_set_view(NmState *st, news_view_kind v)
{
    if (!st) return;
    if (v == NEWS_VIEW_ALT) {
        HWND w;
        if (!g_alt || !g_alt->create || !st->current_id[0]) return;
        if (st->view == NEWS_VIEW_ALT) return;
        if (st->picker && picker_hwnd(st->picker) && IsWindowVisible(picker_hwnd(st->picker)))
            picker_hide(st->picker);
        w = g_alt->create(st->hwnd, st->current_id);
        if (!w) { nm_update_alt(st); return; }
        st->alt_hwnd = w;
        st->view = NEWS_VIEW_ALT;
        if (st->wv2) wv2_set_visible(st->wv2, FALSE);
        ShowWindow(w, SW_SHOW);
    } else {
        if (st->alt_hwnd) {
            if (g_alt && g_alt->destroy) g_alt->destroy(st->alt_hwnd);
            else DestroyWindow(st->alt_hwnd);
            st->alt_hwnd = NULL;
        }
        st->view = NEWS_VIEW_PAGES;
        if (st->wv2 && st->shown) wv2_set_visible(st->wv2, TRUE);
    }
    nm_layout(st->hwnd);
    nm_update_alt(st);
}

/* ------------------------------------------------------------------ */
/* The WebView2 Runtime probe.                                         */
/* ------------------------------------------------------------------ */

/* WebView2Loader.dll exports this; it answers without starting anything,
 * and honours WEBVIEW2_BROWSER_EXECUTABLE_FOLDER as the create call does
 * (which is how the gate stands in for a machine without the runtime). */
typedef HRESULT (STDAPICALLTYPE *PFN_GetVer)(PCWSTR browserExecutableFolder,
                                             LPWSTR *versionInfo);

static int nm_probe_runtime(void)
{
    char    path[MAX_PATH];
    HMODULE dll = NULL;
    DWORD   n = GetModuleFileNameA(NULL, path, MAX_PATH);
    PFN_GetVer getver;
    LPWSTR  ver = NULL;
    HRESULT hr;

    /* The same search order as webview2_host_service.c: beside the exe
     * first, then the ordinary search. */
    if (n > 0 && n < MAX_PATH) {
        char *slash = strrchr(path, '\\');
        if (slash) {
            strcpy(slash + 1, "WebView2Loader.dll");
            dll = LoadLibraryExA(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
        }
    }
    if (!dll) dll = LoadLibraryA("WebView2Loader.dll");
    if (!dll) return NM_ERR_LOADER;
    getver = (PFN_GetVer)GetProcAddress(dll, "GetAvailableCoreWebView2BrowserVersionString");
    if (!getver) return NM_ERR_NONE;          /* cannot tell: try the create */
    hr = getver(NULL, &ver);
    if (ver) CoTaskMemFree(ver);
    /* The loader stays loaded: the host service uses it next. */
    return (SUCCEEDED(hr) && ver) ? NM_ERR_NONE : NM_ERR_RUNTIME;
}

static void nm_show_error(NmState *st, int err)
{
    const char *text;
    if (!st) return;
    st->err = err;
    switch (err) {
    case NM_ERR_LOADER:
        text = "The Newspaper cannot open: WebView2Loader.dll is missing "
               "from the Teletext Navigator folder.\r\n\r\n"
               "Reinstall Teletext Navigator to put it back.";
        break;
    case NM_ERR_START:
        text = "The Newspaper cannot open: the Microsoft Edge WebView2 "
               "Runtime did not start.\r\n\r\n"
               "Close this window and open the Newspaper again. If this "
               "keeps happening, reinstall the WebView2 Runtime from "
               "Microsoft.";
        break;
    case NM_ERR_RUNTIME:
    default:
        text = "WebView2 runtime not installed.\r\n\r\n"
               "The Newspaper shows The Teletext with the Microsoft Edge "
               "WebView2 Runtime, which is not installed on this "
               "computer.\r\n\r\n"
               "Install the Evergreen WebView2 Runtime, free from "
               "Microsoft:\r\n"
               "https://go.microsoft.com/fwlink/p/?LinkId=2124703\r\n\r\n"
               "then open the Newspaper again. Every other part of Teletext "
               "Navigator works without it. The Teletext is also on FTP, "
               "Gopher and the BBS.";
        break;
    }
    if (st->picker) picker_hide(st->picker);
    if (st->view == NEWS_VIEW_ALT) nm_set_view(st, NEWS_VIEW_PAGES);
    if (st->lbl_msg) {
        SetWindowTextA(st->lbl_msg, text);
        ShowWindow(st->lbl_msg, SW_SHOW);
    }
    EnableWindow(st->btn_back_issues, FALSE);
    EnableWindow(st->btn_save_pdf,    FALSE);
    EnableWindow(st->btn_print,       FALSE);
    SetWindowTextA(st->lbl_page, "");
    if (st->wv2) { wv2_destroy(st->wv2); st->wv2 = NULL; }
    nm_status(st, "The Newspaper cannot open. See the message in the window.");
    nm_update_alt(st);
    nm_layout(st->hwnd);
}

/* ------------------------------------------------------------------ */
/* Worker: load index.json off the UI thread.                          */
/* ------------------------------------------------------------------ */

static DWORD WINAPI nm_index_worker(LPVOID arg)
{
    HWND     hwnd = (HWND)arg;
    NmState *st   = nm_get(hwnd);
    if (!st || !st->svc) return 0;
    if (news_load_index(st->svc))
        PostMessageA(hwnd, WM_USER_NEWS_INDEX_READY, 0, 0);
    else
        PostMessageA(hwnd, WM_USER_NEWS_INDEX_FAIL, 0, 0);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Navigation + WV2 callbacks.                                         */
/* ------------------------------------------------------------------ */

static void nm_navigate_to_issue(NmState *st, const char *issue_id)
{
    wchar_t url[256];
    if (!st || !st->wv2 || !issue_id || !*issue_id) return;
    if (st->view == NEWS_VIEW_ALT) nm_set_view(st, NEWS_VIEW_PAGES);
    lstrcpynA(st->current_id, issue_id, sizeof(st->current_id));
    _snwprintf(url, sizeof(url) / sizeof(url[0]),
               L"%s/?issue=%S", NM_ORIGIN, issue_id);
    url[sizeof(url) / sizeof(url[0]) - 1] = L'\0';
    wv2_navigate(st->wv2, url);
    st->navigated = TRUE;
    st->manifest_ready = FALSE;
    st->current_leaf = -1;
    st->current_total = 0;
    SetWindowTextA(st->lbl_page, "");
    EnableWindow(st->btn_save_pdf, FALSE);
    EnableWindow(st->btn_print, FALSE);
    nm_status_issue(st);
    nm_update_alt(st);
}

/* index.json could not be read: the bare host opens the newest evening
 * edition by itself. Save PDF and Print need an id, so they stay off. */
static void nm_navigate_to_front(NmState *st)
{
    wchar_t url[256];
    if (!st || !st->wv2 || st->navigated) return;
    _snwprintf(url, sizeof(url) / sizeof(url[0]), L"%s/", NM_ORIGIN);
    url[sizeof(url) / sizeof(url[0]) - 1] = L'\0';
    wv2_navigate(st->wv2, url);
    st->navigated = TRUE;
    nm_status_issue(st);
}

static void nm_navigate_to_latest(NmState *st)
{
    const char *latest;
    if (!st || !st->svc) return;
    latest = news_latest_id(st->svc);
    if (!latest || !*latest) {
        if (!st->navigated) nm_navigate_to_front(st);
        return;
    }
    if (st->current_id[0] && st->navigated) return;
    nm_navigate_to_issue(st, latest);
}

static void nm_wv2_ready_cb(WV2Host *h, void *u)
{
    NmState *st = (NmState *)u;
    (void)h;
    if (!st) return;
    st->wv2_ready = TRUE;
    KillTimer(st->hwnd, NM_WATCHDOG_TIMER_ID);
    SetTimer(st->hwnd, NM_INDICATOR_TIMER_ID, NM_INDICATOR_TIMER_MS, NULL);
    if (st->index_loaded)      nm_navigate_to_latest(st);
    else if (st->index_failed) nm_navigate_to_front(st);
}

static void nm_wv2_nav_cb(WV2Host *h, const wchar_t *uri, void *u)
{
    NmState *st = (NmState *)u;
    (void)h; (void)uri;
    if (!st) return;
    /* Save PDF and Print need the manifest cached; fetch it off the UI
     * thread so the buttons come on a beat after the page lands. */
    nm_kick_manifest_fetch(st);
}

/* What the lock refused. Counted (the self-test reads the counts) and
 * said on the status line; the page stays where it was. */
static void nm_wv2_blocked_cb(const wchar_t *uri, int kind, void *u)
{
    NmState *st = (NmState *)u;
    (void)uri;
    if (!st) return;
    if (kind == WV2_BLOCK_NAV)        st->blocked_nav++;
    else if (kind == WV2_BLOCK_FRAME) st->blocked_frame++;
    else                              st->blocked_newwin++;
    nm_status(st, "%s", kind == WV2_BLOCK_NEWWINDOW
              ? "The Newspaper opens no other windows."
              : "The Newspaper shows only The Teletext; that address was not opened.");
}

/* The indicator poll. The script returns a JSON string "n,m" (n 1-based)
 * or "0,0" before BookReader is up. */
static void nm_indicator_result_cb(const wchar_t *result, void *user)
{
    NmState *st = (NmState *)user;
    int n = 0, total = 0;
    char ascii[64], text[64];
    int  i;
    if (!st || !result || st->err) return;
    {
        const wchar_t *p = result;
        if (*p == L'"') p++;
        for (i = 0; i < (int)sizeof(ascii) - 1 && *p && *p != L'"'; p++)
            ascii[i++] = (*p > 0 && *p < 0x80) ? (char)*p : '?';
        ascii[i] = '\0';
    }
    if (sscanf(ascii, "%d,%d", &n, &total) != 2) return;
    if (n <= 0 || total <= 0) return;
    if (n > total) n = total;
    if (n - 1 == st->current_leaf && total == st->current_total) return;
    st->current_leaf  = n - 1;
    st->current_total = total;
    _snprintf(text, sizeof(text), "Page %d of %d", n, total);
    text[sizeof(text) - 1] = '\0';
    SetWindowTextA(st->lbl_page, text);
}

static void nm_wv2_msg_cb(WV2Host *h, const wchar_t *msg, void *u)
{ (void)h; (void)msg; (void)u; }

/* ------------------------------------------------------------------ */
/* NAV_NEWS_SELFTEST: the lock, tried from inside the live page.       */
/* ------------------------------------------------------------------ */
/* Gates only (the env var is never set for users). After the first issue
 * has loaded: step 1 asks the page to open a window to another host,
 * step 2 adds a frame from another host, step 3 sends the page itself to
 * another host, step 4 checks the reader is still there. The result, in a
 * hidden STATIC a harness reads:
 *   SELFTEST devtools=0 ctxmenu=0 statusbar=0 hardened=1 open=null
 *   nav=1 frame=1 newwin=1 reader=1
 * Only the outcome is reported; nothing is navigated anywhere else. */

static void nm_js_capture(char *dst, size_t cap, const wchar_t *result)
{
    size_t i = 0;
    const wchar_t *p = result ? result : L"";
    if (*p == L'"') p++;
    while (i + 1 < cap && *p && *p != L'"') {
        dst[i++] = (*p > 0 && *p < 0x80) ? (char)*p : '?';
        p++;
    }
    dst[i] = 0;
}

static void nm_selftest_open_cb(const wchar_t *r, void *u)
{ NmState *st = (NmState *)u; if (st) nm_js_capture(st->st_open, sizeof st->st_open, r); }

static void nm_selftest_after_cb(const wchar_t *r, void *u)
{ NmState *st = (NmState *)u; if (st) nm_js_capture(st->st_after, sizeof st->st_after, r); }

static void nm_selftest_report(NmState *st)
{
    char buf[256];
    int dt = -1, cm = -1, sb = -1;
    BOOL ok = wv2_hardening(st->wv2, &dt, &cm, &sb);
    _snprintf(buf, sizeof buf,
              "SELFTEST devtools=%d ctxmenu=%d statusbar=%d hardened=%d open=%s "
              "nav=%d frame=%d newwin=%d reader=%s",
              dt, cm, sb, ok ? 1 : 0, st->st_open[0] ? st->st_open : "?",
              st->blocked_nav, st->blocked_frame, st->blocked_newwin,
              st->st_after[0] ? st->st_after : "?");
    buf[sizeof buf - 1] = 0;
    if (st->lbl_selftest) SetWindowTextA(st->lbl_selftest, buf);
}

static void nm_selftest_step(NmState *st)
{
    if (!st->wv2 || !wv2_ready(st->wv2)) return;
    switch (st->st_step++) {
    case 0:
        wv2_eval_js(st->wv2,
            L"(function(){try{var w=window.open('https://example.com/','_blank');"
            L"return w===null?'null':'window';}catch(e){return 'threw';}})()",
            nm_selftest_open_cb, st);
        break;
    case 1:
        wv2_eval_js(st->wv2,
            L"(function(){var f=document.createElement('iframe');"
            L"f.style.display='none';f.src='https://example.com/';"
            L"document.body.appendChild(f);return 'ok';})()",
            NULL, NULL);
        break;
    case 2:
        wv2_eval_js(st->wv2, L"location.href='https://example.com/';", NULL, NULL);
        break;
    case 3:
        wv2_eval_js(st->wv2,
            L"(function(){return (location.host==='" NEWS_DEFAULT_HOST L"'&&"
            L"!!window.MGT_BR)?'1':'0';})()",
            nm_selftest_after_cb, st);
        break;
    default:
        KillTimer(st->hwnd, NM_SELFTEST_TIMER_ID);
        nm_selftest_report(st);
        break;
    }
}

/* ------------------------------------------------------------------ */
/* Manifest worker (gates Save PDF and Print).                         */
/* ------------------------------------------------------------------ */

static DWORD WINAPI nm_manifest_worker(LPVOID arg)
{
    HWND     hwnd = (HWND)arg;
    NmState *st   = nm_get(hwnd);
    const NewspaperManifest *m;
    char     issue_local[16];
    if (!st || !st->svc) return 0;
    lstrcpynA(issue_local, st->current_id, sizeof(issue_local));
    if (!issue_local[0]) return 0;
    m = news_fetch_manifest(st->svc, issue_local);
    if (m && IsWindow(hwnd))
        PostMessageA(hwnd, WM_USER_NEWS_MANIFEST, 0, 0);
    return 0;
}

static void nm_kick_manifest_fetch(NmState *st)
{
    HANDLE h;
    if (!st || !st->svc || !st->current_id[0]) return;
    h = CreateThread(NULL, 0, nm_manifest_worker, (LPVOID)st->hwnd, 0, NULL);
    if (h) CloseHandle(h);
}

/* ------------------------------------------------------------------ */
/* Layout.                                                             */
/* ------------------------------------------------------------------ */

static void nm_well_rect(HWND hwnd, RECT *out)
{
    RECT rc;
    GetClientRect(hwnd, &rc);
    out->left   = NM_MARGIN + NM_WELL;
    out->top    = NM_BAR_H + NM_WELL;
    out->right  = rc.right - NM_MARGIN - NM_WELL;
    out->bottom = rc.bottom - NM_MARGIN - NM_WELL;
    if (out->right < out->left) out->right = out->left;
    if (out->bottom < out->top) out->bottom = out->top;
}

static void nm_layout(HWND hwnd)
{
    NmState *st = nm_get(hwnd);
    RECT     rc, well;
    int      x, y;
    if (!st) return;
    GetClientRect(hwnd, &rc);
    nm_well_rect(hwnd, &well);

    x = NM_MARGIN;
    y = NM_ROW_Y + (NM_ROW_H - NM_BTN_H) / 2;
    MoveWindow(st->btn_back_issues, x, y, NM_BTN_W, NM_BTN_H, TRUE);
    x += NM_BTN_W + NM_BTN_GAP;
    MoveWindow(st->btn_save_pdf, x, y, NM_BTN_W, NM_BTN_H, TRUE);
    x += NM_BTN_W + NM_BTN_GAP;
    MoveWindow(st->btn_print, x, y, NM_BTN_W, NM_BTN_H, TRUE);
    x += NM_BTN_W + NM_BTN_GAP;
    MoveWindow(st->btn_alt, x, y, NM_BTN_W + 20, NM_BTN_H, TRUE);
    MoveWindow(st->lbl_page, rc.right - NM_MARGIN - NM_PAGE_W, NM_ROW_Y + 4,
               NM_PAGE_W, NM_ROW_H - 8, TRUE);

    if (st->lbl_msg) {
        int mw = well.right - well.left - 64;
        if (mw > 560) mw = 560;
        if (mw < 100) mw = 100;
        MoveWindow(st->lbl_msg, well.left + (well.right - well.left - mw) / 2,
                   well.top + 48, mw, 220, TRUE);
    }

    if (st->wv2) {
        HWND wv2_child = wv2_hwnd(st->wv2);
        if (wv2_child) {
            int w = well.right - well.left, h = well.bottom - well.top;
            MoveWindow(wv2_child, well.left, well.top, w, h, TRUE);
            {
                RECT bounds = { 0, 0, w, h };
                wv2_set_bounds(st->wv2, &bounds);
            }
        }
    }
    if (st->alt_hwnd)
        MoveWindow(st->alt_hwnd, well.left, well.top, well.right - well.left,
                   well.bottom - well.top, TRUE);
    if (st->picker) {
        HWND pk = picker_hwnd(st->picker);
        if (pk) MoveWindow(pk, well.left, well.top, well.right - well.left,
                           well.bottom - well.top, TRUE);
    }
    InvalidateRect(hwnd, NULL, TRUE);
}

/* ------------------------------------------------------------------ */
/* Toolbar handlers.                                                   */
/* ------------------------------------------------------------------ */

static void nm_on_picked_issue(const char *issue_id, void *user)
{
    NmState *st = (NmState *)user;
    if (!st || !issue_id || !*issue_id) return;
    nm_navigate_to_issue(st, issue_id);
}

/* Fires from every picker dismiss path (Close, Esc, a cell click). The
 * WebView2 surface paints through a DirectComposition swap chain that
 * ignores Win32 sibling z-order, so the view is hidden while the picker
 * is up and shown again here (0.7.0's "picker invisible" fix). */
static void nm_on_picker_dismiss(void *user)
{
    NmState *st = (NmState *)user;
    if (st && st->wv2 && st->view == NEWS_VIEW_PAGES && st->shown)
        wv2_set_visible(st->wv2, TRUE);
    if (st) nm_status_issue(st);
}

/* "Older issues...": the whole archive is on FTP. The FTP tab opens at
 * the archive folder (the switch hides this module, which keeps its
 * issue for the way back). */
static void nm_on_picker_older(void *user)
{
    NmState *st = (NmState *)user;
    if (!st) return;
    suite_set_active_module(SUITE_ID_BTN_FTP);
    ftp_module_open_url(NM_FTP_ARCHIVE);
}

static int nm_back_issue_limit(void)
{
    wchar_t v[16];
    int n;
    suite_config_get_w(L"Newspaper", L"BackIssues", L"", v, 16);
    n = v[0] ? _wtoi(v) : NM_BACK_ISSUES_DEFAULT;
    if (n < 1) n = NM_BACK_ISSUES_DEFAULT;
    if (n > NM_BACK_ISSUES_MAX) n = NM_BACK_ISSUES_MAX;
    return n;
}

static void nm_on_back_issues(NmState *st)
{
    RECT well;
    HWND pk;
    if (!st || !st->index_loaded) return;
    if (st->view == NEWS_VIEW_ALT) nm_set_view(st, NEWS_VIEW_PAGES);
    if (!st->picker) {
        st->picker = picker_create(st->hwnd, st->svc);
        if (!st->picker) return;
        picker_set_on_pick   (st->picker, nm_on_picked_issue,   st);
        picker_set_on_dismiss(st->picker, nm_on_picker_dismiss, st);
        picker_set_on_older  (st->picker, nm_on_picker_older,   st);
    }
    picker_set_limit(st->picker, nm_back_issue_limit());
    pk = picker_hwnd(st->picker);
    if (pk) {
        nm_well_rect(st->hwnd, &well);
        MoveWindow(pk, well.left, well.top, well.right - well.left,
                   well.bottom - well.top, TRUE);
    }
    if (st->wv2) wv2_set_visible(st->wv2, FALSE);
    picker_show(st->picker);
    nm_status(st, "Back Issues: %d issues of The Teletext, newest first. "
                  "Click a cover to read it; Esc closes.",
              picker_issue_count(st->picker));
}

static void nm_info(NmState *st, const char *caption, const char *text)
{
    w31_info_t info;
    ZeroMemory(&info, sizeof(info));
    info.caption = caption;
    info.body    = text;
    info.buttons = W31INFO_OK;
    w31_info_dialog(GetAncestor(st->hwnd, GA_ROOT), &info);
}

static void nm_on_save_pdf(NmState *st)
{
    OPENFILENAMEW ofn;
    wchar_t       path[MAX_PATH];
    char          err[320];

    if (!st || !st->svc || !st->current_id[0]) return;

    _snwprintf(path, MAX_PATH, L"%S.pdf", st->current_id);
    path[MAX_PATH - 1] = L'\0';

    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = GetAncestor(st->hwnd, GA_ROOT);
    ofn.lpstrFilter = L"PDF Files (*.pdf)\0*.pdf\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile   = path;
    ofn.nMaxFile    = MAX_PATH;
    ofn.lpstrTitle  = L"Save PDF";
    ofn.lpstrDefExt = L"pdf";
    ofn.Flags       = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!W31_UNHOOKED(GetSaveFileNameW(&ofn))) return;

    EnableWindow(st->btn_save_pdf, FALSE);
    nm_status(st, "Saving %s.pdf...", st->current_id);
    if (news_save_pdf(st->svc, st->current_id, path)) {
        char p8[MAX_PATH * 3];
        if (!WideCharToMultiByte(CP_ACP, 0, path, -1, p8, sizeof(p8), NULL, NULL))
            lstrcpyA(p8, "the chosen file");
        nm_status(st, "Saved %s", p8);
    } else {
        _snprintf(err, sizeof(err), "The PDF could not be saved.\r\n\r\n%s",
                  news_last_error(st->svc));
        err[sizeof(err) - 1] = '\0';
        nm_status_issue(st);
        nm_info(st, "Save PDF", err);
    }
    EnableWindow(st->btn_save_pdf, TRUE);
}

static void nm_on_print(NmState *st)
{
    const NewspaperManifest *m;
    int view;
    if (!st || !st->svc || !st->current_id[0]) return;
    m = news_fetch_manifest(st->svc, st->current_id);
    if (!m) {
        nm_info(st, "Print", "The issue is still loading. Try again in a moment.");
        return;
    }
    /* print_run counts VIEWS (cover alone, then spreads, the even back
     * alone); BookReader's currentIndex() is the LEAF (page) index. */
    view = (st->current_leaf <= 0) ? 0 : (st->current_leaf + 1) / 2;
    if (print_run(GetAncestor(st->hwnd, GA_ROOT), st->svc, st->current_id, m, view))
        nm_status(st, "Sent %s to the printer.", st->current_id);
}

/* ------------------------------------------------------------------ */
/* The view.                                                           */
/* ------------------------------------------------------------------ */

static void nm_profile_folder(wchar_t *out, size_t cap)
{
    wchar_t ini[MAX_PATH], *slash;
    out[0] = 0;
    suite_config_file_w(ini, MAX_PATH);
    slash = wcsrchr(ini, L'\\');
    if (!ini[0] || !slash) return;
    *slash = 0;
    _snwprintf(out, cap - 1, L"%s\\WebView2", ini);
    out[cap - 1] = 0;
    suite_config_ensure_dir_w(out);
}

static void nm_start_view(NmState *st)
{
    wchar_t folder[MAX_PATH];
    int err = nm_probe_runtime();
    if (err) { nm_show_error(st, err); return; }
    nm_profile_folder(folder, MAX_PATH);
    /* LOCKED from birth: there is never an unlocked moment. */
    st->wv2 = wv2_create_locked(st->hwnd, folder[0] ? folder : NULL, NM_ORIGIN);
    if (!st->wv2) {
        /* The probe passed but the create failed: the runtime is not
         * usable (the synchronous answer when it is absent). */
        nm_show_error(st, NM_ERR_RUNTIME);
        return;
    }
    wv2_set_ready_cb  (st->wv2, nm_wv2_ready_cb,   st);
    wv2_set_nav_cb    (st->wv2, nm_wv2_nav_cb,     st);
    wv2_set_msg_cb    (st->wv2, nm_wv2_msg_cb,     st);
    wv2_set_blocked_cb(st->wv2, nm_wv2_blocked_cb, st);
    /* Also the guard for a lock that did not take: the host then never
     * becomes ready, and this says so. */
    SetTimer(st->hwnd, NM_WATCHDOG_TIMER_ID, NM_WATCHDOG_MS, NULL);
}

/* ------------------------------------------------------------------ */
/* WndProc.                                                            */
/* ------------------------------------------------------------------ */

static LRESULT CALLBACK NmProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    NmState *st;
    switch (msg) {
    case WM_CREATE: {
        HINSTANCE hInst = ((LPCREATESTRUCTA)lp)->hInstance;
        char flag[8];
        st = (NmState *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*st));
        if (!st) return -1;
        st->hwnd = hwnd;
        st->current_leaf = -1;
        st->shown = TRUE;
        st->view = NEWS_VIEW_PAGES;
        SetWindowLongPtrA(hwnd, GWLP_USERDATA, (LONG_PTR)st);

        st->svc = news_create(NULL);

        /* Stock push buttons and statics: the w31 hook makes them the
         * Windows 3.1 button and the bold label on the face. */
        st->btn_back_issues = CreateWindowA("BUTTON", "&Back Issues...",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            0, 0, NM_BTN_W, NM_BTN_H, hwnd,
            (HMENU)(INT_PTR)IDC_NM_BACK_ISSUES, hInst, NULL);
        st->btn_save_pdf = CreateWindowA("BUTTON", "&Save PDF...",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            0, 0, NM_BTN_W, NM_BTN_H, hwnd,
            (HMENU)(INT_PTR)IDC_NM_SAVE_PDF, hInst, NULL);
        st->btn_print = CreateWindowA("BUTTON", "&Print...",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            0, 0, NM_BTN_W, NM_BTN_H, hwnd,
            (HMENU)(INT_PTR)IDC_NM_PRINT, hInst, NULL);
        /* The seam (newspaper_view.h): made now, hidden and disabled, so
         * the strip's ids and layout do not move when a provider comes. */
        st->btn_alt = CreateWindowA("BUTTON", "",
            WS_CHILD | WS_TABSTOP | WS_DISABLED | BS_PUSHBUTTON,
            0, 0, NM_BTN_W, NM_BTN_H, hwnd,
            (HMENU)(INT_PTR)IDC_NM_VIEW_ALT, hInst, NULL);
        st->lbl_page = CreateWindowA("STATIC", "",
            WS_CHILD | WS_VISIBLE | SS_RIGHT | SS_NOPREFIX,
            0, 0, NM_PAGE_W, NM_ROW_H - 8, hwnd,
            (HMENU)(INT_PTR)IDC_NM_PAGE, hInst, NULL);
        st->lbl_msg = CreateWindowA("STATIC", "",
            WS_CHILD | SS_LEFT | SS_NOPREFIX,
            0, 0, 100, 100, hwnd,
            (HMENU)(INT_PTR)IDC_NM_MSG, hInst, NULL);

        flag[0] = 0;
        GetEnvironmentVariableA("NAV_NEWS_SELFTEST", flag, sizeof flag);
        if (flag[0] == '1') {
            st->selftest = TRUE;
            st->lbl_selftest = CreateWindowA("STATIC", "SELFTEST pending",
                WS_CHILD | SS_LEFT | SS_NOPREFIX, 0, 0, 10, 10, hwnd,
                (HMENU)(INT_PTR)IDC_NM_SELFTEST, hInst, NULL);
        }

        EnableWindow(st->btn_back_issues, FALSE);
        EnableWindow(st->btn_save_pdf,    FALSE);
        EnableWindow(st->btn_print,       FALSE);

        nm_status(st, "Opening The Teletext...");
        nm_start_view(st);
        if (st->svc && !st->err)
            st->index_thread = CreateThread(NULL, 0, nm_index_worker,
                                            (LPVOID)hwnd, 0, NULL);
        nm_update_alt(st);
        nm_layout(hwnd);
        return 0;
    }

    case WM_SIZE:
        nm_layout(hwnd);
        return 0;

    case WM_ERASEBKGND: {
        HDC  hdc = (HDC)wp;
        RECT rc;
        HBRUSH br = CreateSolidBrush(W31_FACE);
        GetClientRect(hwnd, &rc);
        FillRect(hdc, &rc, br);
        DeleteObject(br);
        return 1;
    }

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC  hdc;
        RECT well;
        st = nm_get(hwnd);
        hdc = BeginPaint(hwnd, &ps);
        if (st) {
            nm_well_rect(hwnd, &well);
            InflateRect(&well, NM_WELL, NM_WELL);
            if (st->err) {
                /* The message sits on the white document, as a period
                 * viewer with nothing to show would leave it. */
                HBRUSH wb = CreateSolidBrush(W31_WINDOW);
                RECT in = well;
                InflateRect(&in, -NM_WELL, -NM_WELL);
                FillRect(hdc, &in, wb);
                DeleteObject(wb);
            }
            w31_sunken2(hdc, &well);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_CTLCOLORSTATIC:
        st = nm_get(hwnd);
        if (st && (HWND)lp == st->lbl_msg) {
            SetTextColor((HDC)wp, W31_TEXT);
            SetBkColor((HDC)wp, W31_WINDOW);
            return (LRESULT)GetStockObject(WHITE_BRUSH);
        }
        return (LRESULT)w31_ctlcolor(msg, (HDC)wp, (HWND)lp);
    case WM_CTLCOLORBTN:
        return (LRESULT)w31_ctlcolor(msg, (HDC)wp, (HWND)lp);

    case WM_COMMAND: {
        int id   = LOWORD(wp);
        int code = HIWORD(wp);
        st = nm_get(hwnd);
        if (st && code == BN_CLICKED) {
            switch (id) {
            case IDC_NM_BACK_ISSUES: nm_on_back_issues(st); break;
            case IDC_NM_SAVE_PDF:    nm_on_save_pdf  (st); break;
            case IDC_NM_PRINT:       nm_on_print     (st); break;
            case IDC_NM_VIEW_ALT:
                nm_set_view(st, st->view == NEWS_VIEW_ALT ? NEWS_VIEW_PAGES : NEWS_VIEW_ALT);
                break;
            }
        }
        return 0;
    }

    case WM_USER_NEWS_INDEX_READY:
        st = nm_get(hwnd);
        if (!st || st->err) return 0;
        st->index_loaded = TRUE;
        EnableWindow(st->btn_back_issues, news_issue_count(st->svc) > 0);
        if (st->wv2_ready) nm_navigate_to_latest(st);
        nm_update_alt(st);
        return 0;

    case WM_USER_NEWS_INDEX_FAIL:
        st = nm_get(hwnd);
        if (!st || st->err) return 0;
        st->index_failed = TRUE;
        if (st->wv2_ready) nm_navigate_to_front(st);
        nm_status(st, "The list of issues could not be read (%s). "
                      "Showing the newest edition.", news_last_error(st->svc));
        return 0;

    case WM_USER_NEWS_MANIFEST:
        st = nm_get(hwnd);
        if (st && !st->err) {
            st->manifest_ready = TRUE;
            EnableWindow(st->btn_save_pdf, TRUE);
            EnableWindow(st->btn_print,    TRUE);
            if (st->selftest && st->st_step == 0)
                SetTimer(hwnd, NM_SELFTEST_TIMER_ID, 1500, NULL);
        }
        return 0;

    case WM_TIMER:
        st = nm_get(hwnd);
        if (!st) return 0;
        if (wp == NM_INDICATOR_TIMER_ID) {
            if (st->wv2 && wv2_ready(st->wv2) && st->shown && st->view == NEWS_VIEW_PAGES) {
                /* Also, once per loaded issue (operator, 2026-11-21): the
                 * page spans the view top to bottom. BookReader's 2-up
                 * default "auto" fits the smaller of width and height,
                 * reckoned for a two-page spread even on the lone cover,
                 * which left the page small; "height" fits the height. A
                 * reader's own zoom (Ctrl+wheel, pinch) sets "none", and
                 * the per-instance flag keeps us from undoing it. */
                wv2_eval_js(st->wv2,
                    L"(function(){try{var b=window.MGT_BR;"
                    L"if(!b||!b.book||typeof b.currentIndex!=='function')return '0,0';"
                    L"if(!b.__navFit&&b._modes){"
                    L"var m=b._modes.mode2Up&&b._modes.mode2Up.mode2UpLit,"
                    L"o=b._modes.mode1Up&&b._modes.mode1Up.mode1UpLit;"
                    L"if(b.mode==2&&m){b.__navFit=1;m.autoFit='height';}"
                    /* 1-up (a one-page edition): BookReader's default is the
                     * width fit capped at 1; scale to the height instead, as
                     * its own 2-up height fit reckons it. */
                    L"else if(b.mode==1&&o&&o.coordSpace&&o.clientHeight>0){"
                    L"var p=b.book.getPage(b.currentIndex());"
                    /* the 1-up nav bar overlays the scroll area */
                    L"var f=b.refs&&b.refs.$BRfooter&&b.refs.$BRfooter.outerHeight?"
                    L"b.refs.$BRfooter.outerHeight():0;"
                    L"var s=o.coordSpace.renderedPixelsToWorldUnits(o.clientHeight-(f>0&&f<o.clientHeight/2?f:0))"
                    L"/(p.heightInches+o.SPACING_IN);"
                    L"if(s>0){b.__navFit=1;o.scale=s;o.requestUpdate();}}}"
                    L"return (b.currentIndex()+1)+','+b.book.getNumLeafs();"
                    L"}catch(e){return '0,0';}})()",
                    nm_indicator_result_cb, st);
            }
        } else if (wp == NM_WATCHDOG_TIMER_ID) {
            KillTimer(hwnd, NM_WATCHDOG_TIMER_ID);
            if (!st->wv2_ready && !st->err) nm_show_error(st, NM_ERR_START);
        } else if (wp == NM_SELFTEST_TIMER_ID) {
            nm_selftest_step(st);
        }
        return 0;

    case WM_DESTROY:
        st = nm_get(hwnd);
        if (st) {
            KillTimer(hwnd, NM_INDICATOR_TIMER_ID);
            KillTimer(hwnd, NM_WATCHDOG_TIMER_ID);
            KillTimer(hwnd, NM_SELFTEST_TIMER_ID);
            if (st->alt_hwnd) {
                if (g_alt && g_alt->destroy) g_alt->destroy(st->alt_hwnd);
                st->alt_hwnd = NULL;
            }
            if (st->picker) picker_destroy(st->picker);
            if (st->index_thread) {
                WaitForSingleObject(st->index_thread, 2000);
                CloseHandle(st->index_thread);
            }
            if (st->wv2) wv2_destroy(st->wv2);
            if (st->svc) news_destroy(st->svc);
            HeapFree(GetProcessHeap(), 0, st);
            SetWindowLongPtrA(hwnd, GWLP_USERDATA, 0);
        }
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static void nm_register_class_once(void)
{
    static LONG done = 0;
    WNDCLASSEXA wc;
    if (InterlockedCompareExchange(&done, 1, 0) != 0) return;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = NmProc;
    wc.hInstance     = (HINSTANCE)GetModuleHandleA(NULL);
    wc.hCursor       = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    wc.hbrBackground = NULL;          /* WM_ERASEBKGND paints the face */
    wc.lpszClassName = NM_CLASS;
    RegisterClassExA(&wc);
}

/* ------------------------------------------------------------------ */
/* The shell's module interface (suite_shell.c g_modules, desktop_only) */
/* ------------------------------------------------------------------ */
/* ARPANET's pattern (arpamail_module_activate / _deactivate): the view
 * is made on the first activation and only hidden when another module
 * is chosen, so the issue, the page and the picker are as they were on
 * the way back. It is a child of the content panel and goes with the
 * main window. */

static HWND g_nm_panel = NULL;

static HWND nm_create_panel(HWND parent)
{
    RECT rc = {0, 0, 100, 100};
    nm_register_class_once();
    if (parent) GetClientRect(parent, &rc);
    /* No WS_EX_CONTROLPARENT: under the shell's content panel (not a
     * control parent) it hangs IsDialogMessage in an endless focus walk
     * (the Archie trap of 2026-07-24, seen again in N1 on Back Issues). */
    return CreateWindowExA(0, NM_CLASS, "",
        WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN,
        0, 0, rc.right - rc.left, rc.bottom - rc.top,
        parent, NULL, GetModuleHandleA(NULL), NULL);
}

static BOOL nm_picker_up(NmState *st)
{
    return st && st->picker && picker_hwnd(st->picker) &&
           IsWindowVisible(picker_hwnd(st->picker));
}

void newspaper_module_activate(HWND content)
{
    RECT rc;
    NmState *st;
    if (!g_nm_panel) {
        /* First open: only now is anything made (the runtime probe, the
         * locked view, the index fetch). */
        g_nm_panel = nm_create_panel(content);
        if (!g_nm_panel) return;
    }
    st = nm_get(g_nm_panel);
    if (st) st->shown = TRUE;
    GetClientRect(content, &rc);
    MoveWindow(g_nm_panel, 0, 0, rc.right - rc.left, rc.bottom - rc.top, TRUE);
    ShowWindow(g_nm_panel, SW_SHOW);
    if (!st) return;
    if (st->err) {
        nm_status(st, "The Newspaper cannot open. See the message in the window.");
    } else if (nm_picker_up(st)) {
        nm_status(st, "Back Issues: %d issues of The Teletext, newest first. "
                      "Click a cover to read it; Esc closes.",
                  picker_issue_count(st->picker));
    } else {
        nm_status_issue(st);
        if (st->wv2 && st->view == NEWS_VIEW_PAGES) wv2_set_visible(st->wv2, TRUE);
    }
}

void newspaper_module_deactivate(HWND content)
{
    NmState *st;
    (void)content;
    if (!g_nm_panel) return;
    st = nm_get(g_nm_panel);
    if (st) {
        st->shown = FALSE;
        /* The DirectComposition surface does not follow a hidden parent
         * reliably: the controller is hidden too (and Chromium throttles
         * a hidden view). */
        if (st->wv2) wv2_set_visible(st->wv2, FALSE);
    }
    ShowWindow(g_nm_panel, SW_HIDE);
}

void newspaper_module_resize(HWND content, int w, int h)
{
    (void)content;
    if (g_nm_panel) MoveWindow(g_nm_panel, 0, 0, w, h, TRUE);
}

BOOL newspaper_module_on_command(HWND content, WPARAM wParam, LPARAM lParam)
{
    (void)content; (void)wParam; (void)lParam;
    return FALSE;                     /* the strip's buttons are the panel's */
}

BOOL newspaper_module_has_unsaved(void) { return FALSE; }
