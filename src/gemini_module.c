/*
 * gemini_module.c - the Gemini tab (Navigator 2.1).
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 *
 * Built: docs/2026-11-30_NAVIGATOR_21_GEMINI_SECURE_PHASE2.md (behaviour,
 * decisions s1). Restyled: docs/2026-11-30_NAVIGATOR_21_GEMINI_RESTYLE.md.
 *
 * THE LOOK. The Gemini tab is a DELIBERATE modern exception to Navigator's
 * Windows 3.1 skin (Gemini is a 2019 protocol; publisher's decision): its
 * own flat lavender toolbar (NavGemBar) with flat icon buttons (Back,
 * Forward, Stop, Home, Sites, Go to..., Info), a rounded Address field, a
 * violet Go and a busy ring; the modern page (gemini_view.c); its own slim
 * scroll bars drawn in the view; modern popups and dialogs (gemini_ui.c).
 * It shares no drawing code with the Win 3.1 tabs and changes none of
 * theirs. Since 2026-11-30 (docs/2026-11-30_NAVIGATOR_21_GEMINI_DIALOGS.md)
 * Go to..., the 10/11 prompt and Save As are the tab's own modern dialogs
 * too (gm_prompt, gm_save_dialog); the shared Gopher prompt and the common
 * Save As other tabs use are no longer called from here.
 *
 * BEHAVIOUR (unchanged by the restyle).
 *   - Nothing connects by itself: the tab opens on an empty pane (a click
 *     there goes Home), and a Sites pick only fills the Address field.
 *   - One fetch at a time on a worker thread (suite_tls + the TOFU policy,
 *     gemini_client.c); Stop (or Esc) raises the cancel flag.
 *   - Back and Forward FETCH the page again and show what the server sends
 *     now, at the place the reader left it (2026-12-06, operator,
 *     docs/2026-12-06_Navigator_NoCache_Fresh_Fetch.md; until then they
 *     showed the parsed page the history holds). The move is made when the
 *     answer is here: on a failure or Stop the page on show stays.
 *   - Links: gemini:// here; gopher:// to Gopher+; http:// to Retro Web;
 *     https:// shows "Teletext Navigator cannot open secure web pages yet."
 *     and never starts the system browser; anything else says it cannot.
 *   - 1x prompt (11 masked, the answer never shown in the address); 2x text
 *     shown, other types to Save As; 3x followed (5 at most); 4x/5x/6x a
 *     short page; certificate refusals in a box with OK only.
 */
#include "suite_shell.h"
#include "suite_res.h"
#include "suite_clipboard.h"
#include "suite_config.h"
#include "suite_sites.h"
#include "gopher_module.h"
#include "gemini_client.h"
#include "gemini_view.h"
#include "gemini_style.h"
#include "gemini_ui.h"
#include "gemini_ident.h"

#include <windowsx.h>
#include <commdlg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void web_navigate_from_cdf(const char *href);   /* web_module.c */

#define GEMINI_HOME_URL   "gemini://gemini.teletext.ca/"
#define GEMINI_VIEW_CLASS "NavGeminiView"
#define GEMINI_BAR_CLASS  "NavGemBar"

#define IDC_GEM_BACK    4501
#define IDC_GEM_FWD     4502
#define IDC_GEM_HOME    4503
#define IDC_GEM_SITES   4504
#define IDC_GEM_GOTO    4505
#define IDC_GEM_INFO    4506
#define IDC_GEM_STOP    4507
#define IDC_GEM_GO      4508
#define IDC_GEM_ADDR    4509
#define IDC_GEM_VIEW    4510
#define IDC_GEM_IDENT   4511            /* 2026-11-30: the identity button   */
#define IDC_CARD_USE    4601            /* the 6x card                       */
#define IDC_CARD_NEW    4602
#define IDC_CARD_NOTNOW 4603
#define GEMINI_CARD_CLASS "NavGemIdCard"
#define CARD_W      600
#define CARD_H      250

#define WM_GEM_DONE     (WM_APP + 0x4E1)
#define HIST_MAX        64
#define LINE_STEP       26

/* The bar (px). */
#define BAR_H       64
#define TB_W        58
#define TB_H        52
#define PILL_H      36
#define GO_W        64
#define SPIN_R      11
#define TIMER_SPIN  0x4E2
/* The view's slim scroll bars. */
#define SB_W        12          /* the strip a bar lives in            */
#define SB_THUMB    7           /* the thumb's width (9 under the pointer) */
#define SB_MIN      36          /* shortest thumb                       */

#define MSG_HTTPS "Teletext Navigator cannot open secure web pages yet."

/* ------------------------------------------------------------------ */
/* State.                                                              */
/* ------------------------------------------------------------------ */

typedef struct {
    char        url[GEMINI_URL_MAX + 1];
    gemini_response resp;      /* the answer (body kept)              */
    gemtext_doc doc;           /* parsed                              */
    int         sx, sy;        /* where it was scrolled               */
    int         cur_link;
    int         sensitive;     /* reached with an 11 answer: the query is
                                  never shown (Address field, Page Info) */
    int         card_off;      /* a 6x page: the card was put away (Not now) */
} gem_page;

typedef struct {
    char            url[GEMINI_URL_MAX + 1];
    int             push;      /* 1 a new history entry, 0 replace the page on
                                  show, PUSH_SLOT(i) Back / Forward to entry i */
    int             sensitive; /* the query is an 11 (sensitive) answer */
    volatile LONG   cancel;
    LONG            gen;
    gemini_response resp;
    int             ok;
} gem_job;

static HWND g_content, g_bar, g_view, g_addr;
static HWND g_btn_back, g_btn_fwd, g_btn_home, g_btn_sites, g_btn_goto, g_btn_info, g_btn_stop, g_btn_go;
static HWND g_btn_ident, g_card, g_card_use, g_card_new, g_card_notnow;
static int  g_ident_on;               /* an identity covers the page on show */
static char g_scope_note[GEMINI_URL_MAX + 120];   /* said once, after the re-send */
static char g_ident_on_name[GEMINI_IDENT_NAME_MAX * 4 + 1];
static BOOL g_created;
static WNDPROC g_addr_orig, g_btn_orig;
static RECT g_pill;                  /* the Address field's rounded frame (bar coords) */
static int  g_busy, g_spin_angle;

static gem_page *g_hist[HIST_MAX];
static int g_hist_n, g_hist_pos = -1;
static gemini_view g_gv;
static int g_sx, g_sy;               /* scroll of the page on show            */
static gem_job *g_job;               /* the fetch in flight, or NULL          */
static LONG g_gen;
static int g_dragging, g_drag_moved;
static POINT g_down;
static int g_sb_drag;                /* 0, 1 vertical, 2 horizontal           */
static int g_sb_grab;                /* the pointer's offset in the thumb     */
static int g_sb_hot;                 /* the bar under the pointer, 0 none     */

static gem_page *cur_page(void) { return (g_hist_pos >= 0 && g_hist_pos < g_hist_n) ? g_hist[g_hist_pos] : NULL; }

static void status(const char *s) { suite_set_status(s); }

/* What the Address field shows for a URL: the URL, or, when its query is
 * the answer to a sensitive (11) prompt, the URL without the query. */
static void show_address(const char *url, int sensitive)
{
    char b[GEMINI_URL_MAX + 1];
    lstrcpynA(b, url, sizeof b);
    if (sensitive) { char *q = strchr(b, '?'); if (q) *q = 0; }
    SetWindowTextA(g_addr, b);
}

/* ------------------------------------------------------------------ */
/* Pages and history.                                                  */
/* ------------------------------------------------------------------ */

static void page_free(gem_page *p)
{
    if (!p) return;
    gemtext_free(&p->doc);
    gemini_response_free(&p->resp);
    free(p);
}

static void card_update(void);
static void card_place(void);

/* The identity button's state: does an identity cover the page on show? */
static void ident_refresh(void)
{
    gem_page *p = cur_page();
    gemini_url u;
    gemini_identity g;
    int on = 0;
    g_ident_on_name[0] = 0;
    if (p && gemini_url_parse(p->url, &u) && !strcmp(u.scheme, "gemini") &&
        gemini_ident_for(u.host, u.port ? u.port : GEMINI_DEFAULT_PORT, u.path[0] ? u.path : "/", &g, NULL, 0)) {
        on = 1;
        lstrcpynA(g_ident_on_name, g.name, sizeof g_ident_on_name);
    }
    g_ident_on = on;
    if (g_btn_ident) InvalidateRect(g_btn_ident, NULL, FALSE);
}

static void update_buttons(void)
{
    gem_page *p = cur_page();
    EnableWindow(g_btn_back, g_hist_pos > 0);
    EnableWindow(g_btn_fwd, g_hist_pos >= 0 && g_hist_pos < g_hist_n - 1);
    EnableWindow(g_btn_stop, g_job != NULL);
    EnableWindow(g_btn_info, p != NULL);
    ident_refresh();
    card_update();
}

/* The view's client size less the scroll bars' strips, and which show. */
static void view_metrics(int *cw, int *ch, int *vbar, int *hbar)
{
    RECT rc;
    GetClientRect(g_view, &rc);
    *vbar = g_gv.doc && g_gv.doc_h > rc.bottom;
    *hbar = g_gv.doc && g_gv.doc_w > rc.right;
    *cw = rc.right;
    *ch = rc.bottom;
}

static void clamp_scroll(void)
{
    int cw, ch, vb, hb;
    if (!g_view) return;
    view_metrics(&cw, &ch, &vb, &hb);
    if (g_sy > g_gv.doc_h - ch) g_sy = g_gv.doc_h - ch;
    if (g_sy < 0) g_sy = 0;
    if (g_sx > g_gv.doc_w - cw) g_sx = g_gv.doc_w - cw;
    if (g_sx < 0) g_sx = 0;
}

/* Lay the page on show out again at the view's width. */
static void relayout(void)
{
    gem_page *p = cur_page();
    RECT rc;
    HDC dc;
    if (!g_view) return;
    GetClientRect(g_view, &rc);
    dc = GetDC(g_view);
    if (p) gv_layout(&g_gv, dc, &p->doc, rc.right > 200 ? rc.right : 200);
    else { g_gv.doc = NULL; g_gv.nrows = 0; g_gv.nblocks = 0; g_gv.doc_h = g_gv.doc_w = 0; }
    ReleaseDC(g_view, dc);
    clamp_scroll();
    InvalidateRect(g_view, NULL, FALSE);
}

static void show_page(int pos)
{
    gem_page *old = cur_page(), *p;
    if (old) { old->sx = g_sx; old->sy = g_sy; old->cur_link = g_gv.cur_link; }
    g_hist_pos = pos;
    p = cur_page();
    g_gv.sel_a.line = g_gv.sel_b.line = 0;
    g_gv.sel_a.pos = g_gv.sel_b.pos = 0;
    g_gv.hover_link = g_gv.press_link = -1;
    g_gv.cur_link = p ? p->cur_link : -1;
    g_sx = p ? p->sx : 0;
    g_sy = p ? p->sy : 0;
    if (p) show_address(p->url, p->sensitive);
    relayout();
    update_buttons();
}

#define PUSH_SLOT(i) (2 + (i))

static void push_page(gem_page *p, int push)
{
    int i;
    gem_page *old = cur_page();
    if (push >= 2) {                                /* Back / Forward: the entry's new page */
        i = push - 2;
        if (i < g_hist_n && i != g_hist_pos) {
            const gem_page *was = g_hist[i];
            p->sx = was->sx; p->sy = was->sy; p->cur_link = was->cur_link;
            if (p->cur_link >= p->doc.n || (p->cur_link >= 0 && p->doc.lines[p->cur_link].kind != GT_LINK)) p->cur_link = -1;
            page_free(g_hist[i]);
            g_hist[i] = p;
            show_page(i);
            return;
        }
        push = 1;
    }
    if (old) { old->sx = g_sx; old->sy = g_sy; old->cur_link = g_gv.cur_link; }
    if (!push && g_hist_pos >= 0) {                 /* replace the page on show */
        page_free(g_hist[g_hist_pos]);
        g_hist[g_hist_pos] = p;
        show_page(g_hist_pos);
        return;
    }
    for (i = g_hist_pos + 1; i < g_hist_n; i++) page_free(g_hist[i]);   /* drop the forward arm */
    g_hist_n = g_hist_pos + 1;
    if (g_hist_n == HIST_MAX) {                     /* forget the oldest */
        page_free(g_hist[0]);
        memmove(g_hist, g_hist + 1, (HIST_MAX - 1) * sizeof g_hist[0]);
        g_hist_n--;
    }
    g_hist[g_hist_n++] = p;
    p->sx = p->sy = 0;
    p->cur_link = -1;
    g_hist_pos = -1;                                /* nothing to save into */
    show_page(g_hist_n - 1);
}

/* A short generated Gemtext page (a server's failure answer). */
static gem_page *page_from_text(const char *url, const gemini_response *r, const char *gmi)
{
    gem_page *p = (gem_page *)calloc(1, sizeof *p);
    if (!p) return NULL;
    lstrcpynA(p->url, url, sizeof p->url);
    p->resp = *r;
    p->resp.body = NULL; p->resp.body_len = 0;
    gemtext_parse(gmi, strlen(gmi), "utf-8", 0, &p->doc);
    return p;
}

/* ------------------------------------------------------------------ */
/* Navigation.                                                         */
/* ------------------------------------------------------------------ */

static DWORD WINAPI fetch_thread(LPVOID arg)
{
    gem_job *j = (gem_job *)arg;
    j->ok = gemini_fetch(j->url, &j->cancel, &j->resp);
    if (g_view) PostMessageA(g_view, WM_GEM_DONE, (WPARAM)j->gen, (LPARAM)j);
    else { gemini_response_free(&j->resp); free(j); }
    return 0;
}

static void spin_rect(RECT *r)
{
    RECT b;
    GetClientRect(g_bar, &b);
    SetRect(r, b.right - 16 - 2 * SPIN_R - 6, 0, b.right, BAR_H);
}

static void set_busy(int busy)
{
    RECT r;
    g_busy = busy;
    if (g_bar) {
        if (busy) SetTimer(g_bar, TIMER_SPIN, 40, NULL);
        else KillTimer(g_bar, TIMER_SPIN);
        spin_rect(&r);
        InvalidateRect(g_bar, &r, FALSE);
    }
    update_buttons();
}

static void gem_stop(void)
{
    if (!g_job) return;
    InterlockedExchange(&g_job->cancel, 1);
    status("Stopping...");
}

static void start_fetch_ex(const char *url, int push, int sensitive)
{
    gem_job *j;
    HANDLE th;
    char s[GEMINI_URL_MAX + 64];
    gemini_url u;
    if (g_job) InterlockedExchange(&g_job->cancel, 1);   /* the newer request wins */
    j = (gem_job *)calloc(1, sizeof *j);
    if (!j) return;
    lstrcpynA(j->url, url, sizeof j->url);
    j->push = push;
    j->sensitive = sensitive;
    j->gen = InterlockedIncrement(&g_gen);
    g_job = j;
    show_address(url, sensitive);
    if (gemini_url_parse(url, &u)) _snprintf(s, sizeof s, "Connecting to %s...", u.host);
    else lstrcpynA(s, "Connecting...", sizeof s);
    s[sizeof s - 1] = 0;
    status(s);
    set_busy(1);
    th = CreateThread(NULL, 0, fetch_thread, j, 0, NULL);
    if (th) CloseHandle(th);
    else { g_job = NULL; free(j); set_busy(0); status("Could not start the connection."); }
}

static void start_fetch(const char *url, int push) { start_fetch_ex(url, push, 0); }

static void info_box(const char *caption, const char *body)
{
    gm_message(g_content, caption ? caption : SUITE_APP_TITLE, body, 480, 0);
}

/* Open an address of any scheme: the link and Address-field rule (P-4).
 * typed: it came from the Address field or Go to..., so it is absolute
 * (a bare "host/path" gets gemini://); otherwise it is a link on the page
 * on show and resolves against that page's address. */
static void open_address(const char *addr, int push, int typed)
{
    char abs[GEMINI_URL_MAX * 2 + 1];
    char buf[GEMINI_URL_MAX * 2 + 1];
    gem_page *p = cur_page();
    const char *a = addr;
    while (*a == ' ' || *a == '\t') a++;
    if (!*a) return;
    if (typed) {
        gemini_url probe;
        if (!gemini_url_parse(a, &probe)) {        /* no scheme: gemini:// */
            _snprintf(buf, sizeof buf, "gemini://%s", a);
            buf[sizeof buf - 1] = 0;
            a = buf;
        }
    }
    if (!gemini_url_resolve((p && !typed) ? p->url : GEMINI_HOME_URL, a, abs, sizeof abs)) {
        status("That is not a valid address.");
        return;
    }
    if (!_strnicmp(abs, "gemini://", 9)) { start_fetch(abs, push); return; }
    if (!_strnicmp(abs, "gopher://", 9)) {
        suite_set_active_module(SUITE_ID_BTN_GOPHER);
        gopher_module_open_url(abs);
        return;
    }
    if (!_strnicmp(abs, "http://", 7)) {
        suite_set_active_module(SUITE_ID_BTN_WEB);
        web_navigate_from_cdf(abs);
        return;
    }
    if (!_strnicmp(abs, "https://", 8)) {
        status(MSG_HTTPS);
        info_box(NULL, MSG_HTTPS);
        return;
    }
    {
        char m[300], sch[32];
        const char *c = strchr(abs, ':');
        int n = c ? (int)(c - abs) : 0;
        if (n > 30) n = 30;
        memcpy(sch, abs, n); sch[n] = 0;
        _snprintf(m, sizeof m, "Teletext Navigator cannot open %s: links.", sch[0] ? sch : "these");
        m[sizeof m - 1] = 0;
        status(m);
    }
}

static void gem_home(void) { open_address(GEMINI_HOME_URL, 1, 1); }

static void gem_go(void)
{
    char a[GEMINI_URL_MAX * 2 + 1];
    GetWindowTextA(g_addr, a, sizeof a);
    open_address(a, 1, 1);
}

/* Back, Forward: the entry's address, asked again (2026-12-06). */
static void gem_hist_go(int i)
{
    if (i >= 0 && i < g_hist_n && g_hist_pos >= 0) start_fetch_ex(g_hist[i]->url, PUSH_SLOT(i), g_hist[i]->sensitive);
}
static void gem_back(void) { gem_hist_go(g_hist_pos - 1); }
static void gem_fwd(void)  { gem_hist_go(g_hist_pos + 1); }

/* Save a non-text body (a PDF, a picture, a binary): the tab's own Save
 * As (gemini_ui.c), in the Downloads folder, the name from the URL's last
 * segment; the body is written byte for byte, as before. */
static void save_body(const gemini_response *r)
{
    wchar_t path[MAX_PATH], dir[MAX_PATH], name_w[MAX_PATH];
    const char *slash = strrchr(r->url, '/');
    char name[MAX_PATH];
    HANDLE fh;
    DWORD wr = 0;
    lstrcpynA(name, (slash && slash[1]) ? slash + 1 : "download", sizeof name);
    { char *q = strchr(name, '?'); if (q) *q = 0; }
    MultiByteToWideChar(CP_UTF8, 0, name, -1, name_w, MAX_PATH);
    suite_config_downloads_dir_w(dir, MAX_PATH);
    suite_config_ensure_dir_w(dir);
    if (!gm_save_dialog(g_content, name_w, dir, path, MAX_PATH)) { status("Save cancelled."); return; }
    fh = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (fh == INVALID_HANDLE_VALUE) { status("The file could not be written."); return; }
    WriteFile(fh, r->body, (DWORD)r->body_len, &wr, NULL);
    CloseHandle(fh);
    {
        char m[160];
        _snprintf(m, sizeof m, "Saved %lu bytes.", (unsigned long)wr);
        m[sizeof m - 1] = 0;
        status(m);
    }
}

static const char *trust_note(const gemini_tofu_info *t)
{
    switch (t->outcome) {
    case TOFU_FIRST:    return " (certificate recorded)";
    case TOFU_REPINNED: return " (the site's certificate had expired; its new one is recorded)";
    default:            return "";
    }
}

static void refused_box(const gemini_response *r, const char *host)
{
    char body[1400], date[32] = "";
    const gemini_tofu_info *t = &r->tofu;
    if (t->pinned_since[0] && strcmp(t->pinned_since, "built in") != 0) lstrcpynA(date, t->pinned_since, 11);
    switch (t->outcome) {
    case TOFU_REFUSE_CHANGED:
        if (date[0])
            _snprintf(body, sizeof body,
                "The site %s presented a different certificate from the one Teletext Navigator recorded on %s.\n\n"
                "This can happen when a site renews its certificate, but it can also mean someone is intercepting the connection. "
                "The page was not opened.", host, date);
        else
            _snprintf(body, sizeof body,
                "The site %s presented a different certificate from the one built into Teletext Navigator.\n\n"
                "This can happen when a site renews its certificate, but it can also mean someone is intercepting the connection. "
                "The page was not opened.", host);
        break;
    case TOFU_REFUSE_NAME:
        _snprintf(body, sizeof body, "The certificate presented by %s is not valid for this site.\n\nThe page was not opened.", host);
        break;
    case TOFU_REFUSE_EXPIRED:
        _snprintf(body, sizeof body, "The certificate presented by %s has expired.\n\nThe page was not opened.", host);
        break;
    case TOFU_REFUSE_NOTYET:
        _snprintf(body, sizeof body, "The certificate presented by %s is not yet valid.\n\nThe page was not opened.", host);
        break;
    default:
        _snprintf(body, sizeof body, "%s", r->err);
    }
    body[sizeof body - 1] = 0;
    info_box(NULL, body);
}

static void on_done(gem_job *j)
{
    gemini_response *r = &j->resp;
    gemini_url u;
    char s[GEMINI_URL_MAX + 200];
    const char *host = gemini_url_parse(r->url[0] ? r->url : j->url, &u) ? u.host : "the server";
    int push = j->push;

    if (!j->ok && r->ident_needs_tls12) {
        /* Ask once per capsule (the publisher's rule): identities go over
         * TLS 1.3 only; this capsule speaks only TLS 1.2. */
        char body[1400];
        const char *ih = r->ident_host[0] ? r->ident_host : host;
        _snprintf(body, sizeof body,
            "%s speaks only TLS 1.2.\n\n"
            "Teletext Navigator sends identities over TLS 1.3 only. Over TLS 1.2 the identity's certificate, "
            "with its name, crosses the network unencrypted, so anyone watching the connection can read it.\n\n"
            "Send the identity \"%s\" to %s anyway? You will not be asked again for this site.",
            ih, r->ident_name, ih);
        body[sizeof body - 1] = 0;
        status("The identity was not sent: this site speaks only TLS 1.2.");
        if (gm_message_ex(g_content, "Send Identity over TLS 1.2?", body, 520, "Send anyway", "Don't send") == IDOK) {
            gemini_ident_tls12_allow(ih, r->ident_port);
            gemini_response_free(r);
            start_fetch_ex(j->url, push, j->sensitive);
            return;
        }
        status("The identity was not sent.");
        gemini_response_free(r);
        { gem_page *p = cur_page(); if (p) show_address(p->url, p->sensitive); else show_address(j->url, j->sensitive); }
        return;
    }
    if (!j->ok) {
        if (GEMINI_TOFU_REFUSED(r->tofu.outcome)) {
            _snprintf(s, sizeof s, "Secure connection to %s refused: %s", host,
                      r->tofu.outcome == TOFU_REFUSE_CHANGED ? "its certificate has changed." :
                      r->tofu.outcome == TOFU_REFUSE_NAME ? "its certificate is for another site." :
                      r->tofu.outcome == TOFU_REFUSE_EXPIRED ? "its certificate has expired." :
                      "its certificate is not yet valid.");
            s[sizeof s - 1] = 0;
            status(s);
            refused_box(r, host);
        } else if (r->ident_withheld && r->err[0]) {
            status(r->err);
            info_box("Identity Not Sent", r->err);
        } else {
            status(r->err[0] ? r->err : "The connection failed.");
        }
        gemini_response_free(r);
        { gem_page *p = cur_page(); if (p) show_address(p->url, p->sensitive); else show_address(j->url, j->sensitive); }
        return;
    }

    switch (r->status / 10) {
    case 1: {
        char *answer = NULL;
        char ctx[GEMINI_URL_MAX + 32];
        int sensitive = (r->status == 11);
        _snprintf(ctx, sizeof ctx, "%s", r->url);
        ctx[sizeof ctx - 1] = 0;
        status(sensitive ? "The page asks for sensitive input." : "The page asks for input.");
        if (gm_prompt(g_content, sensitive ? "Gemini: Sensitive Input" : "Gemini: Input",
                      r->meta[0] ? r->meta : "Input:", ctx, NULL, sensitive,
                      NULL, NULL, 0, &answer) && answer) {
            char next[GEMINI_URL_MAX * 2 + 1];
            if (gemini_url_with_query(r->url, answer, next, sizeof next)) {
                free(answer);
                gemini_response_free(r);
                start_fetch_ex(next, push, sensitive);
                return;
            }
            status("The answer is too long for a Gemini address (1024 bytes).");
            free(answer);
        } else {
            status("Cancelled.");
        }
        break;
    }
    case 2: {
        int is_gem = !strcmp(r->mime, "text/gemini");
        if (!strncmp(r->mime, "text/", 5)) {
            gem_page *p = (gem_page *)calloc(1, sizeof *p);
            if (!p) break;
            lstrcpynA(p->url, r->url, sizeof p->url);
            p->sensitive = j->sensitive;
            p->resp = *r;
            gemtext_parse((const char *)r->body, r->body_len, r->charset, !is_gem, &p->doc);
            r->body = NULL;                                     /* now the page's */
            push_page(p, push);
            if (r->truncated && !r->err[0])
                _snprintf(s, sizeof s, "The page may be incomplete: the connection to %s was cut before the end.", host);
            else if (r->truncated)
                _snprintf(s, sizeof s, "%s", r->err);
            else if (r->ident_sent)
                _snprintf(s, sizeof s, "Done: %s%s, with the identity \"%s\".%s%s", host, trust_note(&r->tofu),
                          r->ident_name, g_scope_note[0] ? " " : "", g_scope_note);
            else
                _snprintf(s, sizeof s, "Done: %s%s", host, trust_note(&r->tofu));
            s[sizeof s - 1] = 0;
            g_scope_note[0] = 0;
            status(s);
            SetFocus(g_view);
            return;
        }
        save_body(r);
        break;
    }
    case 3:
        if (r->redirect_off_scheme[0]) {
            gemini_response_free(r);
            open_address(r->redirect_off_scheme, push, 1);
            return;
        }
        status(r->err[0] ? r->err : "The server redirected in a way that could not be followed.");
        break;
    default: {
        /* 4x, 5x, 6x: say what the server answered, as a page */
        char gmi[GEMINI_URL_MAX + 600];
        gem_page *p;
        if (r->status / 10 == 6)
            _snprintf(gmi, sizeof gmi, "# %s\n\nThe server answered %02d %s\n",
                      gemini_status_text(r->status), r->status, r->meta);
        else
            _snprintf(gmi, sizeof gmi, "# %s\n\nThe server answered %02d %s\n\n%s\n",
                      gemini_status_text(r->status), r->status, r->meta,
                      r->status / 10 == 4 ? "This is a temporary failure: the page may be there later."
                                          : "This is a permanent failure.");
        gmi[sizeof gmi - 1] = 0;
        p = page_from_text(r->url, r, gmi);
        if (p) { p->sensitive = j->sensitive; push_page(p, push); }
        if (r->status / 10 == 6 && r->ident_sent)
            _snprintf(s, sizeof s, "%s answered %02d %s to the identity \"%s\".", host, r->status,
                      gemini_status_text(r->status), r->ident_name);
        else if (r->status / 10 == 6)
            _snprintf(s, sizeof s, "%s asks for an identity. Nothing has been sent.", host);
        else
            _snprintf(s, sizeof s, "%s answered %02d %s", host, r->status, gemini_status_text(r->status));
        s[sizeof s - 1] = 0;
        g_scope_note[0] = 0;
        status(s);
        return;
    }
    }
    gemini_response_free(r);
    { gem_page *p = cur_page(); if (p) show_address(p->url, p->sensitive); else show_address(j->url, j->sensitive); }
}

/* ------------------------------------------------------------------ */
/* Page Info, Sites, Go to.                                            */
/* ------------------------------------------------------------------ */

static void fmt_fp(const char *hex, char *out, size_t cap)
{
    size_t i, o = 0;
    for (i = 0; hex[i] && o + 4 < cap; i++) {
        if (i && i % 2 == 0) out[o++] = (i % 32 == 0) ? '\n' : ':';
        out[o++] = (char)((hex[i] >= 'a' && hex[i] <= 'f') ? hex[i] - 32 : hex[i]);
    }
    out[o] = 0;
}

static void gem_info(void)
{
    gem_page *p = cur_page();
    char body[4096], fp[160], nb[32], na[32], trust[300], ident[400];
    const gemini_response *r;
    const char *how;
    char addr[GEMINI_URL_MAX + 64];
    if (!p) return;
    r = &p->resp;
    lstrcpynA(addr, p->url, sizeof addr);
    if (p->sensitive) {
        char *q = strchr(addr, '?');
        if (q) lstrcpynA(q, "?(your answer is not shown)", (int)(sizeof addr - (q - addr)));
    }
    suite_tls_filetime_iso(&r->peer.not_before, nb, sizeof nb);
    suite_tls_filetime_iso(&r->peer.not_after, na, sizeof na);
    fmt_fp(r->tofu.key_hex, fp, sizeof fp);
    switch (r->tofu.outcome) {
    case TOFU_SEED:     how = "Built into Teletext Navigator"; break;
    case TOFU_KNOWN:    how = "Recorded on first use"; break;
    case TOFU_FIRST:    how = "Recorded on first use (this visit)"; break;
    case TOFU_REPINNED: how = "Recorded again (the old certificate had expired)"; break;
    default:            how = "Not checked"; break;
    }
    if (!strcmp(r->tofu.pinned_since, "built in")) _snprintf(trust, sizeof trust, "%s", how);
    else _snprintf(trust, sizeof trust, "%s, %s", how, r->tofu.pinned_since);
    trust[sizeof trust - 1] = 0;
    if (r->ident_sent) _snprintf(ident, sizeof ident, "\"%s\", offered with this page", r->ident_name);
    else lstrcpynA(ident, "none offered", sizeof ident);
    ident[sizeof ident - 1] = 0;
    _snprintf(body, sizeof body,
        "Address:\n%s\n\n"
        "Status: %02d %s\n"
        "Type: %s\n"
        "Language: %s\n"
        "Size: %lu bytes%s\n\n"
        "Connection: %s, %s\n"
        "Certificate: %s\n"
        "Issued by: %s%s\n"
        "Valid: %.10s to %.10s\n\n"
        "Key fingerprint (SHA-256):\n%s\n\n"
        "Trusted: %s\n\n"
        "Identity: %s",
        addr, r->status, r->meta, r->mime[0] ? r->mime : "(none)", r->lang[0] ? r->lang : "(not given)",
        (unsigned long)r->body_len, r->truncated ? " (incomplete)" : "",
        r->peer.protocol[0] ? r->peer.protocol : "TLS", r->peer.cipher[0] ? r->peer.cipher : "",
        r->peer.subject, r->peer.issuer, r->peer.self_signed ? " (self-signed)" : "",
        nb, na, fp, trust, ident);
    body[sizeof body - 1] = 0;
    /* a generated failure page has the size of the server's (empty) body */
    if (!p->resp.body) {
        char *sz = strstr(body, "Size: ");
        if (sz && r->status / 10 != 2) { char *e = strchr(sz, '\n'); if (e) memmove(sz, e + 1, strlen(e + 1) + 1); }
    }
    gm_message(g_content, "Page Info", body, 560, 0);
}

static void gem_sites(void)
{
    int n, i, cmd;
    const suite_site_t *t = suite_sites_table(SITES_TAB_GEMINI, &n);
    const wchar_t *items[16];
    wchar_t labels[16][128];
    RECT r;
    if (!t || n <= 0) return;
    if (n > 16) n = 16;
    for (i = 0; i < n; i++) {
        MultiByteToWideChar(CP_UTF8, 0, t[i].label, -1, labels[i], 128);
        labels[i][127] = 0;
        items[i] = labels[i];
    }
    GetWindowRect(g_btn_sites, &r);
    cmd = gm_menu(g_content, r.left, r.bottom + 2, items, NULL, n);
    if (cmd < 1 || cmd > n) return;
    /* P-8: a pick only fills the address; it never connects by itself */
    SetWindowTextA(g_addr, t[cmd - 1].address);
    SetFocus(g_addr);
    SendMessageA(g_addr, EM_SETSEL, 0, -1);
    {
        char m[300];
        _snprintf(m, sizeof m, "%s: press Go or Enter to connect.", t[cmd - 1].label);
        m[sizeof m - 1] = 0;
        status(m);
    }
}

static void gem_goto(void)
{
    char *a = NULL, init[GEMINI_URL_MAX + 1];
    const char *chip_label[8], *chip_value[8];
    int n = 0, i;
    gem_page *p = cur_page();
    const suite_site_t *t = suite_sites_table(SITES_TAB_GEMINI, &n);
    if (n > 8) n = 8;
    for (i = 0; t && i < n; i++) { chip_label[i] = t[i].label; chip_value[i] = t[i].address; }
    lstrcpynA(init, p ? p->url : GEMINI_HOME_URL, sizeof init);
    /* the Sites list as chips: a chip fills the field, OK goes (as before) */
    if (gm_prompt(g_content, "Go To", "Gemini address:", "For example gemini://gemini.teletext.ca/",
                  init, 0, chip_label, chip_value, t ? n : 0, &a) && a) {
        open_address(a, 1, 1);
        free(a);
    }
}

/* ------------------------------------------------------------------ */
/* The view window.                                                    */
/* ------------------------------------------------------------------ */

static void scroll_to(int sx, int sy)
{
    g_sx = sx; g_sy = sy;
    clamp_scroll();
    InvalidateRect(g_view, NULL, FALSE);
}

static void link_into_view(int line)
{
    int top, bottom;
    RECT rc;
    if (!gv_line_extent(&g_gv, line, &top, &bottom)) return;
    GetClientRect(g_view, &rc);
    if (top < g_sy) scroll_to(g_sx, top - GV_MARGIN_Y);
    else if (bottom > g_sy + rc.bottom) scroll_to(g_sx, bottom - rc.bottom + GV_MARGIN_Y);
    else InvalidateRect(g_view, NULL, FALSE);
}

static void open_link_line(int line)
{
    gem_page *p = cur_page();
    if (!p || line < 0 || line >= p->doc.n || p->doc.lines[line].kind != GT_LINK) return;
    open_address(p->doc.lines[line].url, 1, 0);
}

static void copy_selection(int whole)
{
    wchar_t *t = gv_selection_text(&g_gv, whole);
    if (!t) return;
    suite_clipboard_put_wtext(g_view, t);
    free(t);
    status("Copied.");
}

static void select_all(void)
{
    gem_page *p = cur_page();
    if (!p) return;
    g_gv.sel_a.line = 0; g_gv.sel_a.pos = 0;
    g_gv.sel_b.line = p->doc.n - 1; g_gv.sel_b.pos = p->doc.n ? p->doc.lines[p->doc.n - 1].len : 0;
    InvalidateRect(g_view, NULL, FALSE);
}

/* The slim scroll bars: their thumb rectangles (client coords). */
static int vthumb(RECT *t)
{
    int cw, ch, vb, hb, track, len, pos;
    view_metrics(&cw, &ch, &vb, &hb);
    if (!vb) return 0;
    track = ch - 8 - (hb ? SB_W : 0);
    len = track * ch / g_gv.doc_h;
    if (len < SB_MIN) len = SB_MIN;
    pos = (g_gv.doc_h > ch) ? (track - len) * g_sy / (g_gv.doc_h - ch) : 0;
    SetRect(t, cw - SB_W + (SB_W - SB_THUMB) / 2 - 1, 4 + pos, cw - (SB_W - SB_THUMB) / 2 - 1, 4 + pos + len);
    return track - len;
}

static int hthumb(RECT *t)
{
    int cw, ch, vb, hb, track, len, pos;
    view_metrics(&cw, &ch, &vb, &hb);
    if (!hb) return 0;
    track = cw - 8 - (vb ? SB_W : 0);
    len = track * cw / g_gv.doc_w;
    if (len < SB_MIN) len = SB_MIN;
    pos = (g_gv.doc_w > cw) ? (track - len) * g_sx / (g_gv.doc_w - cw) : 0;
    SetRect(t, 4 + pos, ch - SB_W + (SB_W - SB_THUMB) / 2 - 1, 4 + pos + len, ch - (SB_W - SB_THUMB) / 2 - 1);
    return track - len;
}

static void paint_scrollbars(HDC dc)
{
    RECT t;
    if (vthumb(&t)) {
        if (g_sb_hot == 1 || g_sb_drag == 1) InflateRect(&t, 1, 0);
        gm_fill_round(dc, &t, (t.right - t.left) / 2, (g_sb_hot == 1 || g_sb_drag == 1) ? GM_THUMB_HOT : GM_THUMB, 230);
    }
    if (hthumb(&t)) {
        if (g_sb_hot == 2 || g_sb_drag == 2) InflateRect(&t, 0, 1);
        gm_fill_round(dc, &t, (t.bottom - t.top) / 2, (g_sb_hot == 2 || g_sb_drag == 2) ? GM_THUMB_HOT : GM_THUMB, 230);
    }
}

/* Which bar's strip a client point is in: 1 vertical, 2 horizontal, 0. */
static int bar_at(int x, int y)
{
    int cw, ch, vb, hb;
    view_metrics(&cw, &ch, &vb, &hb);
    if (vb && x >= cw - SB_W - 2 && (!hb || y < ch - SB_W)) return 1;
    if (hb && y >= ch - SB_W - 2) return 2;
    return 0;
}

static void view_paint(HWND h)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT rc;
    HDC mem;
    HBITMAP bmp;
    HGDIOBJ ob;
    GetClientRect(h, &rc);
    mem = CreateCompatibleDC(dc);
    bmp = CreateCompatibleBitmap(dc, rc.right > 0 ? rc.right : 1, rc.bottom > 0 ? rc.bottom : 1);
    ob = SelectObject(mem, bmp);
    if (cur_page()) {
        gv_paint(&g_gv, mem, &rc, g_sx, g_sy, rc.right);
        paint_scrollbars(mem);
        card_place();
    } else {
        HBRUSH w = CreateSolidBrush(GM_SURFACE);
        FillRect(mem, &rc, w);
        DeleteObject(w);
        if (!g_job) {
            RECT tr = rc;
            int cy = rc.bottom / 2 - 30;
            gm_coin(mem, rc.right / 2, cy, 34, GM_COIN_GEMINI);
            tr.top = cy + 52;
            SetBkMode(mem, TRANSPARENT);
            SetTextColor(mem, GM_TEXT_SOFT);
            SelectObject(mem, gm_font(15, FW_NORMAL, 0, 0));
            DrawTextW(mem, L"Click here to visit The Teletext's Gemini capsule, or type an address above.",
                      -1, &tr, DT_CENTER | DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
        }
    }
    BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, ob);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(h, &ps);
}

/* A press in a bar's strip: drag the thumb, or page toward the press. */
static void bar_press(HWND h, int bar, int x, int y)
{
    RECT t, rc;
    int span;
    GetClientRect(h, &rc);
    if (bar == 1) {
        span = vthumb(&t);
        if (y >= t.top && y < t.bottom) { g_sb_drag = 1; g_sb_grab = y - t.top; SetCapture(h); }
        else scroll_to(g_sx, g_sy + (y < t.top ? -(rc.bottom - LINE_STEP) : (rc.bottom - LINE_STEP)));
    } else {
        span = hthumb(&t);
        if (x >= t.left && x < t.right) { g_sb_drag = 2; g_sb_grab = x - t.left; SetCapture(h); }
        else scroll_to(g_sx + (x < t.left ? -(rc.right - LINE_STEP) : (rc.right - LINE_STEP)), g_sy);
    }
    (void)span;
    InvalidateRect(h, NULL, FALSE);
}

static void bar_drag(HWND h, int x, int y)
{
    RECT t, rc;
    int span;
    GetClientRect(h, &rc);
    if (g_sb_drag == 1) {
        span = vthumb(&t);
        if (span > 0) scroll_to(g_sx, (int)((long long)(y - g_sb_grab - 4) * (g_gv.doc_h - rc.bottom) / span));
    } else {
        span = hthumb(&t);
        if (span > 0) scroll_to((int)((long long)(x - g_sb_grab - 4) * (g_gv.doc_w - rc.right) / span), g_sy);
    }
}

static LRESULT CALLBACK ViewProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: view_paint(h); return 0;
    case WM_SIZE: relayout(); return 0;
    case WM_GETDLGCODE: return DLGC_WANTALLKEYS | DLGC_WANTARROWS | DLGC_WANTCHARS | DLGC_WANTTAB;
    case WM_MOUSEWHEEL: {
        int d = GET_WHEEL_DELTA_WPARAM(w);
        if (GetKeyState(VK_SHIFT) < 0) scroll_to(g_sx - d / WHEEL_DELTA * 3 * LINE_STEP, g_sy);
        else scroll_to(g_sx, g_sy - d / WHEEL_DELTA * 3 * LINE_STEP);
        return 0;
    }
    case WM_MOUSEHWHEEL:
        scroll_to(g_sx + GET_WHEEL_DELTA_WPARAM(w) / WHEEL_DELTA * 3 * LINE_STEP, g_sy);
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT) {
            POINT pt;
            GetCursorPos(&pt); ScreenToClient(h, &pt);
            if (!cur_page()) SetCursor(LoadCursor(NULL, IDC_HAND));
            else if (bar_at(pt.x, pt.y) || g_sb_drag) SetCursor(LoadCursor(NULL, IDC_ARROW));
            else if (gv_link_at(&g_gv, pt.x + g_sx, pt.y + g_sy) >= 0) SetCursor(LoadCursor(NULL, IDC_HAND));
            else SetCursor(LoadCursor(NULL, IDC_IBEAM));
            return TRUE;
        }
        break;
    case WM_MOUSEMOVE: {
        int cx = GET_X_LPARAM(l), cy = GET_Y_LPARAM(l);
        int x = cx + g_sx, y = cy + g_sy;
        int hl, hot;
        if (g_sb_drag) { bar_drag(h, cx, cy); return 0; }
        hot = cur_page() ? bar_at(cx, cy) : 0;
        if (hot != g_sb_hot) { g_sb_hot = hot; InvalidateRect(h, NULL, FALSE); }
        hl = (cur_page() && !hot) ? gv_link_at(&g_gv, x, y) : -1;
        if (hl != g_gv.hover_link) {
            gem_page *p = cur_page();
            g_gv.hover_link = hl;
            InvalidateRect(h, NULL, FALSE);
            if (hl >= 0 && p) {
                char abs[GEMINI_URL_MAX * 2 + 1];
                if (gemini_url_resolve(p->url, p->doc.lines[hl].url, abs, sizeof abs)) status(abs);
            }
        }
        if (g_dragging && cur_page()) {
            HDC dc = GetDC(h);
            gv_pos pos;
            if (abs(cx - g_down.x) > 3 || abs(cy - g_down.y) > 3) g_drag_moved = 1;
            if (g_drag_moved) {
                if (g_gv.press_link >= 0) { g_gv.press_link = -1; InvalidateRect(h, NULL, FALSE); }
                if (gv_hit(&g_gv, dc, x, y, &pos)) { g_gv.sel_b = pos; InvalidateRect(h, NULL, FALSE); }
            }
            ReleaseDC(h, dc);
            {   /* drag past the edge: scroll */
                RECT rc; GetClientRect(h, &rc);
                if (cy < 0) scroll_to(g_sx, g_sy - LINE_STEP);
                else if (cy > rc.bottom) scroll_to(g_sx, g_sy + LINE_STEP);
            }
        }
        {
            TRACKMOUSEEVENT tme;
            tme.cbSize = sizeof tme; tme.dwFlags = TME_LEAVE; tme.hwndTrack = h; tme.dwHoverTime = 0;
            TrackMouseEvent(&tme);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        if (g_gv.hover_link >= 0 || g_sb_hot) { g_gv.hover_link = -1; g_sb_hot = 0; InvalidateRect(h, NULL, FALSE); }
        return 0;
    case WM_LBUTTONDOWN: {
        HDC dc;
        gv_pos pos;
        int cx = GET_X_LPARAM(l), cy = GET_Y_LPARAM(l), bar;
        SetFocus(h);
        if (!cur_page()) { if (!g_job) gem_home(); return 0; }
        bar = bar_at(cx, cy);
        if (bar) { bar_press(h, bar, cx, cy); return 0; }
        g_down.x = cx; g_down.y = cy;
        g_dragging = 1; g_drag_moved = 0;
        SetCapture(h);
        g_gv.press_link = gv_link_at(&g_gv, cx + g_sx, cy + g_sy);
        dc = GetDC(h);
        if (gv_hit(&g_gv, dc, cx + g_sx, cy + g_sy, &pos)) {
            if (GetKeyState(VK_SHIFT) < 0) g_gv.sel_b = pos;
            else { g_gv.sel_a = g_gv.sel_b = pos; }
        }
        ReleaseDC(h, dc);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case WM_LBUTTONUP:
        if (g_sb_drag) { g_sb_drag = 0; ReleaseCapture(); InvalidateRect(h, NULL, FALSE); return 0; }
        if (g_dragging) {
            int pressed = g_gv.press_link;
            g_dragging = 0;
            g_gv.press_link = -1;
            ReleaseCapture();
            InvalidateRect(h, NULL, FALSE);
            if (!g_drag_moved && cur_page()) {
                int ln = gv_link_at(&g_gv, GET_X_LPARAM(l) + g_sx, GET_Y_LPARAM(l) + g_sy);
                if (ln >= 0 && ln == pressed) { g_gv.cur_link = ln; open_link_line(ln); }
            }
        }
        return 0;
    case WM_RBUTTONUP: {
        POINT pt;
        int ln = cur_page() ? gv_link_at(&g_gv, GET_X_LPARAM(l) + g_sx, GET_Y_LPARAM(l) + g_sy) : -1;
        int cmd;
        pt.x = GET_X_LPARAM(l); pt.y = GET_Y_LPARAM(l);
        ClientToScreen(h, &pt);
        if (ln >= 0) {
            const wchar_t *items[4] = { L"Copy Link Address", NULL, L"Copy\tCtrl+C", L"Select All\tCtrl+A" };
            int en[4] = { 1, 1, gv_has_selection(&g_gv), 1 };
            cmd = gm_menu(h, pt.x, pt.y, items, en, 4);
            if (cmd == 1) {
                char abs[GEMINI_URL_MAX * 2 + 1];
                if (gemini_url_resolve(cur_page()->url, cur_page()->doc.lines[ln].url, abs, sizeof abs)) {
                    suite_clipboard_put_text(h, abs);
                    status("Link address copied.");
                }
            } else if (cmd == 3) copy_selection(0);
            else if (cmd == 4) select_all();
        } else {
            const wchar_t *items[2] = { L"Copy\tCtrl+C", L"Select All\tCtrl+A" };
            int en[2] = { gv_has_selection(&g_gv), cur_page() != NULL };
            cmd = gm_menu(h, pt.x, pt.y, items, en, 2);
            if (cmd == 1) copy_selection(0);
            else if (cmd == 2) select_all();
        }
        return 0;
    }
    case WM_SYSKEYDOWN:
        if (w == VK_LEFT)  { gem_back(); return 0; }
        if (w == VK_RIGHT) { gem_fwd();  return 0; }
        break;
    case WM_KEYDOWN: {
        RECT rc;
        BOOL ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
        GetClientRect(h, &rc);
        switch (w) {
        case VK_UP:    scroll_to(g_sx, g_sy - LINE_STEP); return 0;
        case VK_DOWN:  scroll_to(g_sx, g_sy + LINE_STEP); return 0;
        case VK_LEFT:  scroll_to(g_sx - LINE_STEP, g_sy); return 0;
        case VK_RIGHT: scroll_to(g_sx + LINE_STEP, g_sy); return 0;
        case VK_PRIOR: scroll_to(g_sx, g_sy - (rc.bottom - LINE_STEP)); return 0;
        case VK_NEXT:  scroll_to(g_sx, g_sy + (rc.bottom - LINE_STEP)); return 0;
        case VK_HOME:  scroll_to(0, 0); return 0;
        case VK_END:   scroll_to(0, 0x3fffffff); return 0;
        case VK_BACK:  gem_back(); return 0;
        case VK_ESCAPE: gem_stop(); return 0;
        case VK_TAB: {
            int n = gv_next_link(&g_gv, g_gv.cur_link < 0 && shift ? (cur_page() ? cur_page()->doc.n : 0) : g_gv.cur_link, shift ? -1 : 1);
            if (n >= 0) { g_gv.cur_link = n; link_into_view(n); }
            return 0;
        }
        case VK_RETURN: if (g_gv.cur_link >= 0) open_link_line(g_gv.cur_link); return 0;
        case 'C': if (ctrl) { copy_selection(0); return 0; } break;
        case 'A': if (ctrl && cur_page()) { select_all(); return 0; } break;
        }
        break;
    }
    case WM_GEM_DONE: {
        gem_job *j = (gem_job *)l;
        if (j == g_job) {
            g_job = NULL;
            set_busy(0);
            if (j->resp.err[0] && !strcmp(j->resp.err, "Stopped.") && (!j->ok || j->resp.status / 10 != 2)) {
                gemini_response_free(&j->resp);
                status("Stopped.");
                { gem_page *p = cur_page(); if (p) show_address(p->url, p->sensitive); else show_address(j->url, j->sensitive); }
            } else {
                on_done(j);
            }
            update_buttons();
            InvalidateRect(h, NULL, FALSE);
        } else {
            gemini_response_free(&j->resp);   /* overtaken by a newer request */
        }
        free(j);
        return 0;
    }
    }
    return DefWindowProcA(h, m, w, l);
}

/* ------------------------------------------------------------------ */
/* Identities (2026-11-30): the 6x card, the Identity button's menu.   */
/* Nothing is created or sent without a click (the publisher's rule).  */
/* ------------------------------------------------------------------ */

/* "host" or "host:port" for what the user reads. */
static void host_label(const gemini_url *u, char *out, size_t cap)
{
    int port = u->port ? u->port : GEMINI_DEFAULT_PORT;
    if (port == GEMINI_DEFAULT_PORT) _snprintf(out, cap - 1, "%s", u->host);
    else _snprintf(out, cap - 1, "%s:%d", u->host, port);
    out[cap - 1] = 0;
}

/* "Only this part of the site": the folder of the path ("/board/post"
 * -> "/board/"). */
static void part_of(const char *path, char *out, size_t cap)
{
    const char *slash;
    if (!path || !path[0]) { lstrcpynA(out, "/", (int)cap); return; }
    slash = strrchr(path, '/');
    if (!slash) { lstrcpynA(out, "/", (int)cap); return; }
    lstrcpynA(out, path, (int)((size_t)(slash - path + 2) < cap ? (size_t)(slash - path + 2) : cap));
}

/* Use id for the page's site (all of it, or only its part) and send the
 * request again with it. The status line says the scope when it is done. */
static void ident_use(gem_page *p, const char *id, int only_part, int resend)
{
    gemini_url u;
    gemini_identity g;
    char part[GEMINI_URL_MAX + 1], hl[300];
    int port;
    if (!p || !gemini_url_parse(p->url, &u)) return;
    port = u.port ? u.port : GEMINI_DEFAULT_PORT;
    part_of(u.path, part, sizeof part);
    if (!only_part) lstrcpynA(part, "/", sizeof part);
    gemini_ident_activate(u.host, port, part, id);
    host_label(&u, hl, sizeof hl);
    if (!gemini_ident_get(id, &g)) return;
    if (!strcmp(part, "/"))
        _snprintf(g_scope_note, sizeof g_scope_note, "It is offered for all of %s.", hl);
    else
        _snprintf(g_scope_note, sizeof g_scope_note, "It is offered only for %s%s.", hl, part);
    g_scope_note[sizeof g_scope_note - 1] = 0;
    ident_refresh();
    if (resend && !p->sensitive) {
        start_fetch_ex(p->url, 0, p->sensitive);       /* the re-send */
    } else {
        char s[GEMINI_URL_MAX + 300];
        _snprintf(s, sizeof s, "The identity \"%s\" is chosen. %s It goes with the next request to %s.", g.name, g_scope_note, hl);
        s[sizeof s - 1] = 0;
        g_scope_note[0] = 0;
        status(s);
    }
}

static int card_status(void)
{
    gem_page *p = cur_page();
    return (p && p->resp.status / 10 == 6) ? p->resp.status : 0;
}

static void card_place(void)
{
    RECT rc, cur;
    int x, y;
    if (!g_card || !IsWindowVisible(g_card)) return;
    GetClientRect(g_view, &rc);
    x = (rc.right - CARD_W) / 2;
    if (x < 8) x = 8;
    y = g_gv.doc_h + 4 - g_sy;
    GetWindowRect(g_card, &cur);
    MapWindowPoints(NULL, g_view, (POINT *)&cur, 2);
    if (cur.left != x || cur.top != y)
        SetWindowPos(g_card, NULL, x, y, CARD_W, CARD_H, SWP_NOZORDER | SWP_NOACTIVATE);
}

static void card_layout_buttons(int st)
{
    HWND b[3];
    HDC dc;
    int i, x = 96;
    SetWindowTextW(g_card_use, st == 60 ? L"Use an identity..." : L"Use another identity...");
    b[0] = g_card_use; b[1] = g_card_new; b[2] = g_card_notnow;
    if (st == 62) { b[0] = g_card_new; b[1] = g_card_use; }   /* 62: a new one first */
    dc = GetDC(g_card);
    SelectObject(dc, gm_font(14, FW_SEMIBOLD, 0, 0));
    for (i = 0; i < 3; i++) {
        wchar_t t[64];
        SIZE s;
        GetWindowTextW(b[i], t, 64);
        GetTextExtentPoint32W(dc, t, lstrlenW(t), &s);
        SetWindowLongPtrA(b[i], GWLP_USERDATA, GM_BTN_ONCARD | (i == 0 ? GM_BTN_PRIMARY : 0));
        MoveWindow(b[i], x, CARD_H - 30 - 34, s.cx + 36, 34, TRUE);
        x += s.cx + 36 + 10;
    }
    ReleaseDC(g_card, dc);
}

static void card_update(void)
{
    gem_page *p = cur_page();
    int st = card_status();
    if (!g_card) return;
    if (st && p && !p->card_off) {
        char t[GEMINI_URL_MAX + 80];
        card_layout_buttons(st);
        _snprintf(t, sizeof t, "%02d %s", st, p->resp.meta);
        t[sizeof t - 1] = 0;
        SetWindowTextA(g_card, t);                     /* for test harnesses */
        if (!IsWindowVisible(g_card)) ShowWindow(g_card, SW_SHOWNA);
        card_place();
        InvalidateRect(g_card, NULL, TRUE);
    } else if (IsWindowVisible(g_card)) {
        ShowWindow(g_card, SW_HIDE);
    }
}

static void card_command(int id)
{
    gem_page *p = cur_page();
    gemini_url u;
    char part[GEMINI_URL_MAX + 1], hl[300], nid[40];
    const char *exclude;
    int only = 0, n;
    if (!p || !card_status() || !gemini_url_parse(p->url, &u)) return;
    if (id == IDC_CARD_NOTNOW) {
        p->card_off = 1;
        card_update();
        status("No identity was sent.");
        SetFocus(g_view);
        return;
    }
    host_label(&u, hl, sizeof hl);
    part_of(u.path, part, sizeof part);
    exclude = (p->resp.ident_sent && p->resp.status != 60) ? p->resp.ident_id : NULL;
    if (id == IDC_CARD_USE) {
        gemini_identity all[32];
        int i, avail = 0;
        n = gemini_ident_list(all, 32);
        for (i = 0; i < n; i++) if (!exclude || strcmp(all[i].id, exclude)) avail++;
        if (!avail) id = IDC_CARD_NEW;                /* none to choose: make one */
        else {
            int r = gm_identity_pick(g_content, p->resp.status == 60 ? "Use an Identity" : "Use Another Identity",
                                     hl, part, exclude, &only, nid, sizeof nid);
            if (r == 0) return;
            if (r == 2) id = IDC_CARD_NEW;
        }
    }
    if (id == IDC_CARD_NEW && !gm_identity_new(g_content, hl, part, &only, nid, sizeof nid)) return;
    ident_use(p, nid, only, 1);
}

static LRESULT CALLBACK CardProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT r, c, t;
        HDC mem;
        HBITMAP bmp;
        HGDIOBJ ob;
        HBRUSH b;
        gem_page *p = cur_page();
        int st = card_status();
        wchar_t buf[1400], *wm;
        const wchar_t *title;
        GetClientRect(h, &r);
        mem = CreateCompatibleDC(dc);
        bmp = CreateCompatibleBitmap(dc, r.right, r.bottom);
        ob = SelectObject(mem, bmp);
        b = CreateSolidBrush(GM_SURFACE); FillRect(mem, &r, b); DeleteObject(b);
        SetRect(&c, 6, 4, r.right - 6, r.bottom - 10);
        gm_card(mem, &c, 14, GM_WHITE, 1, 0);
        gm_dot(mem, 52, 54, 24, GM_BAND);
        gm_glyph(mem, GM_GLYPH_KEY, 42, 44, GM_WHITE);
        SetBkMode(mem, TRANSPARENT);
        title = st == 61 ? L"This identity is not allowed here"
              : st == 62 ? L"This identity is not valid here"
              : L"This page asks for an identity";
        SetTextColor(mem, GM_TEXT);
        SelectObject(mem, gm_font(18, FW_SEMIBOLD, 0, 0));
        SetRect(&t, 96, 24, r.right - 28, 50);
        DrawTextW(mem, title, -1, &t, DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        if (p) {
            wm = NULL;
            {
                int n = MultiByteToWideChar(CP_UTF8, 0, p->resp.meta, -1, NULL, 0);
                wm = (wchar_t *)malloc((n + 1) * sizeof(wchar_t));
                if (wm) MultiByteToWideChar(CP_UTF8, 0, p->resp.meta, -1, wm, n);
            }
            if (wm && wm[0]) {
                _snwprintf(buf, 1400, L"“%s”", wm);
                buf[1399] = 0;
                SetTextColor(mem, GM_TEXT);
                SelectObject(mem, gm_font(15, FW_NORMAL, 1, 0));
                SetRect(&t, 96, 54, r.right - 28, 96);
                DrawTextW(mem, buf, -1, &t, DT_WORDBREAK | DT_NOPREFIX | DT_END_ELLIPSIS);
            }
            free(wm);
            {
                wchar_t wn[GEMINI_IDENT_NAME_MAX * 2 + 8];
                MultiByteToWideChar(CP_UTF8, 0, p->resp.ident_name, -1, wn, GEMINI_IDENT_NAME_MAX * 2 + 8);
                wn[GEMINI_IDENT_NAME_MAX * 2 + 7] = 0;
                if (st == 61)
                    _snwprintf(buf, 1400, L"The site did not accept the identity “%s”. You can use another identity, or make a new one.", wn);
                else if (st == 62)
                    _snwprintf(buf, 1400, L"The site says the identity “%s” is not valid. You can make a new one, or use another.", wn);
                else
                    _snwprintf(buf, 1400, L"An identity is a certificate Teletext Navigator makes and keeps on this computer. "
                                          L"The site will recognise it each time you use it. Nothing is sent until you choose one.");
                buf[1399] = 0;
            }
            SetTextColor(mem, GM_TEXT_SOFT);
            SelectObject(mem, gm_font(13, FW_NORMAL, 0, 0));
            SetRect(&t, 96, 100, r.right - 28, CARD_H - 30 - 34 - 10);
            DrawTextW(mem, buf, -1, &t, DT_WORDBREAK | DT_NOPREFIX);
        }
        BitBlt(dc, 0, 0, r.right, r.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, ob);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN:
        SetFocus(g_view);
        return 0;
    case WM_COMMAND:
        if (HIWORD(w) == BN_CLICKED) card_command(LOWORD(w));
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}

/* The Identity button: the identities (a check on the one in use for the
 * page on show), None, New identity..., Manage identities.... */
static void gem_ident_menu(void)
{
    static gemini_identity ids[30];
    wchar_t lab[34][200];
    const wchar_t *items[40];
    int en[40], k = 0, n, i, cmd, i_none, i_new, i_manage, have, has_cur, port = 0;
    gem_page *p = cur_page();
    gemini_url u;
    gemini_identity cur;
    char prefix[GEMINI_URL_MAX + 1] = "/", hl[300] = "", part[GEMINI_URL_MAX + 1] = "/";
    RECT r;
    have = p && gemini_url_parse(p->url, &u) && !strcmp(u.scheme, "gemini");
    if (have) {
        port = u.port ? u.port : GEMINI_DEFAULT_PORT;
        host_label(&u, hl, sizeof hl);
        part_of(u.path, part, sizeof part);
    }
    has_cur = have && gemini_ident_for(u.host, port, u.path[0] ? u.path : "/", &cur, prefix, sizeof prefix);
    n = gemini_ident_list(ids, 30);
    for (i = 0; i < n; i++) {
        wchar_t wn[GEMINI_IDENT_NAME_MAX * 2 + 8];
        MultiByteToWideChar(CP_UTF8, 0, ids[i].name, -1, wn, GEMINI_IDENT_NAME_MAX * 2 + 8);
        wn[GEMINI_IDENT_NAME_MAX * 2 + 7] = 0;
        _snwprintf(lab[i], 200, L"%s%s", (has_cur && !strcmp(ids[i].id, cur.id)) ? L"✓  " : L"     ", wn);
        lab[i][199] = 0;
        items[k] = lab[i]; en[k] = have; k++;
    }
    if (n) { items[k] = NULL; en[k] = 1; k++; }
    _snwprintf(lab[30], 200, L"%sNone", has_cur || !have ? L"     " : L"✓  ");
    items[k] = lab[30]; en[k] = have; i_none = ++k;
    items[k] = NULL; en[k] = 1; k++;
    lstrcpyW(lab[31], L"     New identity...");
    items[k] = lab[31]; en[k] = 1; i_new = ++k;
    lstrcpyW(lab[32], L"     Manage identities...");
    items[k] = lab[32]; en[k] = 1; i_manage = ++k;
    GetWindowRect(g_btn_ident, &r);
    cmd = gm_menu(g_content, r.left, r.bottom + 2, items, en, k);
    if (cmd <= 0) return;
    if (cmd >= 1 && cmd <= n) {
        int only = has_cur && strcmp(prefix, "/") != 0;
        if (has_cur && !strcmp(ids[cmd - 1].id, cur.id)) return;    /* already in use */
        if (only) {                                    /* keep the narrower scope */
            gemini_ident_activate(u.host, port, prefix, ids[cmd - 1].id);
            _snprintf(g_scope_note, sizeof g_scope_note, "It is offered only for %s%s.", hl, prefix);
            g_scope_note[sizeof g_scope_note - 1] = 0;
            ident_refresh();
            if (!p->sensitive) start_fetch_ex(p->url, 0, 0);
            return;
        }
        ident_use(p, ids[cmd - 1].id, 0, 1);
        return;
    }
    if (cmd == i_none) {
        char s[400];
        while (gemini_ident_deactivate_for(u.host, port, u.path[0] ? u.path : "/")) ;
        ident_refresh();
        _snprintf(s, sizeof s, "No identity is used for %s now. Nothing will be sent until you choose one.", hl);
        s[sizeof s - 1] = 0;
        status(s);
        return;
    }
    if (cmd == i_new) {
        char nid[40];
        int only = 0;
        if (!gm_identity_new(g_content, have ? hl : NULL, have ? part : NULL, &only, nid, sizeof nid)) return;
        if (have) ident_use(p, nid, only, 1);
        else status("The identity is ready. Choose it from the Identity menu on a Gemini page.");
        return;
    }
    if (cmd == i_manage) {
        gemini_pins_dialog(g_content);
        ident_refresh();
    }
}

/* ------------------------------------------------------------------ */
/* The bar: flat buttons, the Address pill, Go, the busy ring.         */
/* ------------------------------------------------------------------ */

static int glyph_of(int id)
{
    switch (id) {
    case IDC_GEM_BACK:  return GM_GLYPH_BACK;
    case IDC_GEM_FWD:   return GM_GLYPH_FORWARD;
    case IDC_GEM_STOP:  return GM_GLYPH_STOP;
    case IDC_GEM_HOME:  return GM_GLYPH_HOME;
    case IDC_GEM_SITES: return GM_GLYPH_SITES;
    case IDC_GEM_GOTO:  return GM_GLYPH_GOTO;
    case IDC_GEM_IDENT: return GM_GLYPH_KEY;
    default:            return GM_GLYPH_INFO;
    }
}

static void draw_bar_button(const DRAWITEMSTRUCT *d)
{
    HDC dc = d->hDC;
    RECT r = d->rcItem, lr;
    wchar_t t[32];
    int en = !(d->itemState & ODS_DISABLED), down = (d->itemState & ODS_SELECTED) != 0;
    int hot = GetPropA(d->hwndItem, "NavGemHot") != NULL;
    HBRUSH bg = CreateSolidBrush(GM_BAR);
    FillRect(dc, &r, bg);
    DeleteObject(bg);
    GetWindowTextW(d->hwndItem, t, 32);
    SetBkMode(dc, TRANSPARENT);
    if (d->CtlID == IDC_GEM_GO) {
        RECT p = r;
        InflateRect(&p, -1, -1);
        gm_fill_round(dc, &p, (p.bottom - p.top) / 2,
                      down ? RGB(0x55, 0x47, 0xb5) : hot ? RGB(0x7b, 0x6b, 0xde) : GM_BAND, 255);
        SetTextColor(dc, GM_WHITE);
        SelectObject(dc, gm_font(15, FW_SEMIBOLD, 0, 0));
        DrawTextW(dc, t, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        return;
    }
    if (en && (hot || down)) {
        RECT p = r;
        InflateRect(&p, -2, -2);
        gm_fill_round(dc, &p, 8, down ? GM_HOT_PRESS : GM_HOT, 255);
    }
    if (d->CtlID == IDC_GEM_IDENT && g_ident_on) {
        /* an identity covers the page on show: a filled coin behind the key */
        gm_dot(dc, (r.left + r.right) / 2, r.top + 18 + (down ? 1 : 0), 14, GM_BAND);
        gm_glyph(dc, GM_GLYPH_KEY, (r.left + r.right) / 2 - 10, r.top + 8 + (down ? 1 : 0), GM_WHITE);
        lr = r;
        lr.top = r.top + 31;
        SetTextColor(dc, GM_BAND);
        SelectObject(dc, gm_font(12, FW_SEMIBOLD, 0, 0));
        DrawTextW(dc, t, -1, &lr, DT_CENTER | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
        return;
    }
    gm_glyph(dc, glyph_of((int)d->CtlID), (r.left + r.right) / 2 - 10, r.top + 8 + (down ? 1 : 0),
             en ? GM_BAND : GM_TEXT_OFF);
    lr = r;
    lr.top = r.top + 31;
    SetTextColor(dc, en ? RGB(0x4b, 0x44, 0x70) : GM_TEXT_OFF);
    SelectObject(dc, gm_font(12, FW_NORMAL, 0, 0));
    DrawTextW(dc, t, -1, &lr, DT_CENTER | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
}

/* The bar's buttons track the pointer for their hover look. */
static LRESULT CALLBACK BarBtnProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_MOUSEMOVE && !GetPropA(h, "NavGemHot")) {
        TRACKMOUSEEVENT t;
        SetPropA(h, "NavGemHot", (HANDLE)1);
        t.cbSize = sizeof t; t.dwFlags = TME_LEAVE; t.hwndTrack = h; t.dwHoverTime = 0;
        TrackMouseEvent(&t);
        InvalidateRect(h, NULL, FALSE);
    } else if (m == WM_MOUSELEAVE) {
        RemovePropA(h, "NavGemHot");
        InvalidateRect(h, NULL, FALSE);
    } else if (m == WM_DESTROY) {
        RemovePropA(h, "NavGemHot");
    }
    return CallWindowProcA(g_btn_orig, h, m, w, l);
}

static LRESULT CALLBACK BarProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT r, e, s;
        HDC mem;
        HBITMAP bmp;
        HGDIOBJ ob;
        HBRUSH b;
        GetClientRect(h, &r);
        mem = CreateCompatibleDC(dc);
        bmp = CreateCompatibleBitmap(dc, r.right, r.bottom);
        ob = SelectObject(mem, bmp);
        b = CreateSolidBrush(GM_BAR); FillRect(mem, &r, b); DeleteObject(b);
        e = r; e.top = e.bottom - 1;
        b = CreateSolidBrush(GM_BAR_EDGE); FillRect(mem, &e, b); DeleteObject(b);
        if (g_pill.right > g_pill.left) {
            gm_fill_round(mem, &g_pill, PILL_H / 2, GM_WHITE, 255);
            if (GetFocus() == g_addr) gm_stroke_round(mem, &g_pill, PILL_H / 2, GM_BAND, 2.0f);
            else gm_stroke_round(mem, &g_pill, PILL_H / 2, GM_FIELD_EDGE, 1.0f);
        }
        spin_rect(&s);
        gm_spinner(mem, (s.left + s.right) / 2, BAR_H / 2, SPIN_R, g_spin_angle, GM_BAND, g_busy);
        BitBlt(dc, 0, 0, r.right, r.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, ob);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_TIMER:
        if (w == TIMER_SPIN) {
            RECT s;
            g_spin_angle = (g_spin_angle + 24) % 360;
            spin_rect(&s);
            InvalidateRect(h, &s, FALSE);
            return 0;
        }
        break;
    case WM_DRAWITEM:
        draw_bar_button((const DRAWITEMSTRUCT *)l);
        return TRUE;
    case WM_CTLCOLOREDIT: {
        static HBRUSH white;
        if (!white) white = CreateSolidBrush(GM_WHITE);
        SetTextColor((HDC)w, GM_TEXT);
        SetBkColor((HDC)w, GM_WHITE);
        return (LRESULT)white;
    }
    case WM_COMMAND:
        if (LOWORD(w) == IDC_GEM_ADDR && (HIWORD(w) == EN_SETFOCUS || HIWORD(w) == EN_KILLFOCUS)) {
            RECT p = g_pill;
            InflateRect(&p, 2, 2);
            InvalidateRect(h, &p, FALSE);
        }
        /* everything else to the content panel, as the Web band does */
        return SendMessageA(GetParent(h), WM_COMMAND, w, l);
    }
    return DefWindowProcA(h, m, w, l);
}

/* The Address field: Enter goes. */
static LRESULT CALLBACK AddrProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_GETDLGCODE) return CallWindowProcA(g_addr_orig, h, m, w, l) | DLGC_WANTALLKEYS;
    if (m == WM_KEYDOWN && w == VK_RETURN) { gem_go(); return 0; }
    if (m == WM_CHAR && (w == '\r' || w == '\n')) return 0;
    return CallWindowProcA(g_addr_orig, h, m, w, l);
}

static HWND bar_button(HINSTANCE hi, int id, const char *label)
{
    HWND b = CreateWindowA("BUTTON", label, WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                           0, 0, TB_W, TB_H, g_bar, (HMENU)(INT_PTR)id, hi, NULL);
    WNDPROC old = (WNDPROC)SetWindowLongPtrA(b, GWLP_WNDPROC, (LONG_PTR)BarBtnProc);
    if (!g_btn_orig) g_btn_orig = old;
    SetPropA(b, "NavW31.KeepFont", (HANDLE)1);
    return b;
}

/* ------------------------------------------------------------------ */
/* The tab's entry points.                                             */
/* ------------------------------------------------------------------ */

static void show_controls(int cmd)
{
    if (g_bar) ShowWindow(g_bar, cmd);
    if (g_view) ShowWindow(g_view, cmd);
}

void gemini_module_activate(HWND content)
{
    HINSTANCE hi = (HINSTANCE)GetWindowLongPtrA(content, GWLP_HINSTANCE);
    g_content = content;
    if (g_created) {
        show_controls(SW_SHOW);
        status(cur_page() ? "Ready." : "Ready. Press Home, pick a site, or type a gemini:// address.");
        SetFocus(cur_page() ? g_view : g_addr);
        return;
    }
    {
        WNDCLASSA wc;
        memset(&wc, 0, sizeof wc);
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = ViewProc;
        wc.hInstance = hi;
        wc.hCursor = LoadCursor(NULL, IDC_IBEAM);
        wc.lpszClassName = GEMINI_VIEW_CLASS;
        RegisterClassA(&wc);
        wc.style = 0;
        wc.lpfnWndProc = BarProc;
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.lpszClassName = GEMINI_BAR_CLASS;
        RegisterClassA(&wc);
    }
    gv_init(&g_gv);
    g_bar = CreateWindowA(GEMINI_BAR_CLASS, "", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN,
                          0, 0, 400, BAR_H, content, NULL, hi, NULL);
    g_btn_back  = bar_button(hi, IDC_GEM_BACK,  "Back");
    g_btn_fwd   = bar_button(hi, IDC_GEM_FWD,   "Forward");
    g_btn_stop  = bar_button(hi, IDC_GEM_STOP,  "Stop");
    g_btn_home  = bar_button(hi, IDC_GEM_HOME,  "Home");
    g_btn_sites = bar_button(hi, IDC_GEM_SITES, "Sites");
    g_btn_goto  = bar_button(hi, IDC_GEM_GOTO,  "Go to...");
    g_btn_info  = bar_button(hi, IDC_GEM_INFO,  "Info");
    g_btn_ident = bar_button(hi, IDC_GEM_IDENT, "Identity");
    g_btn_go    = bar_button(hi, IDC_GEM_GO,    "Go");
    /* the Address field: no border of its own (the bar draws the pill) */
    g_addr = CreateWindowExA(0, "EDIT", GEMINI_HOME_URL, WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                             0, 0, 400, 22, g_bar, (HMENU)(INT_PTR)IDC_GEM_ADDR, hi, NULL);
    SetPropA(g_addr, "NavW31.KeepFont", (HANDLE)1);
    SendMessageW(g_addr, WM_SETFONT, (WPARAM)gm_font(15, FW_NORMAL, 0, 0), TRUE);
    g_addr_orig = (WNDPROC)SetWindowLongPtrA(g_addr, GWLP_WNDPROC, (LONG_PTR)AddrProc);
    /* the page: no WS_VSCROLL / WS_HSCROLL, so the Win 3.1 scroll bars are
     * not adopted; the tab draws its own slim ones */
    g_view = CreateWindowExA(0, GEMINI_VIEW_CLASS, "", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPCHILDREN,
                             0, 0, 200, 200, content, (HMENU)(INT_PTR)IDC_GEM_VIEW, hi, NULL);
    /* the 6x card: a child of the page, shown under a 6x answer */
    {
        WNDCLASSA wc;
        memset(&wc, 0, sizeof wc);
        wc.lpfnWndProc = CardProc;
        wc.hInstance = hi;
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.lpszClassName = GEMINI_CARD_CLASS;
        RegisterClassA(&wc);
    }
    g_card = CreateWindowExA(0, GEMINI_CARD_CLASS, "", WS_CHILD | WS_CLIPCHILDREN,
                             0, 0, CARD_W, CARD_H, g_view, NULL, hi, NULL);
    g_card_use    = gm_button(g_card, IDC_CARD_USE,    L"Use an identity...", GM_BTN_ONCARD | GM_BTN_PRIMARY);
    g_card_new    = gm_button(g_card, IDC_CARD_NEW,    L"New identity...",    GM_BTN_ONCARD);
    g_card_notnow = gm_button(g_card, IDC_CARD_NOTNOW, L"Not now",            GM_BTN_ONCARD);
    g_created = TRUE;
    update_buttons();
    status("Ready. Press Home, pick a site, or type a gemini:// address.");
    SetFocus(g_addr);
}

void gemini_module_deactivate(HWND content)
{
    (void)content;
    if (g_created) show_controls(SW_HIDE);
}

void gemini_module_resize(HWND content, int w, int h)
{
    int x, ty, px, pw, gx, sx;
    HWND b[8];
    int i;
    (void)content;
    if (!g_created) return;
    /* the bar spans the tab edge to edge; the page under it */
    MoveWindow(g_bar, 0, 0, w, BAR_H, TRUE);
    b[0] = g_btn_back; b[1] = g_btn_fwd; b[2] = g_btn_stop; b[3] = g_btn_home;
    b[4] = g_btn_sites; b[5] = g_btn_goto; b[6] = g_btn_info; b[7] = g_btn_ident;
    x = 12;
    ty = (BAR_H - TB_H) / 2;
    for (i = 0; i < 8; i++) { MoveWindow(b[i], x, ty, TB_W, TB_H, TRUE); x += TB_W + 2; }
    sx = w - 16 - 2 * SPIN_R - 6;
    gx = sx - 12 - GO_W;
    MoveWindow(g_btn_go, gx, (BAR_H - PILL_H) / 2, GO_W, PILL_H, TRUE);
    px = x + 16;
    pw = gx - 10 - px;
    if (pw < 120) pw = 120;
    SetRect(&g_pill, px, (BAR_H - PILL_H) / 2, px + pw, (BAR_H - PILL_H) / 2 + PILL_H);
    MoveWindow(g_addr, px + 16, (BAR_H - 22) / 2, pw - 32, 22, TRUE);
    InvalidateRect(g_bar, NULL, FALSE);
    MoveWindow(g_view, 0, BAR_H, w, h - BAR_H, TRUE);
    card_place();
}

BOOL gemini_module_on_command(HWND content, WPARAM wParam, LPARAM lParam)
{
    int id = LOWORD(wParam), notif = HIWORD(wParam);
    (void)content; (void)lParam;
    if (id == IDC_GEM_ADDR) return FALSE;
    if (notif != BN_CLICKED) return FALSE;
    switch (id) {
    case IDC_GEM_BACK:  gem_back();  break;
    case IDC_GEM_FWD:   gem_fwd();   break;
    case IDC_GEM_HOME:  gem_home();  break;
    case IDC_GEM_SITES: gem_sites(); return TRUE;
    case IDC_GEM_GOTO:  gem_goto();  break;
    case IDC_GEM_INFO:  gem_info();  break;
    case IDC_GEM_IDENT: gem_ident_menu(); return TRUE;
    case IDC_GEM_STOP:  gem_stop();  return TRUE;
    case IDC_GEM_GO:    gem_go();    break;
    default: return FALSE;
    }
    if (g_view && cur_page()) SetFocus(g_view);
    return TRUE;
}

BOOL gemini_module_has_unsaved(void) { return FALSE; }
