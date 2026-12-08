/*
 * webster_client.c - a client for the Webster protocol. See webster_client.h.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * This file is part of Teletext Navigator.
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 */
#include "webster_client.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define END_OF_REPLY   0x80
#define CMD_MAX        512             /* the server refuses longer lines */
#define REPLY_MS       30000           /* the longest silence inside a reply */
#define INDEX_MS       3000            /* silence this long means INDEX was accepted */

struct webster_session {
    line_conn_t *lc;
    char         host[256];
    int          port, timeout_ms;
    size_t       got;                  /* bytes of the reply being read */
};

static const char *const k_verbs[] = { "DEFINE", "SPELL", "COMPLETE", "ENDINGS", "INDEX", NULL };

webster_session *webster_new(void)
{
    webster_session *w = (webster_session *)calloc(1, sizeof *w);
    if (!w) return NULL;
    w->lc = lc_new(NULL, NULL);
    if (!w->lc) { free(w); return NULL; }
    return w;
}

void webster_abort(webster_session *w) { if (w) lc_abort(w->lc); }

void webster_free(webster_session *w)
{
    if (!w) return;
    lc_release(w->lc);
    free(w);
}

void webster_reply_free(webster_reply *r)
{
    int i;
    if (!r) return;
    for (i = 0; i < r->nwords; i++) free(r->words[i]);
    free(r->words);
    free(r->text);
    memset(r, 0, sizeof *r);
}

/* ---------- the connection ---------- */

int webster_ready(webster_session *w)
{
    /* anything waiting here answers no command of ours: not usable */
    return lc_connected(w->lc) && lc_idle_peek(w->lc) == 0;
}

static int open_again(webster_session *w)
{
    int rc;
    lc_disconnect(w->lc);
    rc = lc_connect(w->lc, w->host, w->port, w->timeout_ms);
    if (rc == 0) {                     /* INDEX and the command after it go out at once */
        BOOL on = TRUE;
        setsockopt(lc_socket(w->lc), IPPROTO_TCP, TCP_NODELAY, (const char *)&on, sizeof on);
    }
    return rc;
}

int webster_connect(webster_session *w, const char *host, int port, int timeout_ms)
{
    if (!host || strlen(host) >= sizeof w->host) return LC_ERR_RESOLVE;
    strcpy(w->host, host);
    w->port = port;
    w->timeout_ms = timeout_ms;
    return open_again(w);
}

/* ---------- reading ---------- */

/* One line without its CR LF. Returns its length; *end is set when the reply
 * ended at 0x80 instead. */
static int get_line(webster_session *w, int timeout_ms, char **line, int *end)
{
    int i, n = lc_read_line_or(w->lc, timeout_ms, END_OF_REPLY, line, end);
    if (n < 0) return n;
    w->got += (size_t)n + 1;
    if (w->got > WEBSTER_REPLY_MAX) return WEBSTER_ERR_SIZE;
    if (!*end && n > 0 && (*line)[n - 1] == '\r') (*line)[--n] = '\0';
    for (i = 0; i < n; i++)            /* a seven-bit protocol: nothing else is shown */
        if ((unsigned char)(*line)[i] < ' ' || (unsigned char)(*line)[i] > '~') (*line)[i] = ' ';
    return n;
}

/* "12 gopher wood": the word after the number. */
static int add_word(webster_reply *r, int *cap, const char *l)
{
    const char *p = l;
    while (isdigit((unsigned char)*p)) p++;
    if (p == l || *p != ' ' || !p[1]) return WEBSTER_ERR_PROTO;
    if (r->nwords == *cap) {
        int   nc = *cap ? *cap * 2 : 64;
        void *nv = realloc(r->words, (size_t)nc * sizeof *r->words);
        if (!nv) return WEBSTER_ERR_MEMORY;
        r->words = (char **)nv; *cap = nc;
    }
    r->words[r->nwords] = _strdup(p + 1);
    if (!r->words[r->nwords]) return WEBSTER_ERR_MEMORY;
    r->nwords++;
    return 0;
}

static int get_list(webster_session *w, webster_reply *r)
{
    char *l;
    int   n, rc, end, cap = 0;
    for (;;) {
        n = get_line(w, REPLY_MS, &l, &end);
        if (n < 0) return n;
        if (end) return n ? WEBSTER_ERR_PROTO : 0;
        rc = add_word(r, &cap, l);
        if (rc < 0) return rc;
    }
}

/* n cross-references, then the text. */
static int get_definition(webster_session *w, int refs, webster_reply *r)
{
    char  *l;
    size_t len = 0, room = 0;
    int    n, rc, end, cap = 0;
    for (;;) {
        n = get_line(w, REPLY_MS, &l, &end);
        if (n < 0) return n;
        if (refs > 0) {
            if (end) return WEBSTER_ERR_PROTO;
            rc = add_word(r, &cap, l);
            if (rc < 0) return rc;
            refs--;
            continue;
        }
        if (end && !n) break;
        if (len + (size_t)n + 2 > room) {
            size_t nr = (len + (size_t)n + 2) * 2;
            char  *nt = (char *)realloc(r->text, nr);
            if (!nt) return WEBSTER_ERR_MEMORY;
            r->text = nt; room = nr;
        }
        memcpy(r->text + len, l, (size_t)n); len += (size_t)n;
        r->text[len++] = '\n'; r->text[len] = '\0';
        if (end) break;
    }
    if (!r->text) r->text = _strdup("");
    return r->text ? 0 : WEBSTER_ERR_MEMORY;
}

/* The line begins with this keyword: what follows it, or NULL. */
static const char *after(const char *l, const char *key)
{
    size_t k = strlen(key);
    if (strncmp(l, key, k) != 0 || (l[k] != '\0' && l[k] != ' ')) return NULL;
    l += k;
    while (*l == ' ') l++;
    return l;
}

/* A number and nothing else; -1 when it is not one. */
static int number(const char *s)
{
    long v = 0;
    if (!isdigit((unsigned char)*s)) return -1;
    for (; isdigit((unsigned char)*s); s++) { v = v * 10 + (*s - '0'); if (v > 10000000) return -1; }
    while (*s == ' ') s++;
    return *s ? -1 : (int)v;
}

static int get_reply(webster_session *w, int first_ms, webster_reply *r)
{
    static const struct { const char *key; int kind; } k_lists[] = {
        { "SPELLING", WEBSTER_SPELLING }, { "WILD", WEBSTER_WILD }, { "MATCHS", WEBSTER_MATCHES } };
    const char *p;
    char       *l;
    int         i, n, end;
    w->got = 0;
    n = get_line(w, first_ms, &l, &end);
    if (n < 0) return n;
    if (end) return WEBSTER_ERR_PROTO;
    if ((p = after(l, "DEFINITION")) != NULL) {
        n = number(p);
        if (n < 0) return WEBSTER_ERR_PROTO;
        r->kind = WEBSTER_DEFINITION;
        return get_definition(w, n, r);
    }
    for (i = 0; i < 3; i++) {
        if ((p = after(l, k_lists[i].key)) == NULL) continue;
        r->kind = k_lists[i].kind;
        if (!*p) return get_list(w, r);
        n = number(p);
        if (n == 0) return 0;
        if (n == 1 && r->kind == WEBSTER_SPELLING) { r->kind = WEBSTER_CORRECT; return 0; }
        return WEBSTER_ERR_PROTO;
    }
    if ((p = after(l, "COMPLETION")) != NULL && *p) {
        r->kind  = WEBSTER_COMPLETION;
        r->words = (char **)malloc(sizeof *r->words);
        if (!r->words) return WEBSTER_ERR_MEMORY;
        r->words[0] = _strdup(p);
        if (!r->words[0]) return WEBSTER_ERR_MEMORY;
        r->nwords = 1;
        return 0;
    }
    if ((p = after(l, "AMBIGUOUS")) != NULL) {
        r->kind  = WEBSTER_AMBIGUOUS;
        r->count = number(p);
        return r->count < 0 ? WEBSTER_ERR_PROTO : 0;
    }
    if ((p = after(l, "ERROR")) != NULL) {
        /* some servers left out the blank before the text */
        if (strncmp(p, "RECOVERABLE", 11) == 0)  { r->kind = WEBSTER_ERROR; p += 11; }
        else if (strncmp(p, "FATAL", 5) == 0)    { r->kind = WEBSTER_FATAL; p += 5; }
        else return WEBSTER_ERR_PROTO;
        while (*p == ' ') p++;
        r->text = _strdup(p);
        return r->text ? 0 : WEBSTER_ERR_MEMORY;
    }
    return WEBSTER_ERR_PROTO;
}

/* ---------- commands ---------- */

/* INDEX, the command, and its reply; the caller has checked the connection.
 * *heard: some of a reply had come before it failed. */
static int exchange(webster_session *w, int thesaurus, const char *verb, const char *word,
                    webster_reply *out, int *heard)
{
    webster_reply next;
    int           rc;
    memset(out, 0, sizeof *out);
    w->got = 0;
    rc = lc_send_cmd(w->lc, k_verbs, "INDEX", thesaurus ? "thesaurus" : "dictionary", CMD_MAX);
    if (rc == 0) rc = lc_send_cmd(w->lc, k_verbs, verb, word, CMD_MAX);
    if (rc == 0) rc = get_reply(w, REPLY_MS, out);
    *heard = w->got > 0;
    if (rc < 0) { webster_reply_free(out); return rc; }
    if (out->kind != WEBSTER_ERROR) return 0;
    /* An error can be the answer to INDEX, with the command's own still to
     * come, or the answer to the command, with nothing after it. */
    memset(&next, 0, sizeof next);
    rc = get_reply(w, INDEX_MS, &next);
    if (rc == LC_ERR_TIMEOUT && w->got == 0) return 0;             /* the command's */
    if (rc < 0) { webster_reply_free(&next); webster_reply_free(out); return rc; }
    if (thesaurus) {                                               /* what follows is from the dictionary */
        webster_reply_free(&next);
        out->refused = 1;
    } else {
        webster_reply_free(out);
        *out = next;
    }
    return 0;
}

int webster_ask(webster_session *w, int thesaurus, const char *verb, const char *word, webster_reply *out)
{
    int rc, heard, fresh = 0;
    memset(out, 0, sizeof *out);
    if (_stricmp(verb, "INDEX") == 0) return LC_ERR_REFUSED;
    /* refused here, before INDEX is sent for nothing */
    if (strpbrk(word, "\r\n") || strlen(verb) + strlen(word) + 2 > CMD_MAX) return LC_ERR_REFUSED;
    if (!webster_ready(w)) {
        rc = open_again(w);
        if (rc != 0) return rc;
        fresh = 1;
    }
    rc = exchange(w, thesaurus, verb, word, out, &heard);
    if (rc == LC_ERR_IO && !heard && !fresh) {
        /* the server closed as the command was on its way: a lookup changes
         * nothing there, so it can be asked again */
        rc = open_again(w);
        if (rc != 0) return rc;
        rc = exchange(w, thesaurus, verb, word, out, &heard);
    }
    if (rc == LC_ERR_IO && heard) rc = WEBSTER_ERR_CUT;
    /* after a failure, or a fatal error, what comes next on this connection
     * could belong to this command: start the next one afresh */
    if (rc < 0 || out->kind == WEBSTER_FATAL) lc_disconnect(w->lc);
    return rc;
}

int webster_probe_thesaurus(webster_session *w, webster_reply *out)
{
    int rc;
    memset(out, 0, sizeof *out);
    if (!webster_ready(w)) {
        rc = open_again(w);
        if (rc != 0) return rc;
    }
    w->got = 0;
    rc = lc_send_cmd(w->lc, k_verbs, "INDEX", "thesaurus", CMD_MAX);
    if (rc == 0) rc = get_reply(w, INDEX_MS, out);
    if (rc == LC_ERR_TIMEOUT && w->got == 0) return 0;             /* silence: it has one */
    if (rc == 0 && out->kind == WEBSTER_ERROR) { out->refused = 1; return 0; }
    if (rc == 0 && out->kind != WEBSTER_FATAL) rc = WEBSTER_ERR_PROTO;
    if (rc < 0) webster_reply_free(out);
    lc_disconnect(w->lc);
    return rc;
}

const char *webster_message(int rc)
{
    switch (rc) {
    case LC_ERR_RESOLVE:     return "Host not found.";
    case LC_ERR_CONNECT:     return "Could not connect: refused or unreachable.";
    case LC_ERR_TIMEOUT:     return "The server does not answer.";
    case LC_ERR_STOPPED:     return "Cancelled.";
    case LC_ERR_REFUSED:     return "That cannot be sent to a dictionary.";
    case LC_ERR_IO:          return "The server closed the connection.";
    case WEBSTER_ERR_CUT:    return "The connection was lost before the end of the answer. Try again.";
    case WEBSTER_ERR_PROTO:  return "This is not a Webster server.";
    case WEBSTER_ERR_SIZE:   return "The answer is too long to show.";
    case WEBSTER_ERR_MEMORY: return "Out of memory.";
    }
    return "The lookup failed.";
}

/* ---------- the word ---------- */

static const char *spelled_out(wchar_t c)
{
    switch (c) {
    case 0x00C6: return "AE"; case 0x00E6: return "ae";
    case 0x0152: return "OE"; case 0x0153: return "oe";
    case 0x00DF: return "ss"; case 0x00D8: return "O"; case 0x00F8: return "o";
    case 0x00D0: case 0x00DE: return "Th"; case 0x00F0: case 0x00FE: return "th";
    case 0x0141: return "L";  case 0x0142: return "l";
    case 0x2018: case 0x2019: return "'";
    case 0x2010: case 0x2011: case 0x2013: return "-";
    case 0x00A0: return " ";
    }
    return NULL;
}

int webster_word_prepare(const wchar_t *in, char *out, size_t cap)
{
    wchar_t d[WEBSTER_WORD_MAX * 4];
    size_t  o = 0;
    int     i, n, blank = 0;
    out[0] = '\0';
    for (i = 0; in[i]; i++)
        if (in[i] < 32 ? in[i] != L'\t' : in[i] == 0x7F || in[i] == 0x85 || in[i] == 0x2028 || in[i] == 0x2029)
            return WEBSTER_WORD_REFUSED;
    if (i == 0) return WEBSTER_WORD_EMPTY;
    if (i >= WEBSTER_WORD_MAX) return WEBSTER_WORD_LONG;
    n = FoldStringW(MAP_COMPOSITE, in, i, d, (int)(sizeof d / sizeof d[0]));   /* letter, then its accents */
    if (n <= 0) return WEBSTER_WORD_LONG;
    for (i = 0; i < n; i++) {
        char        one[2] = { 0, 0 };
        const char *s = one;
        if (d[i] >= 0x0300 && d[i] <= 0x036F) {                    /* an accent: only on a plain letter */
            continue;
        } else if (d[i] == L' ' || d[i] == L'\t') {
            blank = o > 0;
            continue;
        } else if (d[i] < 0x7F) {
            one[0] = (char)d[i];
        } else {
            s = spelled_out(d[i]);
            if (!s) return WEBSTER_WORD_SCRIPT;
            if (*s == ' ') { blank = o > 0; continue; }
        }
        if (o + strlen(s) + 2 >= cap) return WEBSTER_WORD_LONG;
        if (blank) { out[o++] = ' '; blank = 0; }
        while (*s) out[o++] = *s++;
    }
    out[o] = '\0';
    return o ? WEBSTER_WORD_OK : WEBSTER_WORD_EMPTY;
}
