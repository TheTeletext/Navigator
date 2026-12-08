/*
 * dict_client.c - a DICT client (RFC 2229). See dict_client.h.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * This file is part of Teletext Navigator.
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 */
#include "dict_client.h"
#include "suite_version.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define DICT_CMD_MAX   1022        /* RFC 2229 2.3: 1024 with the CRLF */
#define DICT_REPLY_MS  30000

struct dict_session {
    line_conn_t *lc;
    size_t       got;              /* bytes of the reply being read */
};

static const char *const k_verbs[] = { "CLIENT", "DEFINE", "MATCH", "SHOW", "QUIT", NULL };

dict_session *dict_new(void)
{
    dict_session *d = (dict_session *)calloc(1, sizeof *d);
    if (!d) return NULL;
    d->lc = lc_new(NULL, NULL);
    if (!d->lc) { free(d); return NULL; }
    return d;
}

void dict_abort(dict_session *d) { if (d) lc_abort(d->lc); }

void dict_free(dict_session *d)
{
    if (!d) return;
    lc_release(d->lc);
    free(d);
}

/* ---------- reading ---------- */

static char *dup_n(const char *s, size_t n)
{
    char *p = (char *)malloc(n + 1);
    if (p) { memcpy(p, s, n); p[n] = '\0'; }
    return p;
}

/* One line without its CRLF, counted against the reply's limit. */
static int get_line(dict_session *d, char **line)
{
    int n = lc_read_line(d->lc, DICT_REPLY_MS, line, NULL);
    if (n < 0) return n;
    d->got += (size_t)n + 1;
    if (d->got > DICT_REPLY_MAX) return DICT_ERR_SIZE;
    if (n > 0 && (*line)[n - 1] == '\r') (*line)[--n] = '\0';
    return n;
}

/* A status line: its three digits are all that is read; *rest is the text
 * after them (RFC 2229 2.4.1; the text varies from server to server). */
static int get_status(dict_session *d, char **rest)
{
    char *l;
    int n = get_line(d, &l);
    if (n < 0) return n;
    if (n < 3 || !isdigit((unsigned char)l[0]) || !isdigit((unsigned char)l[1]) ||
        !isdigit((unsigned char)l[2]) || (l[3] != '\0' && l[3] != ' '))
        return DICT_ERR_PROTO;
    if (rest) *rest = l + 3;
    return (l[0] - '0') * 100 + (l[1] - '0') * 10 + (l[2] - '0');
}

/* A line of a text body: 1 and *line, 0 at the lone period, or an error.
 * A doubled leading period loses one (RFC 2229 2.4.3). */
static int get_text(dict_session *d, char **line, int *len)
{
    int n = get_line(d, line);
    if (n < 0) return n;
    if (n == 1 && (*line)[0] == '.') return 0;
    if (n >= 2 && (*line)[0] == '.' && (*line)[1] == '.') { (*line)++; n--; }
    *len = n;
    return 1;
}

/* The next token of a reply line: a quoted string ('...' or "...", a
 * backslash taking the next character as it is) or a run without blanks. */
static char *get_token(char **pp)
{
    char *p = *pp, *out, *o;
    while (*p == ' ' || *p == '\t') p++;
    if (!*p) { *pp = p; return NULL; }
    out = o = (char *)malloc(strlen(p) + 1);
    if (!out) return NULL;
    if (*p == '"' || *p == '\'') {
        char q = *p++;
        while (*p && *p != q) {
            if (*p == '\\' && p[1]) p++;
            *o++ = *p++;
        }
        if (*p == q) p++;
    } else {
        while (*p && *p != ' ' && *p != '\t') *o++ = *p++;
    }
    *o = '\0';
    *pp = p;
    return out;
}

void dict_defs_free(dict_defs *p)
{
    int i;
    if (!p) return;
    for (i = 0; i < p->n; i++) {
        free(p->v[i].db); free(p->v[i].title); free(p->v[i].head); free(p->v[i].text);
    }
    free(p->v);
    p->v = NULL; p->n = 0;
}

void dict_pairs_free(dict_pairs *p)
{
    int i;
    if (!p) return;
    for (i = 0; i < p->n; i++) { free(p->v[i].name); free(p->v[i].title); }
    free(p->v);
    p->v = NULL; p->n = 0;
}

/* Lines of "name description", a lone period, then the closing status. */
static int get_pairs(dict_session *d, dict_pairs *out)
{
    char *l;
    int   len, rc, cap = 0;
    while ((rc = get_text(d, &l, &len)) == 1) {
        char *p = l, *a = get_token(&p), *b = get_token(&p);
        if (!a) { free(b); continue; }
        if (!b) b = dup_n("", 0);
        if (out->n == cap) {
            int   nc = cap ? cap * 2 : 64;
            void *nv = realloc(out->v, (size_t)nc * sizeof *out->v);
            if (!nv) { free(a); free(b); return DICT_ERR_MEMORY; }
            out->v = (dict_pair *)nv; cap = nc;
        }
        out->v[out->n].name = a; out->v[out->n].title = b; out->n++;
    }
    if (rc < 0) return rc;
    return get_status(d, NULL);
}

/* ---------- commands ---------- */

static int send_cmd(dict_session *d, const char *verb, const char *arg)
{
    d->got = 0;
    return lc_send_cmd(d->lc, k_verbs, verb, arg, DICT_CMD_MAX);
}

int dict_connect(dict_session *d, const char *host, int port, int timeout_ms)
{
    int rc = lc_connect(d->lc, host, port, timeout_ms);
    if (rc != 0) return rc;
    d->got = 0;
    rc = get_status(d, NULL);
    if (rc != 220) return rc;
    /* RFC 2229 3.8. The answer is read but nothing depends on it. */
    rc = send_cmd(d, "CLIENT", "\"" SUITE_APP_NAME " " SUITE_VERSION_STR "\"");
    if (rc < 0) return rc;
    rc = get_status(d, NULL);
    return rc < 0 ? rc : 220;
}

static int show(dict_session *d, const char *what, int code, dict_pairs *out)
{
    int rc;
    out->v = NULL; out->n = 0;
    rc = send_cmd(d, "SHOW", what);
    if (rc < 0) return rc;
    rc = get_status(d, NULL);
    if (rc != code) return rc;
    rc = get_pairs(d, out);
    if (rc != 250) dict_pairs_free(out);
    return rc;
}

int dict_show_db(dict_session *d, dict_pairs *out)    { return show(d, "DB", 110, out); }
int dict_show_strat(dict_session *d, dict_pairs *out) { return show(d, "STRAT", 111, out); }

/* A database or strategy name goes out bare, so it must be one atom. */
static int name_ok(const char *s)
{
    if (!s || !*s || strlen(s) >= DICT_NAME_MAX) return 0;
    for (; *s; s++)
        if ((unsigned char)*s <= ' ' || *s == 0x7F || *s == '"' || *s == '\'' || *s == '\\')
            return 0;
    return 1;
}

/* The word, always quoted, a backslash doubled. */
static int put_word(char *out, size_t cap, const char *word)
{
    size_t o = strlen(out);
    const unsigned char *p = (const unsigned char *)word;
    if (o + 2 >= cap) return 0;
    out[o++] = '"';
    for (; *p; p++) {
        if (*p < ' ' || *p == 0x7F || *p == '"') return 0;
        if (o + 4 >= cap) return 0;
        if (*p == '\\') out[o++] = '\\';
        out[o++] = (char)*p;
    }
    out[o++] = '"';
    out[o] = '\0';
    return 1;
}

int dict_define(dict_session *d, const char *db, const char *word, dict_defs *out)
{
    char  arg[DICT_CMD_MAX];
    char *rest;
    int   rc, cap = 0;
    out->v = NULL; out->n = 0;
    if (!name_ok(db)) return 550;
    _snprintf(arg, sizeof arg, "%s ", db);
    if (!put_word(arg, sizeof arg, word)) return LC_ERR_REFUSED;
    rc = send_cmd(d, "DEFINE", arg);
    if (rc < 0) return rc;
    rc = get_status(d, &rest);
    if (rc != 150) return rc;
    while ((rc = get_status(d, &rest)) == 151) {
        dict_def e;
        char    *p = rest, *l;
        size_t   len = 0, room = 0;
        int      n;
        memset(&e, 0, sizeof e);
        e.head = get_token(&p); e.db = get_token(&p); e.title = get_token(&p);
        while ((rc = get_text(d, &l, &n)) == 1) {
            if (len + (size_t)n + 2 > room) {
                size_t nr = (len + (size_t)n + 2) * 2;
                char  *nt = (char *)realloc(e.text, nr);
                if (!nt) { rc = DICT_ERR_MEMORY; break; }
                e.text = nt; room = nr;
            }
            memcpy(e.text + len, l, (size_t)n); len += (size_t)n;
            e.text[len++] = '\n'; e.text[len] = '\0';
        }
        if (rc == 0) {
            if (!e.head)  e.head  = dup_n(word, strlen(word));
            if (!e.db)    e.db    = dup_n("", 0);
            if (!e.title) e.title = dup_n(e.db ? e.db : "", e.db ? strlen(e.db) : 0);
            if (!e.text)  e.text  = dup_n("", 0);
            if (out->n == cap) {
                int   nc = cap ? cap * 2 : 16;
                void *nv = realloc(out->v, (size_t)nc * sizeof *out->v);
                if (nv) { out->v = (dict_def *)nv; cap = nc; } else rc = DICT_ERR_MEMORY;
            }
            if (!e.head || !e.db || !e.title || !e.text) rc = DICT_ERR_MEMORY;
        }
        if (rc != 0) {
            free(e.head); free(e.db); free(e.title); free(e.text);
            dict_defs_free(out);
            return rc;
        }
        out->v[out->n++] = e;
    }
    if (rc != 250) dict_defs_free(out);
    return rc;
}

int dict_match(dict_session *d, const char *db, const char *strat, const char *word,
               dict_pairs *out)
{
    char arg[DICT_CMD_MAX];
    int  rc;
    out->v = NULL; out->n = 0;
    if (!name_ok(db))    return 550;
    if (!name_ok(strat)) return 551;
    _snprintf(arg, sizeof arg, "%s %s ", db, strat);
    if (!put_word(arg, sizeof arg, word)) return LC_ERR_REFUSED;
    rc = send_cmd(d, "MATCH", arg);
    if (rc < 0) return rc;
    rc = get_status(d, NULL);
    if (rc != 152) return rc;
    rc = get_pairs(d, out);
    if (rc != 250) dict_pairs_free(out);
    return rc;
}

void dict_quit(dict_session *d)
{
    if (lc_connected(d->lc)) {
        send_cmd(d, "QUIT", NULL);       /* the 221 is not waited for */
        lc_disconnect(d->lc);
    }
}

const char *dict_message(int rc)
{
    switch (rc) {
    case 250: return "Done.";
    case 420: return "The dictionary server is busy. Try again in a moment.";
    case 421: return "The dictionary server is shutting down.";
    case 500: case 502: return "The server does not know this command.";
    case 501: case 503: return "The server did not understand the word as sent.";
    case 530: case 531: case 532: return "The server does not allow this without a login.";
    case 550: return "The server has no dictionary of that name.";
    case 551: return "The server has no such strategy.";
    case 552: return "No match.";
    case 554: return "The server offers no dictionaries.";
    case 555: return "The server offers no strategies.";
    case LC_ERR_IO:      return "The connection was lost.";
    case LC_ERR_REFUSED: return "That word cannot be sent.";
    case LC_ERR_STOPPED: return "Cancelled.";
    case LC_ERR_TIMEOUT: return "The server did not answer in time.";
    case LC_ERR_RESOLVE: return "Host not found.";
    case LC_ERR_CONNECT: return "Could not connect: refused or unreachable.";
    case DICT_ERR_PROTO: return "This is not a DICT server.";
    case DICT_ERR_SIZE:  return "The answer is too long.";
    case DICT_ERR_MEMORY: return "Out of memory.";
    default:  return "The server gave an answer Navigator does not know.";
    }
}

/* ---------- the word ---------- */

/* NFC. NormalizeString is found at run time: the toolchain's headers hide
 * it at this project's Windows version. Without it the text stays as is. */
static int to_nfc(const wchar_t *in, int n, wchar_t *out, int cap)
{
    typedef int (WINAPI *norm_fn)(int, const wchar_t *, int, wchar_t *, int);
    static norm_fn fn;
    static int     looked;
    int r = 0;
    if (!looked) {
        HMODULE m = GetModuleHandleA("kernel32.dll");
        FARPROC p = m ? GetProcAddress(m, "NormalizeString") : NULL;
        if (!p && (m = LoadLibraryA("normaliz.dll")) != NULL) p = GetProcAddress(m, "NormalizeString");
        memcpy(&fn, &p, sizeof fn);
        looked = 1;
    }
    if (fn) r = fn(1 /* NormalizationC */, in, n, out, cap);
    if (r <= 0) {
        if (n > cap) n = cap;
        wmemcpy(out, in, (size_t)n);
        r = n;
    }
    return r;
}

int dict_word_prepare(const wchar_t *in, char *out, size_t cap)
{
    wchar_t w[DICT_WORD_MAX * 2];
    int     n, i, r;
    if (cap) out[0] = '\0';
    if (!in) return DICT_WORD_EMPTY;
    while (*in == L' ' || *in == L'\t') in++;
    n = (int)wcslen(in);
    while (n > 0 && (in[n - 1] == L' ' || in[n - 1] == L'\t')) n--;
    if (n == 0) return DICT_WORD_EMPTY;
    if (n > DICT_WORD_MAX) return DICT_WORD_LONG;
    for (i = 0; i < n; i++)
        if (in[i] < 32 || in[i] == 0x7F || in[i] == L'"' || in[i] == 0x2028 || in[i] == 0x2029)
            return DICT_WORD_REFUSED;
    n = to_nfc(in, n, w, (int)(sizeof w / sizeof w[0]));
    r = WideCharToMultiByte(CP_UTF8, 0, w, n, out, (int)cap - 1, NULL, NULL);
    if (r <= 0) { if (cap) out[0] = '\0'; return DICT_WORD_LONG; }
    out[r] = '\0';
    return DICT_WORD_OK;
}

/* ---------- for a 7-bit terminal ---------- */

static const char *ascii_for(wchar_t c, char one[2])
{
    wchar_t d[8];
    one[1] = '\0';
    if (c >= 32 && c < 127) { one[0] = (char)c; return one; }
    if (c == L'\t' || c == 0xA0 || (c >= 0x2000 && c <= 0x200A)) return " ";
    if (c >= 0x0300 && c <= 0x036F) return "";
    switch (c) {
    case 0x2018: case 0x2019: case 0x02BC: return "'";
    case 0x201C: case 0x201D: case 0x00AB: case 0x00BB: return "\"";
    case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2014: case 0x2212: return "-";
    case 0x2022: case 0x00B7: return "*";
    case 0x2026: return "...";
    case 0x00D7: return "x";
    case 0x2190: return "<-";
    case 0x2192: return "->";
    case 0x0152: return "OE";
    case 0x0153: return "oe";
    case 0x00C6: return "AE";
    case 0x00E6: return "ae";
    case 0x00DF: return "ss";
    case 0x00D8: return "O";
    case 0x00F8: return "o";
    case 0x00A9: return "(c)";
    case 0x00AE: return "(R)";
    case 0x2500: return "-";
    case 0x2502: return "|";
    }
    if (c >= 0x250C && c <= 0x253C) return "+";
    if (FoldStringW(MAP_COMPOSITE, &c, 1, d, 8) > 1 && d[0] >= 32 && d[0] < 127) {
        one[0] = (char)d[0];
        return one;
    }
    return NULL;
}

void dict_line_ascii(const char *utf8, int n, char *out, size_t cap)
{
    int      wn = n > 0 ? MultiByteToWideChar(CP_UTF8, 0, utf8, n, NULL, 0) : 0, i, j;
    wchar_t *w = wn > 0 ? (wchar_t *)malloc((size_t)wn * sizeof *w) : NULL;
    size_t   o = 0;
    char     one[2];
    if (cap) out[0] = '\0';
    if (!w) return;
    MultiByteToWideChar(CP_UTF8, 0, utf8, n, w, wn);
    for (i = 0; i < wn; i++) {
        const char *a;
        if (w[i] == L'/') {                        /* a pronunciation, if a letter in it has no ASCII */
            int lost = 0;
            for (j = i + 1; j < wn && w[j] != L'/'; j++) if (!ascii_for(w[j], one)) lost = 1;
            if (j < wn && lost) {
                i = j;
                if (i + 1 < wn && w[i + 1] == L' ') i++;
                continue;
            }
        }
        a = ascii_for(w[i], one);
        if (!a) a = "?";
        while (*a && o + 1 < cap) out[o++] = *a++;
    }
    while (o > 0 && out[o - 1] == ' ') o--;
    out[o] = '\0';
    free(w);
}

/* ---------- dict:// ---------- */

static int hexv(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c |= 32;
    return (c >= 'a' && c <= 'f') ? c - 'a' + 10 : -1;
}

/* One field, percent-decoded. 0 when it does not fit or holds a NUL. */
static int url_field(const char *b, const char *e, char *out, size_t cap)
{
    size_t o = 0;
    while (b < e) {
        int c = (unsigned char)*b++;
        if (c == '%' && e - b >= 2 && hexv(b[0]) >= 0 && hexv(b[1]) >= 0) {
            c = hexv(b[0]) * 16 + hexv(b[1]);
            b += 2;
        }
        if (c == 0 || o + 1 >= cap) return 0;
        out[o++] = (char)c;
    }
    out[o] = '\0';
    return 1;
}

int dict_url_parse(const char *s, dict_url *out)
{
    const char *a, *ae, *h, *p, *f[5], *fe[5];
    char        raw[DICT_WORD_MAX * 2];
    wchar_t     w[DICT_WORD_MAX * 2];
    int         nf = 0, wr, k;
    long        port = 0;

    memset(out, 0, sizeof *out);
    if (!s) return DICT_URL_NOT;
    while (*s == ' ' || *s == '\t') s++;
    if (_strnicmp(s, "dict://", 7) != 0) return DICT_URL_NOT;
    a = s + 7;
    ae = a + strcspn(a, "/");
    for (h = a; h < ae; h++) if (*h == '@') return DICT_URL_LOGIN;
    for (h = a; h < ae && *h != ':'; h++) ;
    if (h == a || (size_t)(h - a) >= sizeof out->host) return DICT_URL_BAD;
    memcpy(out->host, a, (size_t)(h - a));
    for (k = 0; out->host[k]; k++)
        if ((unsigned char)out->host[k] <= ' ' || out->host[k] == '"') return DICT_URL_BAD;
    out->port = DICT_DEFAULT_PORT;
    if (h < ae && h + 1 < ae) {
        for (h++; h < ae; h++) {
            if (!isdigit((unsigned char)*h)) return DICT_URL_BAD;
            port = port * 10 + (*h - '0');
            if (port > 65535) return DICT_URL_BAD;
        }
        if (port < 1) return DICT_URL_BAD;
        out->port = (int)port;
    }
    strcpy(out->db, "!");
    strcpy(out->strat, ".");
    p = *ae == '/' ? ae + 1 : ae;
    if (!*p) return DICT_URL_OK;                       /* the server alone */
    if ((p[0] != 'd' && p[0] != 'm' && p[0] != 'D' && p[0] != 'M') || p[1] != ':')
        return DICT_URL_BAD;
    out->is_match = (p[0] | 32) == 'm';
    p += 2;
    for (;;) {                                         /* split first, decode after */
        const char *e = p + strcspn(p, ":");
        if (nf < 5) { f[nf] = p; fe[nf] = e; nf++; }
        if (!*e) break;
        p = e + 1;
    }
    {   /* blanks after the last field are the paste's, not the address's */
        while (fe[nf - 1] > f[nf - 1] && (fe[nf - 1][-1] == ' ' || fe[nf - 1][-1] == '\r' || fe[nf - 1][-1] == '\n'))
            fe[nf - 1]--;
    }
    if (!url_field(f[0], fe[0], raw, sizeof raw)) return DICT_URL_BAD;
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, raw, -1, w, (int)(sizeof w / sizeof w[0])))
        return DICT_URL_BAD;
    wr = dict_word_prepare(w, out->word, sizeof out->word);
    if (wr == DICT_WORD_REFUSED) return DICT_URL_WORD;
    if (wr != DICT_WORD_OK) return DICT_URL_BAD;
    if (nf > 1 && fe[1] > f[1]) {
        if (!url_field(f[1], fe[1], out->db, sizeof out->db) || !name_ok(out->db)) return DICT_URL_BAD;
    }
    k = 2;
    if (out->is_match) {
        if (nf > 2 && fe[2] > f[2] &&
            (!url_field(f[2], fe[2], out->strat, sizeof out->strat) || !name_ok(out->strat)))
            return DICT_URL_BAD;
        k = 3;
    }
    if (nf > k && fe[k] > f[k]) {
        long v = 0;
        const char *q;
        for (q = f[k]; q < fe[k]; q++) {
            if (!isdigit((unsigned char)*q)) return DICT_URL_BAD;
            v = v * 10 + (*q - '0');
            if (v > 100000) return DICT_URL_BAD;
        }
        out->n = (int)v;
    }
    return DICT_URL_OK;
}

static int put_field(char *out, size_t cap, size_t *o, const char *lead, const char *s)
{
    static const char hex[] = "0123456789ABCDEF";
    for (; *lead; lead++) { if (*o + 1 >= cap) return 0; out[(*o)++] = *lead; }
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (*o + 4 >= cap) return 0;
        if ((c < 128 && isalnum(c)) || strchr("-._~*!", c)) {
            out[(*o)++] = (char)c;
        } else {
            out[(*o)++] = '%'; out[(*o)++] = hex[c >> 4]; out[(*o)++] = hex[c & 15];
        }
    }
    out[*o] = '\0';
    return 1;
}

int dict_url_build(const dict_url *u, char *out, size_t cap)
{
    size_t o;
    char   n[16];
    int    k = _snprintf(out, cap, u->port == DICT_DEFAULT_PORT ? "dict://%s/" : "dict://%s:%d/",
                         u->host, u->port);
    if (k < 0 || (size_t)k >= cap) return 0;
    o = (size_t)k;
    if (!u->word[0]) return 1;
    if (!put_field(out, cap, &o, u->is_match ? "m:" : "d:", u->word)) return 0;
    if (!put_field(out, cap, &o, ":", u->db)) return 0;
    if (u->is_match && !put_field(out, cap, &o, ":", u->strat)) return 0;
    if (u->n > 0) {
        _snprintf(n, sizeof n, "%d", u->n);
        if (!put_field(out, cap, &o, ":", n)) return 0;
    }
    return 1;
}
