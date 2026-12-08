/*
 * dict_module.c - the Dictionary tab: look words up on a DICT server, or on
 * a Webster server.
 *
 * Navigator 2.1 (docs/2026-12-06_DICT_Phase2_Navigator_Client.md), laid out
 * in the spirit of the WAIS tab:
 *   Row 1: Site (picking one only fills Server and Port), Server, Port and
 *          the Connect/Disconnect toggle.
 *   Row 2: Word, Define (Enter in the box does the same) and Match.
 *   Row 3: Back and Forward, then the Dictionary and Strategy lists, filled
 *          by the server (SHOW DB, SHOW STRAT).
 *   Below: the answer. Each dictionary's title stands over its text, which
 *          is shown as served, wrapped to the pane; {cross-references} and
 *          matched headwords are links that look the word up.
 *
 * The wire (dict_client.c): every lookup is a connection of its own, as
 * the WAIS tab's are, so the server's silent idle limit never matters.
 * "Connected" means the lists came from this server and the fields are
 * locked to it.
 *
 * Connect first, then look up (operator, 2026-12-07,
 * docs/2026-12-07_Navigator_Dictionary_WAIS_DisabledField.md). Without a
 * connection only Protocol, Site, Server, Port and Connect can be used
 * (update_controls). The word stays in its gray box and is ready again at the
 * next connection, whatever the server or the protocol. A dict:// address is
 * the one lookup that connects by itself.
 *
 * Back and Forward look the word up again and return to the same place:
 * Navigator keeps no stored pages (operator, 2026-12-06).
 *
 * Webster mode (docs/2026-12-07_Webster_Phase4_Navigator_Mode.md), chosen in
 * the Protocol list at the head of row 1 as the Videotex tab's Format is:
 *   Row 1 gains Thesaurus; row 2 has Define, Complete, Endings and Spell;
 *   row 3 has the Cross References of the entry on the page, each a link.
 * The page, Back and Forward, and copying are the same ones. The protocol is
 * chosen without a connection, as the server is (operator, 2026-12-07); the
 * word stays, and each protocol keeps its own Server and Port. Here one connection
 * (g_ws) serves every lookup. It passes from the window to the worker and
 * back, so one thread at a time drives it, and webster_client.c opens it
 * again when the server has closed it meanwhile.
 * Thesaurus ticked, every lookup is made in the thesaurus; not ticked, in the
 * dictionary. It needs a connection. The first tick asks the server whether it has one (a few
 * seconds: yes is silence); after that the switch only says where the next
 * lookup goes. An entry in the history remembers its book, and Back and
 * Forward set the switch to it
 * (docs/2026-12-07_Webster_Phase6_Navigator_Thesaurus.md).
 *
 * Threads: one worker per lookup; it owns its DictJob until it posts
 * WM_DICT_DONE to the pane. At most one lookup is current (g_job); one that
 * was abandoned is freed when its message arrives.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * This file is part of Teletext Navigator.
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 */
#include "dict_client.h"          /* winsock2.h before windows.h */
#include "webster_client.h"
#include "dict_module.h"
#include "suite_shell.h"
#include "suite_w31.h"
#include "suite_sites.h"
#include "suite_clipboard.h"
#include "web_toolbar.h"
#include "glyph_text.h"
#include <windowsx.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define IDC_DICT_SITE      7201
#define IDC_DICT_SERVER    7202
#define IDC_DICT_PORT      7203
#define IDC_DICT_CONNECT   7204
#define IDC_DICT_WORD      7205
#define IDC_DICT_DEFINE    7206
#define IDC_DICT_MATCH     7207
#define IDC_DICT_BACK      7208
#define IDC_DICT_FWD       7209
#define IDC_DICT_DB        7210
#define IDC_DICT_STRAT     7211
#define IDC_DICT_PANE      7212
#define IDC_DICT_PROTO     7213
#define IDC_DICT_COMPLETE  7214
#define IDC_DICT_ENDINGS   7215
#define IDC_DICT_SPELL     7216
#define IDC_DICT_THES      7217
#define IDC_DICT_REFS      7218

#define DICT_PANE_CLASS    "NavDictPane"
#define DICT_REFS_CLASS    "NavDictRefs"
#define WM_DICT_STAGE      (WM_USER + 61)   /* w: stage, l: the job's serial */
#define WM_DICT_DONE       (WM_USER + 62)   /* l: the DictJob */
#define WM_DICT_FOCUS      (WM_USER + 63)   /* posted on activate: the shell takes the focus after it */

#define DICT_CONNECT_MS    15000
#define DICT_MARGIN        8
#define DICT_HIST_MAX      100

#define COL_LINK           RGB(0, 0, 255)         /* the Web tab's link */
#define COL_HEAD           RGB(0, 0, 0x80)
#define COL_SEL            RGB(0, 0, 0x80)

/* ------------------------------------------------------------------ */
/* Types                                                               */
/* ------------------------------------------------------------------ */

enum { MODE_DICT = 0, MODE_WEBSTER };                     /* the Protocol list, in its order */

/* REQ_LISTS connects. MATCH is DICT's; from ENDINGS on, Webster's. */
enum { REQ_LISTS = 0, REQ_DEFINE, REQ_MATCH, REQ_ENDINGS, REQ_COMPLETE, REQ_SPELL, REQ_INDEX };

typedef struct {
    int  kind;
    char word[DICT_WORD_MAX];
    char db[DICT_NAME_MAX];
    char strat[DICT_NAME_MAX];
    int  n;                        /* a dict:// address's nth result; 0 all */
    int  top;                      /* the first row on show when left */
    int  thesaurus;                /* Webster: the book it was looked up in */
} DictReq;

typedef struct {
    DictReq       req;
    char          host[256];
    int           port;
    int           want_lists;
    int           hist_to;         /* Back or Forward: the entry to land on; -1 a new one */
    LONG          serial;
    HWND          pane;
    dict_session *d;
    /* results */
    int           rc;
    int           lists_ok;
    dict_pairs    dbs, strats, matches;
    dict_defs     defs;
    int           near_words;      /* matches are the candidates for a word not found */
    /* Webster */
    int              mode;
    webster_session *w;            /* g_ws, lent to the worker */
    webster_reply    reply;
    int              fresh;        /* not connected yet when the job began */
    BOOL             probe;        /* first ask whether the server has a thesaurus */
    BOOL             thes_ok;      /* it has */
} DictJob;

enum { LINE_TEXT = 0, LINE_HEAD };

typedef struct { int start, len, link; } LinkSeg;
typedef struct {
    wchar_t *t;
    int      n;
    int      kind;
    int     *dx;                   /* each character's advance */
    LinkSeg *seg;
    int      nseg;
} DLine;
typedef struct { char db[DICT_NAME_MAX]; char *word; } DLink;
typedef struct { int line, start, len, indent; } DRow;

/* ------------------------------------------------------------------ */
/* State (UI thread)                                                   */
/* ------------------------------------------------------------------ */

static HWND g_content;
static HWND g_site_lbl, g_site, g_server_lbl, g_server, g_port_lbl, g_port, g_toggle;
static HWND g_word_lbl, g_word, g_define, g_match;
static HWND g_nav, g_back, g_fwd, g_db_lbl, g_db, g_strat_lbl, g_strat;
static HWND g_proto_lbl, g_proto;
static HWND g_complete, g_endings, g_spell, g_thes, g_refs_lbl, g_refs;     /* Webster mode */
static HWND g_pane;
static int  g_mode = MODE_DICT;
static char g_kept_host[2][300], g_kept_port[2][16];       /* Server and Port of the other protocol */
static BOOL g_created, g_shown, g_filling;
static BOOL g_answer;              /* the pane shows a lookup, not the list of dictionaries */
#define CTX_COPY_ADDRESS 100
static BOOL g_url_fill;            /* the lookup came from an address: show its names in the lists */
static WNDPROC g_word_old;

static BOOL       g_connected;
static char       g_host[256];
static int        g_port_no;
static dict_pairs g_dbs, g_strats;

static DictJob   *g_job;
static LONG       g_serial;
static webster_session *g_ws;      /* Webster: the connection, while no job has it */
static BOOL       g_thes_there;    /* this server has a thesaurus: it has been asked */
static BOOL       g_aside;         /* the pane shows a server's message; Back returns to the entry left */

static DictReq    g_hist[DICT_HIST_MAX];
static int        g_hist_n, g_hist_pos = -1;

static DLine  *g_lines;
static int     g_nlines, g_cap_lines;
static DLink  *g_links;
static int     g_nlinks, g_cap_links;
static DRow   *g_rows;
static int     g_nrows, g_cap_rows;
static int     g_top, g_row_h = 20, g_cell = 10;
static HFONT   g_font, g_font_bold;

static BOOL    g_sel;
static int     g_sel_al, g_sel_ac, g_sel_ll, g_sel_lc;   /* anchor, lead: line, character */
static BOOL    g_drag;
static int     g_press_link = -1;
static POINT   g_press_pt;
static int     g_focus_link = -1, g_hover_link = -1;

static char **g_ref;               /* the cross-references on show */
static RECT  *g_ref_rc;            /* where each is, the strip unscrolled */
static int    g_nref, g_ref_rows, g_ref_top, g_ref_focus = -1, g_ref_press = -1;

static void dict_go(const DictReq *r, int hist_to);
static int  sites_tab(void) { return g_mode == MODE_WEBSTER ? SITES_TAB_WEBSTER : SITES_TAB_DICT; }

/* ------------------------------------------------------------------ */
/* Helpers                                                             */
/* ------------------------------------------------------------------ */

static void status(const char *s) { if (g_shown) suite_set_status(s); }

static wchar_t *to_wide(const char *s, int n, int *out_n)
{
    int      wn = n ? MultiByteToWideChar(CP_UTF8, 0, s, n, NULL, 0) : 0;
    wchar_t *w = (wchar_t *)malloc(((size_t)wn + 1) * sizeof *w);
    if (!w) { *out_n = 0; return NULL; }
    if (wn) MultiByteToWideChar(CP_UTF8, 0, s, n, w, wn);
    w[wn] = 0;
    *out_n = wn;
    return w;
}

/* UTF-8 to the code page of the status line and the lists. 0 when some
 * letter has no place in it. */
static int to_ansi(const char *s, char *out, int cap)
{
    int      n;
    BOOL     lost = FALSE;
    wchar_t *w = to_wide(s, (int)strlen(s), &n);
    out[0] = '\0';
    if (!w) return 0;
    if (n >= cap) n = cap - 1;
    n = n ? WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, w, n, out, cap - 1, NULL, &lost) : 0;
    out[n > 0 ? n : 0] = '\0';
    free(w);
    return !lost;
}

/* The word as a status line names it: in quotes, or "this word" when the
 * status line has no letters for it (Greek, on a Western Windows). */
static void quoted(const char *word, char *out, size_t cap)
{
    char a[DICT_WORD_MAX];
    if (to_ansi(word, a, sizeof a)) _snprintf(out, cap, "\"%s\"", a);
    else                            _snprintf(out, cap, "this word");
    out[cap - 1] = '\0';
}

static const char *db_title(const char *name)
{
    int i;
    for (i = 0; i < g_dbs.n; i++)
        if (strcmp(g_dbs.v[i].name, name) == 0 && g_dbs.v[i].title[0]) return g_dbs.v[i].title;
    return name;
}

/* ------------------------------------------------------------------ */
/* The answer as a document: lines, the links in them, then rows       */
/* ------------------------------------------------------------------ */

static void doc_clear(void)
{
    int i;
    for (i = 0; i < g_nlines; i++) { free(g_lines[i].t); free(g_lines[i].dx); free(g_lines[i].seg); }
    for (i = 0; i < g_nlinks; i++) free(g_links[i].word);
    g_nlines = g_nlinks = g_nrows = 0;
    g_top = 0;
    g_sel = g_drag = FALSE;
    g_press_link = g_focus_link = g_hover_link = -1;
}

static DLine *doc_line(int kind, const char *s, int n)
{
    DLine   *l;
    int      wn, i, o = 0;
    wchar_t *w, *x;
    if (g_nlines == g_cap_lines) {
        int   nc = g_cap_lines ? g_cap_lines * 2 : 256;
        void *p = realloc(g_lines, (size_t)nc * sizeof *g_lines);
        if (!p) return NULL;
        g_lines = (DLine *)p; g_cap_lines = nc;
    }
    w = to_wide(s, n, &wn);
    if (!w) return NULL;
    x = (wchar_t *)malloc(((size_t)wn * 8 + 1) * sizeof *x);
    if (!x) { free(w); return NULL; }
    /* tabs run to the next multiple of eight; other controls are not shown */
    for (i = 0; i < wn; i++) {
        if (w[i] == L'\t') { do x[o++] = L' '; while (o % 8); }
        else if (w[i] >= 32 && w[i] != 0x7F) x[o++] = w[i];
    }
    x[o] = 0;
    free(w);
    l = &g_lines[g_nlines++];
    memset(l, 0, sizeof *l);
    l->kind = kind; l->t = x; l->n = o;
    return l;
}

static void doc_text(int kind, const char *s) { doc_line(kind, s, (int)strlen(s)); }

static int doc_link(const char *db, const wchar_t *w, int n)
{
    char    word[DICT_WORD_MAX];
    wchar_t buf[DICT_WORD_MAX + 1];
    if (n <= 0 || n > DICT_WORD_MAX) return -1;
    wmemcpy(buf, w, (size_t)n); buf[n] = 0;
    if (dict_word_prepare(buf, word, sizeof word) != DICT_WORD_OK) return -1;
    if (g_nlinks == g_cap_links) {
        int   nc = g_cap_links ? g_cap_links * 2 : 128;
        void *p = realloc(g_links, (size_t)nc * sizeof *g_links);
        if (!p) return -1;
        g_links = (DLink *)p; g_cap_links = nc;
    }
    _snprintf(g_links[g_nlinks].db, DICT_NAME_MAX - 1, "%s", db);
    g_links[g_nlinks].db[DICT_NAME_MAX - 1] = '\0';
    g_links[g_nlinks].word = _strdup(word);
    if (!g_links[g_nlinks].word) return -1;
    return g_nlinks++;
}

static void line_seg(DLine *l, int start, int len, int link)
{
    void *p;
    if (len <= 0 || link < 0) return;
    p = realloc(l->seg, (size_t)(l->nseg + 1) * sizeof *l->seg);
    if (!p) return;
    l->seg = (LinkSeg *)p;
    l->seg[l->nseg].start = start; l->seg[l->nseg].len = len; l->seg[l->nseg].link = link;
    l->nseg++;
}

/* {Cross-references} from line first on: a pair of braces, which may run
 * on to the next line or two. The braces stay, as served; what is between
 * them becomes the link, a line break read as one blank. Web addresses in
 * braces (FOLDOC has some) are not words and stay plain. */
static void doc_cross_refs(int first, const char *scope)
{
    int li = first, c = 0;
    while (li < g_nlines) {
        wchar_t w[DICT_WORD_MAX + 1];
        int     n = 0, el, ec, ok = 0, k, link;
        while (c < g_lines[li].n && g_lines[li].t[c] != L'{') c++;
        if (c >= g_lines[li].n) { li++; c = 0; continue; }
        el = li; ec = c + 1;
        while (el < g_nlines && el <= li + 2) {
            const DLine *l = &g_lines[el];
            if (ec >= l->n) {                              /* the line ends inside */
                if (n && n < DICT_WORD_MAX && w[n - 1] != L' ') w[n++] = L' ';
                el++; ec = 0;
                if (el >= g_nlines || g_lines[el].n == 0) break;   /* a blank line ends it */
                while (ec < g_lines[el].n && g_lines[el].t[ec] == L' ') ec++;
                continue;
            }
            if (l->t[ec] == L'}') { ok = 1; break; }
            if (l->t[ec] == L'{' || n >= DICT_WORD_MAX) break;
            w[n++] = l->t[ec++];
        }
        w[n] = 0;
        if (!ok || !n || wcsstr(w, L"://")) { c++; continue; }
        {   /* dict.tw writes {word|label}: the word is what to look up */
            wchar_t *bar = wcschr(w, L'|');
            if (bar && bar > w) { *bar = 0; n = (int)(bar - w); }
        }
        link = doc_link(scope, w, n);
        for (k = li; k <= el && link >= 0; k++) {
            int a = k == li ? c + 1 : 0, b = k == el ? ec : g_lines[k].n;
            while (a < b && g_lines[k].t[a] == L' ') a++;
            line_seg(&g_lines[k], a, b - a, link);
        }
        li = el; c = ec + 1;
    }
}

static void doc_defs(const dict_defs *d, const char *scope, int nth)
{
    const char *last = NULL;
    int i, first;
    if (nth < 1 || nth > d->n) nth = 0;
    for (i = 0; i < d->n; i++) {
        const char *p = d->v[i].text;
        if (nth && i != nth - 1) continue;
        if (g_nlines) doc_text(LINE_TEXT, "");
        if (!last || strcmp(last, d->v[i].db) != 0) {
            doc_text(LINE_HEAD, d->v[i].title);
            last = d->v[i].db;
        }
        first = g_nlines;
        while (*p) {
            const char *e = strchr(p, '\n');
            int n = e ? (int)(e - p) : (int)strlen(p);
            doc_line(LINE_TEXT, p, n);
            p += n + (e != NULL);
        }
        while (g_nlines > first + 1 && g_lines[g_nlines - 1].n == 0)     /* blank lines at the end */
            free(g_lines[--g_nlines].t);
        doc_cross_refs(first, scope);
    }
}

static void doc_matches(const dict_pairs *m, int nth)
{
    const char *last = NULL;
    int i;
    if (nth < 1 || nth > m->n) nth = 0;
    for (i = 0; i < m->n; i++) {
        DLine *l;
        char   row[DICT_WORD_MAX * 2];
        if (nth && i != nth - 1) continue;
        if (!last || strcmp(last, m->v[i].name) != 0) {
            if (g_nlines) doc_text(LINE_TEXT, "");
            last = m->v[i].name;
            doc_text(LINE_HEAD, db_title(last));
        }
        _snprintf(row, sizeof row, "  %s", m->v[i].title);
        row[sizeof row - 1] = '\0';
        l = doc_line(LINE_TEXT, row, (int)strlen(row));
        if (l) line_seg(l, 2, l->n - 2, doc_link(m->v[i].name, l->t + 2, l->n - 2));
    }
}

static void doc_lists(void)
{
    char s[400];
    int i;
    _snprintf(s, sizeof s, "The dictionaries on %s", g_host);
    s[sizeof s - 1] = '\0';
    doc_text(LINE_HEAD, s);
    for (i = 0; i < g_dbs.n; i++) {
        if (strcmp(g_dbs.v[i].name, "--exit--") == 0) continue;
        _snprintf(s, sizeof s, "  %s", db_title(g_dbs.v[i].name));
        s[sizeof s - 1] = '\0';
        doc_text(LINE_TEXT, s);
    }
}

static void row_add(int line, int start, int len, int indent)
{
    if (g_nrows == g_cap_rows) {
        int   nc = g_cap_rows ? g_cap_rows * 2 : 512;
        void *p = realloc(g_rows, (size_t)nc * sizeof *g_rows);
        if (!p) return;
        g_rows = (DRow *)p; g_cap_rows = nc;
    }
    g_rows[g_nrows].line = line; g_rows[g_nrows].start = start;
    g_rows[g_nrows].len = len;   g_rows[g_nrows].indent = indent;
    g_nrows++;
}

static int pane_page(void)
{
    RECT r;
    int  n;
    GetClientRect(g_pane, &r);
    n = (r.bottom - 2 * 4) / g_row_h;
    return n < 1 ? 1 : n;
}

static void pane_bar(void)
{
    SCROLLINFO si;
    int max_top = g_nrows - pane_page();
    if (max_top < 0) max_top = 0;
    if (g_top > max_top) g_top = max_top;
    if (g_top < 0) g_top = 0;
    memset(&si, 0, sizeof si);
    si.cbSize = sizeof si;
    si.fMask  = SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL;
    si.nMax   = g_nrows > 0 ? g_nrows - 1 : 0;
    si.nPage  = (UINT)pane_page();
    si.nPos   = g_top;
    SetScrollInfo(g_pane, SB_VERT, &si, TRUE);
}

/* Break the lines into rows for the pane's width: at a blank where there
 * is one, the rest set under the line's own indent. */
static void pane_layout(void)
{
    RECT r;
    HDC  dc;
    int  i, avail, keep_line = 0, keep_start = 0;
    if (!g_pane) return;
    if (g_top > 0 && g_top < g_nrows) { keep_line = g_rows[g_top].line; keep_start = g_rows[g_top].start; }
    GetClientRect(g_pane, &r);
    avail = r.right - 2 * DICT_MARGIN;
    if (avail < 10 * g_cell) avail = 10 * g_cell;
    dc = GetDC(g_pane);
    g_nrows = 0;
    for (i = 0; i < g_nlines; i++) {
        DLine *l = &g_lines[i];
        int    s = 0, ind = 0, lead = 0;
        if (!l->dx && l->n) {
            HGDIOBJ old = SelectObject(dc, l->kind == LINE_HEAD ? g_font_bold : g_font);
            l->dx = (int *)malloc((size_t)l->n * sizeof(int));
            if (l->dx) gt_advances(dc, l->t, l->n, l->dx);
            SelectObject(dc, old);
        }
        if (!l->n || !l->dx) { row_add(i, 0, 0, 0); continue; }
        while (lead < l->n && l->t[lead] == L' ') lead++;
        while (s < l->n) {
            int x = ind, e = s, cut = -1;
            while (e < l->n && x + l->dx[e] <= avail) {
                x += l->dx[e];
                if (l->t[e] == L' ' && e > s && e > lead) cut = e;
                e++;
            }
            if (e >= l->n) { row_add(i, s, l->n - s, ind); break; }
            if (l->t[e] == L' ') cut = e;
            if (cut > s) {
                row_add(i, s, cut - s, ind);
                s = cut;
                while (s < l->n && l->t[s] == L' ') s++;
            } else {                                       /* one long word */
                if (e == s) e = s + 1;
                row_add(i, s, e - s, ind);
                s = e;
            }
            ind = lead * g_cell;
            if (ind > avail / 2) ind = avail / 2;
        }
    }
    ReleaseDC(g_pane, dc);
    if (keep_line || keep_start) {
        for (i = 0; i < g_nrows; i++)
            if (g_rows[i].line > keep_line ||
                (g_rows[i].line == keep_line && g_rows[i].start + g_rows[i].len > keep_start)) break;
        g_top = i;
    }
    pane_bar();
    InvalidateRect(g_pane, NULL, FALSE);
}

static void pane_scroll_to(int top)
{
    int old = g_top;
    g_top = top;
    pane_bar();
    if (g_top != old) InvalidateRect(g_pane, NULL, FALSE);
}

/* ------------------------------------------------------------------ */
/* Pane: painting, hit testing, selection                              */
/* ------------------------------------------------------------------ */

static void sel_range(int *l1, int *c1, int *l2, int *c2)
{
    if (g_sel_al < g_sel_ll || (g_sel_al == g_sel_ll && g_sel_ac <= g_sel_lc)) {
        *l1 = g_sel_al; *c1 = g_sel_ac; *l2 = g_sel_ll; *c2 = g_sel_lc;
    } else {
        *l1 = g_sel_ll; *c1 = g_sel_lc; *l2 = g_sel_al; *c2 = g_sel_ac;
    }
}

static int char_selected(int line, int c)
{
    int l1, c1, l2, c2;
    if (!g_sel) return 0;
    sel_range(&l1, &c1, &l2, &c2);
    if (line < l1 || line > l2) return 0;
    if (line == l1 && c < c1) return 0;
    if (line == l2 && c >= c2) return 0;
    return 1;
}

static int link_at_char(const DLine *l, int c)
{
    int i;
    for (i = 0; i < l->nseg; i++)
        if (c >= l->seg[i].start && c < l->seg[i].start + l->seg[i].len) return l->seg[i].link;
    return -1;
}

static void paint_row(HDC dc, const DRow *r, int y, int right)
{
    DLine *l = &g_lines[r->line];
    int    i = r->start, end = r->start + r->len, x = DICT_MARGIN + r->indent;
    SelectObject(dc, l->kind == LINE_HEAD ? g_font_bold : g_font);
    while (i < end) {
        int      j, w = 0, link = link_at_char(l, i), sel = char_selected(r->line, i);
        COLORREF fg;
        for (j = i; j < end && link_at_char(l, j) == link && char_selected(r->line, j) == sel; j++)
            w += l->dx[j];
        if (sel || (link >= 0 && link == g_focus_link)) {
            RECT   b = { x, y, x + w, y + g_row_h };
            HBRUSH h = CreateSolidBrush(COL_SEL);
            FillRect(dc, &b, h);
            DeleteObject(h);
            fg = RGB(255, 255, 255);
        } else {
            fg = link >= 0 ? COL_LINK : (l->kind == LINE_HEAD ? COL_HEAD : RGB(0, 0, 0));
        }
        SetTextColor(dc, fg);
        gt_text_out(dc, x, y + 1, l->t + i, j - i);
        if (link >= 0) {
            TEXTMETRICW tm;
            RECT   u;
            HBRUSH h = CreateSolidBrush(fg);
            GetTextMetricsW(dc, &tm);
            u.left = x; u.right = x + w; u.top = y + 1 + tm.tmAscent + 2; u.bottom = u.top + 1;
            FillRect(dc, &u, h);
            DeleteObject(h);
        }
        x += w;
        i = j;
    }
    if (l->kind == LINE_HEAD && end == l->n) {            /* a rule under the title */
        RECT u = { DICT_MARGIN, y + g_row_h - 1, right - DICT_MARGIN, y + g_row_h };
        FillRect(dc, &u, (HBRUSH)GetStockObject(GRAY_BRUSH));
    }
}

static void pane_paint(HWND h)
{
    PAINTSTRUCT ps;
    HDC         dc = BeginPaint(h, &ps), mem;
    HBITMAP     bmp;
    HGDIOBJ     ob, of;
    RECT        r;
    int         i;
    GetClientRect(h, &r);
    mem = CreateCompatibleDC(dc);
    bmp = CreateCompatibleBitmap(dc, r.right > 0 ? r.right : 1, r.bottom > 0 ? r.bottom : 1);
    ob  = SelectObject(mem, bmp);
    of  = SelectObject(mem, g_font);
    FillRect(mem, &r, (HBRUSH)GetStockObject(WHITE_BRUSH));
    SetBkMode(mem, TRANSPARENT);
    if (g_nlines == 0 && !g_connected) {
        static const char hint[] = "Click here to connect to the dictionary server.";
        RECT t = r;
        int  top;
        w31_draw_power_watermark(mem, &r);
        top = w31_power_watermark_text_top(&r);
        t.top = top >= 0 ? top : r.bottom / 2;
        SelectObject(mem, g_hFontUI);
        SetTextColor(mem, RGB(0x80, 0x80, 0x80));
        DrawTextA(mem, hint, -1, &t, DT_CENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    for (i = g_top; i < g_nrows; i++) {
        int y = 4 + (i - g_top) * g_row_h;
        if (y >= r.bottom) break;
        paint_row(mem, &g_rows[i], y, r.right);
    }
    BitBlt(dc, ps.rcPaint.left, ps.rcPaint.top, ps.rcPaint.right - ps.rcPaint.left,
           ps.rcPaint.bottom - ps.rcPaint.top, mem, ps.rcPaint.left, ps.rcPaint.top, SRCCOPY);
    SelectObject(mem, of);
    SelectObject(mem, ob);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(h, &ps);
}

/* The character nearest a point; *link is the link exactly under it. */
static void pane_hit(int x, int y, int *line, int *ch, int *link)
{
    int    ri = y >= 4 ? g_top + (y - 4) / g_row_h : g_top, px, c;
    DRow  *r;
    DLine *l;
    *line = 0; *ch = 0; *link = -1;
    if (g_nrows == 0) return;
    if (ri >= g_nrows) { *line = g_nlines - 1; *ch = g_lines[g_nlines - 1].n; return; }
    r = &g_rows[ri];
    l = &g_lines[r->line];
    *line = r->line;
    px = DICT_MARGIN + r->indent;
    for (c = r->start; c < r->start + r->len; c++) {
        if (x < px + l->dx[c]) {
            if (x >= px) *link = link_at_char(l, c);
            if (x > px + l->dx[c] / 2) c++;
            break;
        }
        px += l->dx[c];
    }
    *ch = c;
}

static void pane_copy(void)
{
    int      l1, c1, l2, c2, i;
    size_t   n = 1, o = 0;
    wchar_t *t;
    if (!g_sel) return;
    sel_range(&l1, &c1, &l2, &c2);
    for (i = l1; i <= l2; i++) n += (size_t)g_lines[i].n + 2;
    t = (wchar_t *)malloc(n * sizeof *t);
    if (!t) return;
    for (i = l1; i <= l2; i++) {
        int a = i == l1 ? c1 : 0, b = i == l2 ? c2 : g_lines[i].n;
        if (b > a) { wmemcpy(t + o, g_lines[i].t + a, (size_t)(b - a)); o += (size_t)(b - a); }
        if (i < l2) { t[o++] = L'\r'; t[o++] = L'\n'; }
    }
    t[o] = 0;
    suite_clipboard_put_wtext(g_pane, t);
    free(t);
}

/* The lookup on the pane as a dict:// address (RFC 2229 section 5), on the
 * clipboard. It opens again from the Gopher and Web tabs. */
static BOOL pane_has_address(void)
{
    return g_mode == MODE_DICT && g_answer && g_nlines > 0 && g_hist_pos >= 0 && g_host[0];
}

static void pane_copy_address(void)
{
    dict_url       u;
    char           s[DICT_WORD_MAX * 3 + DICT_NAME_MAX * 6 + 300];
    const DictReq *r;
    if (!pane_has_address()) return;
    r = &g_hist[g_hist_pos];
    memset(&u, 0, sizeof u);
    strcpy(u.host, g_host);
    u.port     = g_port_no;
    u.is_match = r->kind == REQ_MATCH;
    strcpy(u.word, r->word);
    strcpy(u.db, r->db);
    strcpy(u.strat, r->strat);
    u.n = r->n;
    if (dict_url_build(&u, s, sizeof s) && suite_clipboard_put_text(g_pane, s)) status("Address copied.");
    else status("The address could not be copied.");
}

static int pane_menu(HWND h, int x, int y)
{
    HMENU m = CreatePopupMenu();
    int   cmd;
    if (!m) return 0;
    AppendMenuA(m, MF_STRING | (g_sel ? 0u : (UINT)MF_GRAYED), SUITE_CTX_COPY, "Copy\tCtrl+C");
    AppendMenuA(m, MF_STRING | (g_nlines > 0 ? 0u : (UINT)MF_GRAYED), SUITE_CTX_SELECT_ALL, "Select All\tCtrl+A");
    AppendMenuA(m, MF_SEPARATOR, 0, NULL);
    AppendMenuA(m, MF_STRING | (pane_has_address() ? 0u : (UINT)MF_GRAYED), CTX_COPY_ADDRESS, "Copy Address");
    cmd = (int)w31_track_popup(m, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, x, y, h);
    DestroyMenu(m);
    return cmd;
}

static void pane_select_all(void)
{
    if (!g_nlines) return;
    g_sel = TRUE;
    g_sel_al = g_sel_ac = 0;
    g_sel_ll = g_nlines - 1;
    g_sel_lc = g_lines[g_nlines - 1].n;
    InvalidateRect(g_pane, NULL, FALSE);
}

static void link_say(int link)
{
    char s[DICT_WORD_MAX + 64], w[DICT_WORD_MAX + 4];
    if (link < 0 || link >= g_nlinks) return;
    quoted(g_links[link].word, w, sizeof w);
    _snprintf(s, sizeof s, "Define %s", w);
    s[sizeof s - 1] = '\0';
    status(s);
}

static void define_word(const char *word, const char *db)
{
    DictReq r;
    if (strlen(word) >= sizeof r.word) return;
    memset(&r, 0, sizeof r);
    r.kind = REQ_DEFINE;
    strcpy(r.word, word);
    strcpy(r.db, db);
    strcpy(r.strat, ".");
    dict_go(&r, -1);
}

static void link_follow(int link)
{
    if (link < 0 || link >= g_nlinks) return;
    define_word(g_links[link].word, g_links[link].db);
}

/* Give a link the keyboard's bar and bring it into view. */
static void link_focus(int link)
{
    int i, j;
    if (link < 0 || link >= g_nlinks) return;
    g_focus_link = link;
    for (i = 0; i < g_nrows; i++) {
        const DRow  *r = &g_rows[i];
        const DLine *l = &g_lines[r->line];
        for (j = 0; j < l->nseg; j++)
            if (l->seg[j].link == link && l->seg[j].start < r->start + r->len &&
                l->seg[j].start + l->seg[j].len > r->start) break;
        if (j < l->nseg) break;
    }
    if (i < g_nrows) {
        if (i < g_top) pane_scroll_to(i);
        else if (i >= g_top + pane_page()) pane_scroll_to(i - pane_page() + 1);
    }
    link_say(link);
    InvalidateRect(g_pane, NULL, FALSE);
}

/* ------------------------------------------------------------------ */
/* Webster: the Cross References strip                                 */
/* ------------------------------------------------------------------ */

#define REF_ROW 22

/* Set the words in rows, left to right. More rows than the strip has room
 * for bring a scroll bar, whose WM_SIZE lays them out again beside it. */
static void refs_layout(void)
{
    RECT       c;
    HDC        dc;
    HGDIOBJ    old;
    SCROLLINFO si;
    int        i, x = 6, row = 0, page;
    if (!g_refs) return;
    GetClientRect(g_refs, &c);
    dc  = GetDC(g_refs);
    old = SelectObject(dc, g_hFontUI ? (HGDIOBJ)g_hFontUI : GetStockObject(ANSI_VAR_FONT));
    for (i = 0; i < g_nref; i++) {
        SIZE z;
        GetTextExtentPoint32A(dc, g_ref[i], (int)strlen(g_ref[i]), &z);
        if (x > 6 && x + z.cx + 6 > c.right) { x = 6; row++; }
        SetRect(&g_ref_rc[i], x, row * REF_ROW, x + z.cx + 4, (row + 1) * REF_ROW);
        x += z.cx + 4 + 16;
    }
    SelectObject(dc, old);
    ReleaseDC(g_refs, dc);
    g_ref_rows = g_nref ? row + 1 : 0;
    page = c.bottom / REF_ROW;
    if (page < 1) page = 1;
    if (g_ref_top > g_ref_rows - page) g_ref_top = g_ref_rows - page;
    if (g_ref_top < 0) g_ref_top = 0;
    memset(&si, 0, sizeof si);
    si.cbSize = sizeof si;
    si.fMask  = SIF_RANGE | SIF_PAGE | SIF_POS;
    si.nMax   = g_ref_rows > 0 ? g_ref_rows - 1 : 0;
    si.nPage  = (UINT)page;
    si.nPos   = g_ref_top;
    SetScrollInfo(g_refs, SB_VERT, &si, TRUE);
    InvalidateRect(g_refs, NULL, FALSE);
}

static void refs_clear(void)
{
    int i;
    for (i = 0; i < g_nref; i++) free(g_ref[i]);
    free(g_ref); free(g_ref_rc);
    g_ref = NULL; g_ref_rc = NULL;
    g_nref = g_ref_top = 0;
    g_ref_focus = g_ref_press = -1;
    refs_layout();
}

/* Takes the words over from the reply. */
static void refs_take(webster_reply *r)
{
    refs_clear();
    if (!r->nwords) return;
    g_ref_rc = (RECT *)calloc((size_t)r->nwords, sizeof *g_ref_rc);
    if (!g_ref_rc) return;
    g_ref = r->words; g_nref = r->nwords;
    r->words = NULL;  r->nwords = 0;
    refs_layout();
}

static void refs_scroll_to(int top)
{
    g_ref_top = top;
    refs_layout();
}

static int refs_hit(int x, int y)
{
    POINT p;
    int   i;
    p.x = x; p.y = y - 2 + g_ref_top * REF_ROW;
    for (i = 0; i < g_nref; i++) if (PtInRect(&g_ref_rc[i], p)) return i;
    return -1;
}

static void refs_say(int i)
{
    char s[WEBSTER_WORD_MAX + 32];
    if (i < 0 || i >= g_nref || g_job) return;
    _snprintf(s, sizeof s, "Define \"%s\"", g_ref[i]);
    s[sizeof s - 1] = '\0';
    status(s);
}

static void refs_focus(int i)
{
    RECT c;
    int  row, page;
    if (i < 0 || i >= g_nref) return;
    g_ref_focus = i;
    GetClientRect(g_refs, &c);
    page = c.bottom / REF_ROW > 0 ? c.bottom / REF_ROW : 1;
    row  = g_ref_rc[i].top / REF_ROW;
    if (row < g_ref_top) g_ref_top = row;
    else if (row >= g_ref_top + page) g_ref_top = row - page + 1;
    refs_layout();
    refs_say(i);
}

static void refs_follow(int i)
{
    char w[WEBSTER_WORD_MAX];
    if (i < 0 || i >= g_nref || strlen(g_ref[i]) >= sizeof w) return;
    strcpy(w, g_ref[i]);           /* the answer replaces the strip */
    define_word(w, "");
}

static void refs_paint(HWND h)
{
    PAINTSTRUCT ps;
    HDC         dc = BeginPaint(h, &ps), mem = CreateCompatibleDC(dc);
    RECT        c;
    HBITMAP     bmp;
    HGDIOBJ     ob, of;
    TEXTMETRICA tm;
    int         i;
    GetClientRect(h, &c);
    bmp = CreateCompatibleBitmap(dc, c.right > 0 ? c.right : 1, c.bottom > 0 ? c.bottom : 1);
    ob  = SelectObject(mem, bmp);
    of  = SelectObject(mem, g_hFontUI ? (HGDIOBJ)g_hFontUI : GetStockObject(ANSI_VAR_FONT));
    FillRect(mem, &c, IsWindowEnabled(h) ? (HBRUSH)GetStockObject(WHITE_BRUSH) : g_w31_br_face);
    SetBkMode(mem, TRANSPARENT);
    GetTextMetricsA(mem, &tm);
    for (i = 0; i < g_nref; i++) {
        RECT     r = g_ref_rc[i], u;
        BOOL     on = i == g_ref_focus && GetFocus() == h;
        COLORREF fg = on ? RGB(255, 255, 255) : COL_LINK;
        HBRUSH   b;
        OffsetRect(&r, 0, 2 - g_ref_top * REF_ROW);
        if (r.bottom <= 0 || r.top >= c.bottom) continue;
        if (on) { b = CreateSolidBrush(COL_SEL); FillRect(mem, &r, b); DeleteObject(b); }
        SetTextColor(mem, fg);
        TextOutA(mem, r.left + 2, r.top + (REF_ROW - tm.tmHeight) / 2, g_ref[i], (int)strlen(g_ref[i]));
        SetRect(&u, r.left + 2, r.top + (REF_ROW - tm.tmHeight) / 2 + tm.tmAscent + 1, r.right - 2, 0);
        u.bottom = u.top + 1;
        b = CreateSolidBrush(fg); FillRect(mem, &u, b); DeleteObject(b);
    }
    BitBlt(dc, 0, 0, c.right, c.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, of);
    SelectObject(mem, ob);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(h, &ps);
}

static void esc_pressed(void);

static LRESULT CALLBACK RefsProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    static int said = -1;
    int        i;
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT:      refs_paint(h); return 0;
    case WM_ENABLE:     InvalidateRect(h, NULL, FALSE); return 0;
    case WM_SIZE:       refs_layout(); return 0;
    case WM_GETDLGCODE: {
        MSG    *q = (MSG *)l;
        LRESULT r = DLGC_WANTARROWS;
        if (q && q->message == WM_KEYDOWN &&
            (q->wParam == VK_RETURN || (q->wParam == VK_ESCAPE && g_job))) r |= DLGC_WANTMESSAGE;
        return r;
    }
    case WM_SETFOCUS:   if (g_ref_focus < 0) refs_focus(0); InvalidateRect(h, NULL, FALSE); return 0;
    case WM_KILLFOCUS:  InvalidateRect(h, NULL, FALSE); return 0;
    case WM_KEYDOWN:
        switch (w) {
        case VK_LEFT:  case VK_UP:   refs_focus(g_ref_focus - 1); break;
        case VK_RIGHT: case VK_DOWN: refs_focus(g_ref_focus + 1); break;
        case VK_HOME:   refs_focus(0); break;
        case VK_END:    refs_focus(g_nref - 1); break;
        case VK_RETURN: refs_follow(g_ref_focus); break;
        case VK_TAB:    SetFocus(GetKeyState(VK_SHIFT) < 0 ? g_word : g_pane); break;
        case VK_ESCAPE: esc_pressed(); break;
        }
        return 0;
    case WM_MOUSEWHEEL: refs_scroll_to(g_ref_top - GET_WHEEL_DELTA_WPARAM(w) / WHEEL_DELTA); return 0;
    case WM_VSCROLL:
        switch (LOWORD(w)) {
        case SB_LINEUP:   case SB_PAGEUP:   refs_scroll_to(g_ref_top - 1); break;
        case SB_LINEDOWN: case SB_PAGEDOWN: refs_scroll_to(g_ref_top + 1); break;
        case SB_TOP:      refs_scroll_to(0); break;
        case SB_BOTTOM:   refs_scroll_to(g_ref_rows); break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: refs_scroll_to(HIWORD(w)); break;
        }
        return 0;
    case WM_LBUTTONDOWN:
        g_ref_press = refs_hit(GET_X_LPARAM(l), GET_Y_LPARAM(l));
        if (g_ref_press >= 0) g_ref_focus = g_ref_press;
        SetFocus(h);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_LBUTTONUP:
        i = refs_hit(GET_X_LPARAM(l), GET_Y_LPARAM(l));
        if (i >= 0 && i == g_ref_press) { g_ref_press = -1; refs_follow(i); }
        return 0;
    case WM_MOUSEMOVE:
        i = refs_hit(GET_X_LPARAM(l), GET_Y_LPARAM(l));
        if (i != said) { said = i; refs_say(i); }
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT) {
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(h, &p);
            SetCursor(LoadCursor(NULL, refs_hit(p.x, p.y) >= 0 ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
    }
    return DefWindowProcA(h, m, w, l);
}

/* ------------------------------------------------------------------ */
/* Lookups                                                             */
/* ------------------------------------------------------------------ */

static void job_free(DictJob *j)
{
    if (!j) return;
    dict_free(j->d);
    dict_pairs_free(&j->dbs);
    dict_pairs_free(&j->strats);
    dict_pairs_free(&j->matches);
    dict_defs_free(&j->defs);
    webster_free(j->w);
    webster_reply_free(&j->reply);
    free(j);
}

/* Webster: one command on the standing connection. rc is 0 or an error. */
static void job_run_webster(DictJob *j)
{
    static const char *const verb[] = { NULL, "DEFINE", NULL, "ENDINGS", "COMPLETE", "SPELL", NULL };
    if (j->fresh) {
        PostMessageA(j->pane, WM_DICT_STAGE, 1, (LPARAM)j->serial);
        j->rc = webster_connect(j->w, j->host, j->port, DICT_CONNECT_MS);
        if (j->rc != 0) return;
    }
    if (j->probe) {                                       /* has this server a thesaurus? */
        PostMessageA(j->pane, WM_DICT_STAGE, 3, (LPARAM)j->serial);
        j->rc = webster_probe_thesaurus(j->w, &j->reply);
        if (j->rc < 0 || j->reply.kind != WEBSTER_NOTHING) return;
        j->thes_ok = TRUE;
    }
    if (j->req.kind == REQ_LISTS || j->req.kind == REQ_INDEX) return;
    PostMessageA(j->pane, WM_DICT_STAGE, 2, (LPARAM)j->serial);
    j->rc = webster_ask(j->w, j->req.thesaurus, verb[j->req.kind], j->req.word, &j->reply);
}

static void job_run(DictJob *j)
{
    int m;
    PostMessageA(j->pane, WM_DICT_STAGE, 1, (LPARAM)j->serial);
    j->rc = dict_connect(j->d, j->host, j->port, DICT_CONNECT_MS);
    if (j->rc != 220) return;
    j->rc = 250;
    if (j->want_lists) {
        j->rc = dict_show_db(j->d, &j->dbs);
        if (j->rc != 250) return;
        m = dict_show_strat(j->d, &j->strats);     /* a server may offer none */
        if (m < 0) { j->rc = m; return; }
        j->lists_ok = 1;
    }
    if (j->req.kind == REQ_LISTS) return;
    PostMessageA(j->pane, WM_DICT_STAGE, 2, (LPARAM)j->serial);
    if (j->req.kind == REQ_MATCH) {
        j->rc = dict_match(j->d, j->req.db, j->req.strat, j->req.word, &j->matches);
        return;
    }
    j->rc = dict_define(j->d, j->req.db, j->req.word, &j->defs);
    if (j->rc == 552) {                            /* not there: the nearest headwords */
        m = dict_match(j->d, j->req.db, ".", j->req.word, &j->matches);
        if (m == 552) m = dict_match(j->d, j->req.db, "prefix", j->req.word, &j->matches);
        if (m == 250) j->near_words = 1;
        else if (m < 0) j->rc = m;
    }
}

static DWORD WINAPI job_thread(LPVOID arg)
{
    DictJob *j = (DictJob *)arg;
    if (j->mode == MODE_WEBSTER) {
        job_run_webster(j);
    } else {
        job_run(j);
        if (j->rc >= 0) dict_quit(j->d);
    }
    if (!PostMessageA(j->pane, WM_DICT_DONE, 0, (LPARAM)j)) job_free(j);
    return 0;
}

/* Where the keyboard belongs: the word, selected, so that Enter looks it up
 * and typing replaces it. Without a connection Connect, which Enter presses:
 * a word typed at the gray box by habit must not land in Server. */
static void focus_home(void)
{
    if (g_connected) { SetFocus(g_word); SendMessageA(g_word, EM_SETSEL, 0, -1); }
    else             SetFocus(g_toggle);
}

/* The two states. Without a connection: Protocol, Site, Server, Port and
 * Connect. With one, or while it is being made, those are locked (but the
 * toggle); with one: the word, the lookups and the lists. */
static void update_controls(void)
{
    HWND   lookup[] = { g_word, g_define, g_match, g_db, g_strat, g_complete, g_endings, g_spell, g_thes, g_refs };
    HWND   had = GetFocus();
    BOOL   busy = g_job != NULL;
    size_t i;
    EnableWindow(g_proto,  !g_connected && !busy);
    EnableWindow(g_site,   !g_connected && !busy);
    EnableWindow(g_server, !g_connected && !busy);
    EnableWindow(g_port,   !g_connected && !busy);
    for (i = 0; i < sizeof lookup / sizeof lookup[0]; i++) EnableWindow(lookup[i], g_connected);
    w31_toggle_set(g_toggle, g_connected || busy);
    EnableWindow(g_back, g_hist_pos > 0 || (g_aside && g_hist_pos == 0));
    EnableWindow(g_fwd,  g_hist_pos >= 0 && g_hist_pos < g_hist_n - 1);
    if (g_shown && had && IsChild(g_content, had) && !IsWindowEnabled(had)) SetFocus(g_toggle);
    InvalidateRect(g_pane, NULL, FALSE);
}

/* A connection has just been made: the word can be used at once. Not when
 * the reader is elsewhere, in a dialog or another program. */
static void now_connected(void)
{
    HWND f = GetFocus();
    if (g_shown && f && IsChild(g_content, f)) focus_home();
}

/* Read Server and Port. 0 and a status line when they are not usable. */
static int read_server(char *host, size_t cap, int *port)
{
    char h[300], p[16], *s = h, *e;
    GetWindowTextA(g_server, h, sizeof h);
    GetWindowTextA(g_port, p, sizeof p);
    while (*s == ' ') s++;
    e = s + strlen(s);
    while (e > s && e[-1] == ' ') *--e = '\0';
    if (!*s || strlen(s) >= cap || strpbrk(s, " \t/:\"")) {
        status("Type the name of a dictionary server under Server.");
        return 0;
    }
    *port = atoi(p);
    if (*port < 1 || *port > 65535) { status("The port is a number from 1 to 65535."); return 0; }
    strcpy(host, s);
    return 1;
}

static BOOL thes_ticked(void)      { return SendMessageA(g_thes, BM_GETCHECK, 0, 0) == BST_CHECKED; }
static void thes_tick(BOOL on)     { SendMessageA(g_thes, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0); }

static void dict_go(const DictReq *r, int hist_to)
{
    DictJob *j;
    HANDLE   t;
    if (g_job) { status("The dictionary is busy: press Esc to cancel."); return; }
    j = (DictJob *)calloc(1, sizeof *j);
    if (!j) { status("Out of memory."); return; }
    if (g_connected) { strcpy(j->host, g_host); j->port = g_port_no; }
    else if (!read_server(j->host, sizeof j->host, &j->port)) { free(j); return; }
    j->mode = g_mode;
    if (g_mode == MODE_WEBSTER) {
        if (!g_connected) { webster_free(g_ws); g_ws = NULL; }
        j->fresh = g_ws == NULL;                          /* after Esc, too: a session is stopped for good */
        j->w     = g_ws ? g_ws : webster_new();
        g_ws     = NULL;
    } else {
        j->d = dict_new();
    }
    if (!j->d && !j->w) { free(j); status("Out of memory."); return; }
    j->req        = *r;
    if (g_mode == MODE_WEBSTER && r->kind != REQ_INDEX) {
        if (hist_to >= 0) thes_tick(r->thesaurus);         /* Back, Forward: the entry's own book */
        else              j->req.thesaurus = thes_ticked();
    }
    j->probe      = g_mode == MODE_WEBSTER && (r->kind == REQ_INDEX || (j->req.thesaurus && !g_thes_there));
    j->want_lists = !g_connected;
    j->hist_to    = hist_to;
    j->serial     = ++g_serial;
    j->pane       = g_pane;
    if (r->kind != REQ_LISTS && r->kind != REQ_INDEX) {
        int      n;
        wchar_t *w = to_wide(r->word, (int)strlen(r->word), &n);
        if (w) { SetWindowTextW(g_word, w); free(w); }
        SendMessageA(g_word, EM_SETSEL, 0, -1);
    }
    if (g_hist_pos >= 0 && g_nlines && !g_aside) g_hist[g_hist_pos].top = g_top;
    g_job = j;
    update_controls();
    t = CreateThread(NULL, 0, job_thread, j, 0, NULL);
    if (!t) { g_job = NULL; job_free(j); update_controls(); status("Out of memory."); return; }
    CloseHandle(t);
}

/* Leave the running lookup: its thread stops at once and its message,
 * when it comes, only frees it. */
static void cancel_job(void)
{
    if (!g_job) return;
    if (g_job->mode == MODE_WEBSTER) webster_abort(g_job->w);
    else                             dict_abort(g_job->d);
    if (g_job->req.kind == REQ_INDEX) thes_tick(FALSE);    /* not known after all */
    g_job = NULL;
    g_url_fill = FALSE;
    update_controls();
}

static int combo_add(HWND c, const char *utf8, int data)
{
    int      n;
    LRESULT  k;
    wchar_t *w = to_wide(utf8, (int)strlen(utf8), &n);
    if (!w) return CB_ERR;
    k = SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)w);
    free(w);
    if (k >= 0) SendMessageA(c, CB_SETITEMDATA, (WPARAM)k, (LPARAM)data);
    return (int)k;
}

/* The fixed entries first (item data -1 the default, -2 "!"), then the
 * server's own in its order (item data the index in g_dbs or g_strats). */
static void fill_combos(void)
{
    int  i;
    char s[400];
    SendMessageA(g_db, CB_RESETCONTENT, 0, 0);
    SendMessageA(g_strat, CB_RESETCONTENT, 0, 0);
    combo_add(g_db, "All dictionaries (*)", -1);
    combo_add(g_db, "The first that has the word (!)", -2);
    for (i = 0; i < g_dbs.n; i++) {
        const char *t = db_title(g_dbs.v[i].name);
        int         j;
        if (strcmp(g_dbs.v[i].name, "--exit--") == 0) continue;     /* dict.org's divider */
        /* a title is not an identity (dict.mova.org has three called
         * "mech"): where two are alike, the name tells them apart */
        for (j = 0; j < g_dbs.n; j++)
            if (j != i && strcmp(t, db_title(g_dbs.v[j].name)) == 0) break;
        if (j < g_dbs.n) {
            _snprintf(s, sizeof s, "%s (%s)", t, g_dbs.v[i].name);
            s[sizeof s - 1] = '\0';
            t = s;
        }
        combo_add(g_db, t, i);
    }
    combo_add(g_strat, "The server's own (.)", -1);
    for (i = 0; i < g_strats.n; i++) {
        _snprintf(s, sizeof s, "%s: %s", g_strats.v[i].name, g_strats.v[i].title);
        s[sizeof s - 1] = '\0';
        combo_add(g_strat, s, i);
    }
    SendMessageA(g_db, CB_SETDROPPEDWIDTH, 480, 0);
    SendMessageA(g_strat, CB_SETDROPPEDWIDTH, 400, 0);
    SendMessageA(g_db, CB_SETCURSEL, 0, 0);
    SendMessageA(g_strat, CB_SETCURSEL, 0, 0);
}

static void combo_value(HWND c, const dict_pairs *p, const char *first, char *out)
{
    LRESULT     k = SendMessageA(c, CB_GETCURSEL, 0, 0);
    int         d = k == CB_ERR ? -1 : (int)SendMessageA(c, CB_GETITEMDATA, (WPARAM)k, 0);
    const char *v = first;
    if (d == -2) v = "!";
    else if (d >= 0 && d < p->n) v = p->v[d].name;
    _snprintf(out, DICT_NAME_MAX - 1, "%s", v);
    out[DICT_NAME_MAX - 1] = '\0';
}

/* Show a dictionary or strategy by its name, if the list has it. */
static void combo_show(HWND c, const dict_pairs *p, const char *first, const char *name)
{
    int i, n = (int)SendMessageA(c, CB_GETCOUNT, 0, 0);
    for (i = 0; i < n; i++) {
        int d = (int)SendMessageA(c, CB_GETITEMDATA, (WPARAM)i, 0);
        if ((d == -1 && !strcmp(name, first)) || (d == -2 && !strcmp(name, "!")) ||
            (d >= 0 && d < p->n && !strcmp(p->v[d].name, name))) {
            SendMessageA(c, CB_SETCURSEL, (WPARAM)i, 0);
            return;
        }
    }
}

static void history_add(const DictReq *r)
{
    if (g_hist_pos + 1 >= DICT_HIST_MAX) {
        memmove(g_hist, g_hist + 1, (DICT_HIST_MAX - 1) * sizeof g_hist[0]);
        g_hist_pos--;
    }
    g_hist[++g_hist_pos] = *r;
    g_hist[g_hist_pos].top = 0;
    g_hist_n = g_hist_pos + 1;
}

/* The answer on the pane, and its status line in s. */
static void show_answer(DictJob *j, char *s, size_t cap)
{
    char w[DICT_WORD_MAX + 4];
    quoted(j->req.word, w, sizeof w);
    doc_clear();
    g_answer = j->req.kind != REQ_LISTS;
    if (j->req.kind == REQ_LISTS) {
        doc_lists();
        _snprintf(s, cap, "Connected to %s. Type a word and press Enter.", g_host);
    } else if (j->rc == 250 && j->req.kind == REQ_DEFINE) {
        int n = j->defs.n;
        doc_defs(&j->defs, j->req.db, j->req.n);
        if (j->req.n > n)
            _snprintf(s, cap, "Define: Done (the address asks for definition %d of %s; there %s %d)",
                      j->req.n, w, n == 1 ? "is" : "are", n);
        else if (j->req.n)
            _snprintf(s, cap, "Define: Done (definition %d of %d of %s)", j->req.n, n, w);
        else
            _snprintf(s, cap, "Define: Done (%d definition%s of %s)", n, n == 1 ? "" : "s", w);
    } else if (j->rc == 250) {
        doc_matches(&j->matches, j->req.n);
        _snprintf(s, cap, "Match: Done (%d headword%s)", j->matches.n, j->matches.n == 1 ? "" : "s");
    } else {
        char u[DICT_WORD_MAX + 64];
        _snprintf(u, sizeof u, j->req.kind == REQ_DEFINE ? "No definition of \"%s\"."
                                                         : "No headword matches \"%s\".", j->req.word);
        u[sizeof u - 1] = '\0';
        doc_text(LINE_TEXT, u);
        if (j->near_words) {
            doc_text(LINE_TEXT, "");
            doc_text(LINE_TEXT, "Did you mean:");
            doc_matches(&j->matches, 0);
        }
        _snprintf(s, cap, "%s: no match for %s", j->req.kind == REQ_DEFINE ? "Define" : "Match", w);
    }
    s[cap - 1] = '\0';
}

/* An answered lookup takes its place in the history. Returns the row to show
 * it from. */
static int history_land(const DictJob *j)
{
    g_aside = FALSE;
    if (j->hist_to >= 0 && j->hist_to < g_hist_n) {
        g_hist_pos = j->hist_to;
        return g_hist[g_hist_pos].top;
    }
    history_add(&j->req);
    return 0;
}

/* Words of a Webster list, each a link. */
static void doc_words(const webster_reply *r)
{
    int i;
    for (i = 0; i < r->nwords; i++) {
        char   row[WEBSTER_WORD_MAX + 4];
        DLine *l;
        _snprintf(row, sizeof row, "  %s", r->words[i]);
        row[sizeof row - 1] = '\0';
        l = doc_line(LINE_TEXT, row, (int)strlen(row));
        if (l) line_seg(l, 2, l->n - 2, doc_link("", l->t + 2, l->n - 2));
    }
}

static void doc_sayf(int kind, const char *fmt, const char *word)
{
    char s[DICT_WORD_MAX + 100];
    _snprintf(s, sizeof s, fmt, word);
    s[sizeof s - 1] = '\0';
    doc_text(kind, s);
}

/* What the server has to say, on the page. It is not an entry: Back returns
 * to the one that was there. */
static void webster_says(DictJob *j, char *s, size_t cap)
{
    if (!g_aside && g_hist_pos >= 0 && g_nlines) g_hist[g_hist_pos].top = g_top;
    doc_clear();
    refs_clear();
    g_aside = TRUE;
    doc_text(LINE_HEAD, j->host);
    doc_text(LINE_TEXT, j->reply.text ? j->reply.text : "");
    pane_layout();
    _snprintf(s, cap, "%s: %s", j->host, j->reply.text ? j->reply.text : "");
}

/* A thesaurus entry begins with its word on a line of its own, which the
 * heading has said already: the text after it. Where a second entry follows
 * (Father and father), those lines tell them apart and stay. */
static const char *after_root(const char *text, const char *word)
{
    size_t      n = strlen(word);
    const char *p = text;
    int         entries = 0;
    while (*p) {
        const char *e = strchr(p, '\n');
        if (!e) break;
        if ((size_t)(e - p) == n && _strnicmp(p, word, n) == 0 && e[1] == '\n') entries++;
        p = e + 1;
    }
    if (entries == 1 && _strnicmp(text, word, n) == 0 && text[n] == '\n') return text + n + 2;
    return text;
}

/* A definition or a list, on the page, and its status line in s. */
static void webster_page(DictJob *j, char *s, size_t cap)
{
    const char    *w = j->req.word;
    webster_reply *r = &j->reply;
    int            n = r->nwords, top, thes = j->req.thesaurus;
    doc_clear();
    refs_clear();
    switch (r->kind) {
    case WEBSTER_DEFINITION: {
        const char *p = r->text;
        if (thes) {
            doc_sayf(LINE_HEAD, "Words related to \"%s\"", w);
            p = after_root(p, w);
        } else {
            doc_text(LINE_HEAD, w);
        }
        while (*p) {
            const char *e = strchr(p, '\n');
            int k = e ? (int)(e - p) : (int)strlen(p);
            doc_line(LINE_TEXT, p, k);
            p += k + (e != NULL);
        }
        if (n) _snprintf(s, cap, "Define: Done (\"%s\", %d cross-reference%s)", w, n, n == 1 ? "" : "s");
        else   _snprintf(s, cap, "Define: Done (\"%s\")", w);
        refs_take(r);
        break;
    }
    case WEBSTER_WILD:
        doc_sayf(n ? LINE_HEAD : LINE_TEXT, n ? "Words that fit \"%s\"" : "No word fits \"%s\".", w);
        doc_words(r);
        if (n) _snprintf(s, cap, "Define: Done (%d word%s listed)", n, n == 1 ? "" : "s");
        else   _snprintf(s, cap, "Define: no match for \"%s\"", w);
        break;
    case WEBSTER_MATCHES:
        doc_sayf(n ? LINE_HEAD : LINE_TEXT, n ? "Words that begin with \"%s\"" : "No word begins with \"%s\".", w);
        doc_words(r);
        if (n) _snprintf(s, cap, "Endings: Done (%d word%s listed)", n, n == 1 ? "" : "s");
        else   _snprintf(s, cap, "Endings: no match for \"%s\"", w);
        break;
    default:                                              /* SPELLING, in answer to Define or Spell */
        if (j->req.kind == REQ_SPELL &&
            (r->kind == WEBSTER_CORRECT || (n == 1 && _stricmp(r->words[0], w) == 0))) {
            doc_sayf(LINE_TEXT, "\"%s\" is spelled correctly.", w);
            doc_text(LINE_TEXT, "");
            doc_words(r);
            _snprintf(s, cap, "Spell: \"%s\" is correct", w);
            break;
        }
        doc_sayf(LINE_TEXT, thes ? "\"%s\" is not in the thesaurus." :
                            j->req.kind == REQ_SPELL ? "\"%s\" is not in the dictionary."
                                                     : "No definition of \"%s\".", w);
        if (n) {
            doc_text(LINE_TEXT, "");
            doc_text(LINE_TEXT, "Did you mean:");
            doc_words(r);
        }
        _snprintf(s, cap, "%s: no match for \"%s\"", j->req.kind == REQ_SPELL ? "Spell" : "Define", w);
    }
    top = history_land(j);
    pane_layout();
    pane_scroll_to(top);
}

/* Complete answers in the Word box and on the status line; the page stays. */
static void webster_complete(DictJob *j, char *s, size_t cap)
{
    const webster_reply *r = &j->reply;
    if (r->kind == WEBSTER_COMPLETION) {
        int n = (int)strlen(r->words[0]);
        SetWindowTextA(g_word, r->words[0]);
        SendMessageA(g_word, EM_SETSEL, (WPARAM)n, n);
        SetFocus(g_word);
        _snprintf(s, cap, "Complete: \"%s\". Press Enter to define it.", r->words[0]);
    } else if (r->count == 0) {
        _snprintf(s, cap, "Complete: no word begins with \"%s\"", j->req.word);
    } else {
        _snprintf(s, cap, "Complete: \"%s\" could be any of %d words. Choose Endings to see them.",
                  j->req.word, r->count);
    }
}

static void job_done_webster(DictJob *j)
{
    char s[DICT_WORD_MAX + 300];
    int  kind = j->reply.kind;
    BOOL was = g_connected;
    s[0] = '\0';
    if (j->rc < 0) {
        _snprintf(s, sizeof s, "%s: %s", j->host, webster_message(j->rc));
        if (j->req.kind == REQ_INDEX) thes_tick(FALSE);
    } else {
        if (!g_connected) {
            strcpy(g_host, j->host);
            g_port_no   = j->port;
            g_connected = TRUE;
        }
        g_answer = FALSE;                                  /* no dict:// address for it */
        if (j->probe) g_thes_there = j->thes_ok;
        if (j->reply.refused || (j->probe && !j->thes_ok)) {
            g_thes_there = FALSE;                          /* ticked always means the thesaurus */
            thes_tick(FALSE);
        }
        if (kind == WEBSTER_ERROR || kind == WEBSTER_FATAL)
            webster_says(j, s, sizeof s);
        else if (j->req.kind == REQ_LISTS)
            _snprintf(s, sizeof s, "Connected to %s. Type a word and press Enter.", g_host);
        else if (j->req.kind == REQ_INDEX)
            _snprintf(s, sizeof s, "The thesaurus is selected.");
        else if (kind == WEBSTER_COMPLETION || kind == WEBSTER_AMBIGUOUS)
            webster_complete(j, s, sizeof s);
        else
            webster_page(j, s, sizeof s);
    }
    s[sizeof s - 1] = '\0';
    if (g_connected) { g_ws = j->w; j->w = NULL; }         /* for the next lookup */
    update_controls();
    if (!was && g_connected) now_connected();
    status(s);
    job_free(j);
}

static void job_done(DictJob *j)
{
    char s[DICT_WORD_MAX + 300];
    BOOL was = g_connected;
    if (j != g_job) { job_free(j); return; }          /* abandoned */
    g_job = NULL;
    if (j->mode == MODE_WEBSTER) { job_done_webster(j); return; }
    if (j->lists_ok) {
        if (_stricmp(g_host, j->host) != 0 || g_port_no != j->port) {
            g_hist_n = 0; g_hist_pos = -1; j->hist_to = -1;
        }
        dict_pairs_free(&g_dbs);
        dict_pairs_free(&g_strats);
        g_dbs = j->dbs;       memset(&j->dbs, 0, sizeof j->dbs);
        g_strats = j->strats; memset(&j->strats, 0, sizeof j->strats);
        strcpy(g_host, j->host);
        g_port_no = j->port;
        g_connected = TRUE;
        fill_combos();
    }
    if (g_url_fill && g_connected) {
        combo_show(g_db, &g_dbs, "*", j->req.db);
        combo_show(g_strat, &g_strats, ".", j->req.strat);
    }
    g_url_fill = FALSE;
    if (j->rc == 250 || j->rc == 552) {
        int top = 0;
        show_answer(j, s, sizeof s);
        if (j->req.kind != REQ_LISTS) top = history_land(j);
        pane_layout();
        pane_scroll_to(top);
    } else {
        _snprintf(s, sizeof s, "%s: %s", j->host, dict_message(j->rc));
        s[sizeof s - 1] = '\0';
    }
    update_controls();
    if (!was && g_connected) now_connected();
    status(s);
    job_free(j);
}

/* ------------------------------------------------------------------ */
/* Commands                                                            */
/* ------------------------------------------------------------------ */

static void on_lookup(int kind)
{
    wchar_t w[DICT_WORD_MAX * 2];
    DictReq r;
    if (!g_connected) return;                             /* a lookup never connects */
    memset(&r, 0, sizeof r);
    r.kind = kind;
    w[0] = 0;
    GetWindowTextW(g_word, w, (int)(sizeof w / sizeof w[0]));
    if (g_mode == MODE_WEBSTER) {
        switch (webster_word_prepare(w, r.word, sizeof r.word)) {
        case WEBSTER_WORD_EMPTY:   status("Type a word first."); return;
        case WEBSTER_WORD_REFUSED: status("A word cannot contain line breaks."); return;
        case WEBSTER_WORD_LONG:    status("That is too long for a word."); return;
        case WEBSTER_WORD_SCRIPT:  status("Webster knows English letters only. For other alphabets, choose DICT."); return;
        }
        dict_go(&r, -1);
        return;
    }
    switch (dict_word_prepare(w, r.word, sizeof r.word)) {
    case DICT_WORD_EMPTY:   status("Type a word first."); return;
    case DICT_WORD_REFUSED: status("A word cannot contain quotation marks or line breaks."); return;
    case DICT_WORD_LONG:    status("That is too long for a word."); return;
    }
    combo_value(g_db, &g_dbs, "*", r.db);
    combo_value(g_strat, &g_strats, ".", r.strat);
    dict_go(&r, -1);
}

static void on_connect(void)
{
    DictReq r;
    char    h[600];
    GetWindowTextA(g_server, h, sizeof h);
    if (_strnicmp(h, "dict://", 7) == 0) { dict_module_open_url(h); return; }   /* a pasted address */
    memset(&r, 0, sizeof r);
    r.kind = REQ_LISTS;
    dict_go(&r, -1);
}

/* The Thesaurus box has been clicked; it is disabled without a connection. */
static void on_thesaurus(void)
{
    DictReq r;
    BOOL    on = thes_ticked();
    if (!g_connected) { thes_tick(FALSE); return; }
    if (g_job) {                                          /* one command at a time */
        thes_tick(!on);
        status("The dictionary is busy: press Esc to cancel.");
        return;
    }
    if (!on || g_thes_there) {            /* the next lookup takes it along */
        status(on ? "The thesaurus is selected." : "The dictionary is selected.");
        return;
    }
    memset(&r, 0, sizeof r);
    r.kind = REQ_INDEX;
    dict_go(&r, -1);
    if (!g_job) thes_tick(FALSE);                         /* not asked after all */
}

static void on_disconnect(const char *say)
{
    cancel_job();
    webster_free(g_ws);
    g_ws = NULL;
    g_aside = g_thes_there = FALSE;
    refs_clear();
    thes_tick(FALSE);
    g_connected = FALSE;
    g_hist_n = 0; g_hist_pos = -1;
    doc_clear();
    pane_layout();
    update_controls();
    status(say);
}

static void site_sync(void)
{
    char h[300], p[16];
    if (g_filling) return;
    GetWindowTextA(g_server, h, sizeof h);
    GetWindowTextA(g_port, p, sizeof p);
    SendMessageA(g_site, CB_SETCURSEL, (WPARAM)suite_sites_find(sites_tab(), h, atoi(p)), 0);
}

static void fill_server(const char *host, int port)
{
    char p[16];
    _snprintf(p, sizeof p, "%d", port);
    g_filling = TRUE;
    SetWindowTextA(g_server, host);
    SetWindowTextA(g_port, p);
    g_filling = FALSE;
    site_sync();
}

static void fill_site(int k)
{
    int count;
    const suite_site_t *t = suite_sites_table(sites_tab(), &count);
    suite_site_addr_t a;
    if (t && k >= 0 && k < count && suite_sites_parse(t[k].address, &a) == SITES_OK)
        fill_server(a.host, a.port);
}

/* Show the controls of the protocol in use, with the tab itself. */
static void mode_show(void)
{
    BOOL on = g_shown, web = g_mode == MODE_WEBSTER;
    HWND d[] = { g_match, g_db_lbl, g_db, g_strat_lbl, g_strat };
    HWND w[] = { g_complete, g_endings, g_spell, g_thes, g_refs_lbl, g_refs };
    size_t i;
    for (i = 0; i < sizeof d / sizeof d[0]; i++) ShowWindow(d[i], on && !web ? SW_SHOW : SW_HIDE);
    for (i = 0; i < sizeof w / sizeof w[0]; i++) ShowWindow(w[i], on && web ? SW_SHOW : SW_HIDE);
}

static void mode_set(int mode)
{
    RECT r;
    if (mode == g_mode || (mode != MODE_DICT && mode != MODE_WEBSTER)) return;
    on_disconnect("");
    g_host[0] = '\0';
    GetWindowTextA(g_server, g_kept_host[g_mode], sizeof g_kept_host[0]);
    GetWindowTextA(g_port, g_kept_port[g_mode], sizeof g_kept_port[0]);
    g_mode = mode;
    SendMessageA(g_proto, CB_SETCURSEL, (WPARAM)mode, 0);
    SendMessageA(g_site, CB_RESETCONTENT, 0, 0);
    suite_sites_fill_combo(g_site, sites_tab());
    if (g_kept_host[mode][0]) fill_server(g_kept_host[mode], atoi(g_kept_port[mode]));
    else                      fill_site(0);
    mode_show();
    GetClientRect(g_content, &r);
    dict_module_resize(g_content, r.right, r.bottom);
    update_controls();
    status(mode == MODE_WEBSTER ? "Webster: one dictionary, port 2627" : "DICT: many dictionaries, port 2628");
}

void dict_module_open_url(const char *url)
{
    dict_url u;
    DictReq  r;
    int      rc = dict_url_parse(url, &u);
    suite_set_active_module(SUITE_ID_BTN_DICT);
    if (!g_created) return;
    if (rc != DICT_URL_OK) {
        status(rc == DICT_URL_WORD  ? "The address holds a word with a quotation mark or a line break: not looked up." :
               rc == DICT_URL_LOGIN ? "The address asks for a login, which the Dictionary does not use." :
                                      "That is not a dictionary address.");
        return;
    }
    mode_set(MODE_DICT);
    cancel_job();
    if (g_connected && (_stricmp(g_host, u.host) != 0 || g_port_no != u.port)) on_disconnect("");
    if (!g_connected) fill_server(u.host, u.port);
    memset(&r, 0, sizeof r);
    r.kind = !u.word[0] ? REQ_LISTS : u.is_match ? REQ_MATCH : REQ_DEFINE;
    strcpy(r.word, u.word);
    strcpy(r.db, u.db);
    strcpy(r.strat, u.strat);
    r.n = u.n;
    g_url_fill = u.word[0] != '\0';
    if (r.kind == REQ_LISTS && g_connected) return;       /* already there */
    dict_go(&r, -1);
}

/* ------------------------------------------------------------------ */
/* Window procedures                                                   */
/* ------------------------------------------------------------------ */

static void esc_pressed(void)
{
    if (!g_job) return;
    cancel_job();
    status("Cancelled.");
}

static void pane_key_scroll(WPARAM k)
{
    switch (k) {
    case VK_UP:    pane_scroll_to(g_top - 1); break;
    case VK_DOWN:  pane_scroll_to(g_top + 1); break;
    case VK_PRIOR: pane_scroll_to(g_top - pane_page()); break;
    case VK_NEXT:  pane_scroll_to(g_top + pane_page()); break;
    case VK_HOME:  pane_scroll_to(0); break;
    case VK_END:   pane_scroll_to(g_nrows); break;
    }
}

static LRESULT CALLBACK WordSub(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_GETDLGCODE) {
        MSG    *q = (MSG *)l;
        LRESULT b = CallWindowProcW(g_word_old, h, m, w, l);
        if (q && q->message == WM_KEYDOWN &&
            (q->wParam == VK_RETURN || q->wParam == VK_UP || q->wParam == VK_DOWN ||
             q->wParam == VK_PRIOR || q->wParam == VK_NEXT || (q->wParam == VK_ESCAPE && g_job)))
            return b | DLGC_WANTMESSAGE;
        return b;
    }
    if (m == WM_KEYDOWN) {
        switch (w) {
        case VK_RETURN: on_lookup(REQ_DEFINE); return 0;
        case VK_ESCAPE: esc_pressed(); return 0;
        case VK_UP: case VK_DOWN: case VK_PRIOR: case VK_NEXT: pane_key_scroll(w); return 0;
        case VK_TAB:       /* Webster: Word, the cross-references, the page */
            if (g_mode != MODE_WEBSTER) break;
            SetFocus(g_nref ? g_refs : g_pane);
            return 0;
        }
    }
    if (m == WM_CHAR && (w == '\r' || w == 27 || (w == '\t' && g_mode == MODE_WEBSTER))) return 0;
    return CallWindowProcW(g_word_old, h, m, w, l);
}

static LRESULT CALLBACK PaneProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    int line, ch, link;
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT:      pane_paint(h); return 0;
    case WM_SIZE:       pane_layout(); return 0;
    case WM_DICT_STAGE:
        if (g_job && g_job->serial == (LONG)l) {
            char s[DICT_WORD_MAX + 300], a[DICT_WORD_MAX + 4];
            quoted(g_job->req.word, a, sizeof a);
            if (w == 1) _snprintf(s, sizeof s, "Connecting to %s...", g_job->host);
            else if (w == 3) _snprintf(s, sizeof s, "Asking %s for its thesaurus...", g_job->host);
            else        _snprintf(s, sizeof s, "%s %s...",
                                  g_job->req.kind == REQ_MATCH ? "Matching" : "Looking up", a);
            s[sizeof s - 1] = '\0';
            status(s);
        }
        return 0;
    case WM_DICT_DONE:  job_done((DictJob *)l); return 0;
    case WM_DICT_FOCUS:
        if (g_shown) focus_home();
        return 0;
    case WM_GETDLGCODE: {
        MSG    *q = (MSG *)l;
        LRESULT r = DLGC_WANTARROWS;
        if (q && q->message == WM_KEYDOWN) {
            if (q->wParam == VK_RETURN || q->wParam == VK_ESCAPE) r |= DLGC_WANTMESSAGE;
            /* Tab walks the links, then moves on as everywhere else */
            if (q->wParam == VK_TAB && g_nlinks) {
                int next = g_focus_link + (GetKeyState(VK_SHIFT) < 0 ? -1 : 1);
                if (next >= 0 && next < g_nlinks) r |= DLGC_WANTMESSAGE;
            }
        }
        return r;
    }
    case WM_KILLFOCUS:
        if (g_focus_link >= 0) { g_focus_link = -1; InvalidateRect(h, NULL, FALSE); }
        return 0;
    case WM_KEYDOWN:
        if (GetKeyState(VK_CONTROL) < 0) {
            if (w == 'C') { pane_copy(); return 0; }
            if (w == 'A') { pane_select_all(); return 0; }
        }
        switch (w) {
        case VK_TAB:    link_focus(g_focus_link + (GetKeyState(VK_SHIFT) < 0 ? -1 : 1)); return 0;
        case VK_RETURN: link_follow(g_focus_link); return 0;
        case VK_ESCAPE: esc_pressed(); return 0;
        case VK_BACK:   dict_module_on_command(g_content, MAKEWPARAM(IDC_DICT_BACK, BN_CLICKED), (LPARAM)g_back); return 0;
        }
        pane_key_scroll(w);
        return 0;
    case WM_MOUSEWHEEL:
        pane_scroll_to(g_top - GET_WHEEL_DELTA_WPARAM(w) * 3 / WHEEL_DELTA);
        return 0;
    case WM_VSCROLL: {
        SCROLLINFO si;
        switch (LOWORD(w)) {
        case SB_LINEUP:   pane_scroll_to(g_top - 1); break;
        case SB_LINEDOWN: pane_scroll_to(g_top + 1); break;
        case SB_PAGEUP:   pane_scroll_to(g_top - pane_page()); break;
        case SB_PAGEDOWN: pane_scroll_to(g_top + pane_page()); break;
        case SB_TOP:      pane_scroll_to(0); break;
        case SB_BOTTOM:   pane_scroll_to(g_nrows); break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION:
            memset(&si, 0, sizeof si);
            si.cbSize = sizeof si; si.fMask = SIF_TRACKPOS;
            GetScrollInfo(h, SB_VERT, &si);
            pane_scroll_to(si.nTrackPos);
            break;
        }
        return 0;
    }
    case WM_LBUTTONDOWN:
        if (!g_connected && g_nlines == 0 && w31_connect_click(g_toggle)) return 0;
        SetFocus(h);
        pane_hit(GET_X_LPARAM(l), GET_Y_LPARAM(l), &line, &ch, &link);
        g_press_link = link;
        g_press_pt.x = GET_X_LPARAM(l); g_press_pt.y = GET_Y_LPARAM(l);
        g_sel = FALSE;
        if (g_nlines) {
            g_drag = TRUE;
            g_sel_al = g_sel_ll = line; g_sel_ac = g_sel_lc = ch;
            SetCapture(h);
        }
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_MOUSEMOVE: {
        int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
        if (g_drag) {
            RECT r;
            if (!g_sel && abs(x - g_press_pt.x) < GetSystemMetrics(SM_CXDRAG) &&
                abs(y - g_press_pt.y) < GetSystemMetrics(SM_CYDRAG)) return 0;
            GetClientRect(h, &r);
            if (y < 0) pane_scroll_to(g_top - 1);
            else if (y > r.bottom) pane_scroll_to(g_top + 1);
            pane_hit(x, y, &line, &ch, &link);
            g_sel_ll = line; g_sel_lc = ch;
            g_sel = g_sel_al != line || g_sel_ac != ch;
            InvalidateRect(h, NULL, FALSE);
            return 0;
        }
        pane_hit(x, y, &line, &ch, &link);
        if (link != g_hover_link) {
            g_hover_link = link;
            if (link >= 0 && !g_job) link_say(link);
        }
        return 0;
    }
    case WM_LBUTTONUP:
        if (g_drag) {
            BOOL was_sel = g_sel;
            int  press = g_press_link;
            g_drag = FALSE;
            g_press_link = -1;
            ReleaseCapture();
            pane_hit(GET_X_LPARAM(l), GET_Y_LPARAM(l), &line, &ch, &link);
            if (!was_sel && press >= 0 && link == press) link_follow(link);
        }
        return 0;
    case WM_CAPTURECHANGED:
        g_drag = FALSE;
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT) {
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(h, &p);
            pane_hit(p.x, p.y, &line, &ch, &link);
            SetCursor(LoadCursor(NULL, link >= 0 || (g_nlines == 0 && !g_connected) ? IDC_HAND
                                       : g_nlines ? IDC_IBEAM : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_CONTEXTMENU: {
        POINT p;
        p.x = GET_X_LPARAM(l); p.y = GET_Y_LPARAM(l);
        if (p.x == -1 && p.y == -1) { p.x = p.y = 40; ClientToScreen(h, &p); }
        switch (pane_menu(h, p.x, p.y)) {
        case CTX_COPY_ADDRESS:     pane_copy_address(); break;
        case SUITE_CTX_COPY:       pane_copy(); break;
        case SUITE_CTX_SELECT_ALL: pane_select_all(); break;
        }
        return 0;
    }
    }
    return DefWindowProcA(h, m, w, l);
}

/* ------------------------------------------------------------------ */
/* The shell's entry points                                            */
/* ------------------------------------------------------------------ */

/* The controls both protocols share. */
static HWND *controls(int *n)
{
    static HWND a[20];
    int k = 0;
    a[k++] = g_proto_lbl; a[k++] = g_proto;
    a[k++] = g_site_lbl;  a[k++] = g_site;   a[k++] = g_server_lbl; a[k++] = g_server;
    a[k++] = g_port_lbl;  a[k++] = g_port;   a[k++] = g_toggle;
    a[k++] = g_word_lbl;  a[k++] = g_word;   a[k++] = g_define;
    a[k++] = g_nav;       a[k++] = g_pane;                /* each protocol's own: mode_show */
    *n = k;
    return a;
}

void dict_module_resize(HWND content, int w, int h)
{
    const int m = 16, row = 26, y1 = 14, y2 = 50, y3 = 86;
    const int y4 = y3 + WTB_GOPHER_HEIGHT + 10;
    const int nb = g_mode == MODE_WEBSTER ? 4 : 2;        /* buttons after Word */
    int x = m, word_w;
    (void)content;
    if (!g_created) return;
    MoveWindow(g_proto_lbl, x, y1 + 4, 52, 20, TRUE);   x += 54;
    MoveWindow(g_proto, x, y1 + 2, 90, 200, TRUE);      x += 90 + 16;
    MoveWindow(g_site_lbl, x, y1 + 4, 36, 20, TRUE);    x += 38;
    MoveWindow(g_site, x, y1 + 2, 236, 200, TRUE);      x += 236 + 16;   /* the longest name, whole */
    MoveWindow(g_server_lbl, x, y1 + 4, 46, 20, TRUE);  x += 48;
    MoveWindow(g_server, x, y1, 220, row, TRUE);        x += 220 + 12;
    MoveWindow(g_port_lbl, x, y1 + 4, 32, 20, TRUE);    x += 34;
    MoveWindow(g_port, x, y1, 56, row, TRUE);           x += 56 + 12;
    MoveWindow(g_toggle, x, y1 + (row - W31_TOGGLE_H) / 2, W31_TOGGLE_W, W31_TOGGLE_H, TRUE);
    MoveWindow(g_thes, x + W31_TOGGLE_W + 16, y1 + 3, 100, 20, TRUE);
    /* Word across the tab, the buttons at its end */
    word_w = w - m - nb * (75 + 8) - (m + 38);
    if (word_w < 120) word_w = 120;
    MoveWindow(g_word_lbl, m, y2 + 4, 36, 20, TRUE);
    MoveWindow(g_word, m + 38, y2, word_w, row, TRUE);
    MoveWindow(g_define, m + 38 + word_w + 8, y2 + 1, 75, 23, TRUE);
    x = m + 38 + word_w + 8 + 75 + 8;
    MoveWindow(g_match, x, y2 + 1, 75, 23, TRUE);
    MoveWindow(g_complete, x, y2 + 1, 75, 23, TRUE);    x += 75 + 8;
    MoveWindow(g_endings, x, y2 + 1, 75, 23, TRUE);     x += 75 + 8;
    MoveWindow(g_spell, x, y2 + 1, 75, 23, TRUE);
    MoveWindow(g_nav, m, y3, 3 + 2 * WTB_BTN_W + 3, WTB_GOPHER_HEIGHT, TRUE);
    MoveWindow(g_back, 3, 3, WTB_BTN_W, WTB_BTN_H, TRUE);
    MoveWindow(g_fwd, 3 + WTB_BTN_W, 3, WTB_BTN_W, WTB_BTN_H, TRUE);
    x = m + 3 + 2 * WTB_BTN_W + 3 + 16;
    MoveWindow(g_refs_lbl, x, y3 + 18, 106, 20, TRUE);
    MoveWindow(g_refs, x + 108, y3, w - m - (x + 108) > 100 ? w - m - (x + 108) : 100, WTB_GOPHER_HEIGHT, TRUE);
    MoveWindow(g_db_lbl, x, y3 + 18, 64, 20, TRUE);     x += 66;
    MoveWindow(g_db, x, y3 + 15, 380, 340, TRUE);       x += 380 + 16;
    MoveWindow(g_strat_lbl, x, y3 + 18, 54, 20, TRUE);  x += 56;
    MoveWindow(g_strat, x, y3 + 15, 260, 300, TRUE);
    MoveWindow(g_pane, m, y4, w - 2 * m, h - y4 - m > 60 ? h - y4 - m : 60, TRUE);
}

static HWND mk(const char *cls, const char *text, DWORD style, DWORD ex, HWND parent, int id, HINSTANCE hi)
{
    HWND c = CreateWindowExA(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 100, 26, parent,
                             (HMENU)(INT_PTR)id, hi, NULL);
    if (c && g_hFontUI) SendMessageA(c, WM_SETFONT, (WPARAM)g_hFontUI, TRUE);
    return c;
}

static HFONT mk_font(int weight)
{
    /* the Gopher tab's face and size; the letters it lacks come from
     * Consolas (glyph_text.h) */
    return CreateFontA(-22, 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, "Ubuntu Mono");
}

static void first_time(HWND content, HINSTANCE hi)
{
    WNDCLASSA   wc;
    HDC         dc;
    HGDIOBJ     old;
    TEXTMETRICA tm;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc   = PaneProc;
    wc.hInstance     = hi;
    wc.lpszClassName = DICT_PANE_CLASS;
    RegisterClassA(&wc);
    wc.lpfnWndProc   = RefsProc;
    wc.lpszClassName = DICT_REFS_CLASS;
    RegisterClassA(&wc);
    g_font      = mk_font(FW_NORMAL);
    g_font_bold = mk_font(FW_BOLD);
    dc  = GetDC(content);
    old = SelectObject(dc, g_font);
    GetTextMetricsA(dc, &tm);
    g_row_h = tm.tmHeight + 2;
    g_cell  = tm.tmAveCharWidth > 0 ? tm.tmAveCharWidth : 11;
    SelectObject(dc, old);
    ReleaseDC(content, dc);

    /* the protocol first, then the address it will use (as Videotex's Format) */
    g_proto_lbl  = mk("STATIC", "Protocol:", SS_LEFTNOWORDWRAP, 0, content, 0, hi);
    g_proto      = mk("COMBOBOX", "", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, 0, content, IDC_DICT_PROTO, hi);
    SendMessageA(g_proto, CB_ADDSTRING, 0, (LPARAM)"DICT");
    SendMessageA(g_proto, CB_ADDSTRING, 0, (LPARAM)"Webster");
    SendMessageA(g_proto, CB_SETCURSEL, (WPARAM)g_mode, 0);
    g_site_lbl   = mk("STATIC", "Site:", SS_LEFTNOWORDWRAP, 0, content, 0, hi);
    g_site       = mk("COMBOBOX", "", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, 0, content, IDC_DICT_SITE, hi);
    g_server_lbl = mk("STATIC", "Server:", 0, 0, content, 0, hi);
    g_server     = mk("EDIT", "", WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, content, IDC_DICT_SERVER, hi);
    g_port_lbl   = mk("STATIC", "Port:", 0, 0, content, 0, hi);
    g_port       = mk("EDIT", "", WS_TABSTOP | ES_NUMBER, WS_EX_CLIENTEDGE, content, IDC_DICT_PORT, hi);
    g_toggle     = mk("BUTTON", "Connect", WS_TABSTOP | BS_PUSHBUTTON, 0, content, IDC_DICT_CONNECT, hi);
    g_thes       = mk("BUTTON", "Thesaurus", WS_TABSTOP | BS_AUTOCHECKBOX, 0, content, IDC_DICT_THES, hi);
    g_word_lbl   = mk("STATIC", "Word:", 0, 0, content, 0, hi);
    /* a Unicode field: a word can be in any script */
    g_word = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                             0, 0, 100, 26, content, (HMENU)(INT_PTR)IDC_DICT_WORD, hi, NULL);
    SendMessageA(g_word, EM_SETLIMITTEXT, DICT_WORD_MAX, 0);
    if (g_hFontUI) SendMessageA(g_word, WM_SETFONT, (WPARAM)g_hFontUI, TRUE);
    g_define     = mk("BUTTON", "Define", WS_TABSTOP | BS_PUSHBUTTON, 0, content, IDC_DICT_DEFINE, hi);
    g_match      = mk("BUTTON", "Match", WS_TABSTOP | BS_PUSHBUTTON, 0, content, IDC_DICT_MATCH, hi);
    g_complete   = mk("BUTTON", "Complete", WS_TABSTOP | BS_PUSHBUTTON, 0, content, IDC_DICT_COMPLETE, hi);
    g_endings    = mk("BUTTON", "Endings", WS_TABSTOP | BS_PUSHBUTTON, 0, content, IDC_DICT_ENDINGS, hi);
    g_spell      = mk("BUTTON", "Spell", WS_TABSTOP | BS_PUSHBUTTON, 0, content, IDC_DICT_SPELL, hi);
    g_nav        = web_toolbar_create(content, hi);
    g_back       = web_toolbar_button(g_nav, IDC_DICT_BACK, "Back", WTB_ICON_BACK);
    g_fwd        = web_toolbar_button(g_nav, IDC_DICT_FWD, "Forward", WTB_ICON_FORWARD);
    if (g_hFontUI) {
        SendMessageA(g_back, WM_SETFONT, (WPARAM)g_hFontUI, TRUE);
        SendMessageA(g_fwd, WM_SETFONT, (WPARAM)g_hFontUI, TRUE);
    }
    g_db_lbl     = mk("STATIC", "Dictionary:", 0, 0, content, 0, hi);
    /* Unicode as well: titles come in Greek, Chinese and Japanese */
    g_db = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
                           0, 0, 100, 300, content, (HMENU)(INT_PTR)IDC_DICT_DB, hi, NULL);
    if (g_hFontUI) SendMessageA(g_db, WM_SETFONT, (WPARAM)g_hFontUI, TRUE);
    g_strat_lbl  = mk("STATIC", "Strategy:", 0, 0, content, 0, hi);
    g_strat      = mk("COMBOBOX", "", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, 0, content, IDC_DICT_STRAT, hi);
    g_refs_lbl   = mk("STATIC", "Cross References:", 0, 0, content, 0, hi);
    g_refs       = mk(DICT_REFS_CLASS, "", WS_TABSTOP | WS_VSCROLL, WS_EX_CLIENTEDGE, content, IDC_DICT_REFS, hi);
    g_pane       = mk(DICT_PANE_CLASS, "", WS_TABSTOP | WS_VSCROLL, WS_EX_CLIENTEDGE, content, IDC_DICT_PANE, hi);

    g_word_old = (WNDPROC)SetWindowLongPtrW(g_word, GWLP_WNDPROC, (LONG_PTR)WordSub);
    w31_connect_on_enter(g_server, g_toggle);
    w31_connect_on_enter(g_port, g_toggle);
    w31_connect_on_enter(g_toggle, g_toggle);
    suite_sites_fill_combo(g_site, sites_tab());
    g_created = TRUE;
    fill_site(0);
    fill_combos();                                    /* the fixed entries */
    update_controls();
}

void dict_module_activate(HWND content)
{
    RECT r;
    g_content = content;
    g_shown = TRUE;
    if (!g_created) {
        first_time(content, (HINSTANCE)GetWindowLongPtrA(content, GWLP_HINSTANCE));
    } else {
        int n, i;
        HWND *all = controls(&n);
        for (i = 0; i < n; i++) ShowWindow(all[i], SW_SHOW);
    }
    mode_show();
    GetClientRect(content, &r);
    dict_module_resize(content, r.right, r.bottom);
    PostMessageA(g_pane, WM_DICT_FOCUS, 0, 0);
}

void dict_module_deactivate(HWND content)
{
    HWND *all;
    int n, i;
    (void)content;
    g_shown = FALSE;
    if (!g_created) return;
    all = controls(&n);
    for (i = 0; i < n; i++) ShowWindow(all[i], SW_HIDE);
    mode_show();
}

BOOL dict_module_on_command(HWND content, WPARAM w, LPARAM l)
{
    int id = LOWORD(w), code = HIWORD(w);
    (void)content;
    switch (id) {
    case IDC_DICT_CONNECT:      /* the toggle: its label says which */
        if (code != BN_CLICKED) break;
        if (g_connected || g_job) { on_disconnect("Disconnected."); focus_home(); }
        else on_connect();
        return TRUE;
    case IDC_DICT_DEFINE: if (code == BN_CLICKED) { on_lookup(REQ_DEFINE); return TRUE; } break;
    case IDC_DICT_MATCH:  if (code == BN_CLICKED) { on_lookup(REQ_MATCH);  return TRUE; } break;
    case IDC_DICT_COMPLETE: if (code == BN_CLICKED) { on_lookup(REQ_COMPLETE); return TRUE; } break;
    case IDC_DICT_ENDINGS:  if (code == BN_CLICKED) { on_lookup(REQ_ENDINGS);  return TRUE; } break;
    case IDC_DICT_SPELL:    if (code == BN_CLICKED) { on_lookup(REQ_SPELL);    return TRUE; } break;
    case IDC_DICT_THES:     if (code == BN_CLICKED) { on_thesaurus(); return TRUE; } break;
    case IDC_DICT_PROTO:
        /* once the list is closed, as the Videotex tab's Format */
        if ((code == CBN_SELCHANGE && !SendMessageA(g_proto, CB_GETDROPPEDSTATE, 0, 0)) || code == CBN_CLOSEUP) {
            int sel = (int)SendMessageA(g_proto, CB_GETCURSEL, 0, 0);
            if (sel != g_mode) {
                mode_set(sel);
                if (code == CBN_CLOSEUP) PostMessageA(g_pane, WM_DICT_FOCUS, 0, 0);
            }
        }
        return TRUE;
    case IDC_DICT_BACK:
    case IDC_DICT_FWD: {
        int to = g_hist_pos + (id == IDC_DICT_FWD ? 1 : g_aside ? 0 : -1);
        if (code == BN_CLICKED && to >= 0 && to < g_hist_n) {
            DictReq r = g_hist[to];
            dict_go(&r, to);
        }
        return TRUE;
    }
    case IDC_DICT_SITE:
        /* act once the list is closed, as the other tabs' Site lists do */
        if ((code == CBN_SELCHANGE && !SendMessageA((HWND)l, CB_GETDROPPEDSTATE, 0, 0)) || code == CBN_CLOSEUP)
            fill_site((int)SendMessageA(g_site, CB_GETCURSEL, 0, 0));
        return TRUE;
    case IDC_DICT_SERVER:
    case IDC_DICT_PORT:
        if (code == EN_CHANGE) { site_sync(); return TRUE; }
        break;
    }
    return FALSE;
}

BOOL dict_module_has_unsaved(void) { return FALSE; }
