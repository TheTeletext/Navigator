/*
 * dict_client.h - a DICT client (RFC 2229) on the shared line connection.
 *
 * Built against the wire reference of 2026-12-06 (the Phase 1 report,
 * section 5) and RFC 2229. Used by the Dictionary tab (dict_module.c) and
 * the Terminal tab's "dict" command (telnet_module.c).
 *
 * Read only: CLIENT, DEFINE, MATCH, SHOW and QUIT are the whole allowlist.
 * One thread drives a session; dict_abort may be called from any other.
 * All text is UTF-8.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * This file is part of Teletext Navigator.
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 */
#ifndef DICT_CLIENT_H
#define DICT_CLIENT_H

#include "line_conn.h"

#define DICT_DEFAULT_PORT 2628
#define DICT_WORD_MAX     256      /* UTF-8 bytes, with the NUL */
#define DICT_NAME_MAX     128      /* a database or strategy name */

/* Results: a DICT reply code (250 done, 552 no match, ...), or below zero
 * an LC_ERR_* or one of these. */
#define DICT_ERR_PROTO   (-20)     /* not a DICT reply */
#define DICT_ERR_SIZE    (-21)     /* more than DICT_REPLY_MAX */
#define DICT_ERR_MEMORY  (-22)
#define DICT_REPLY_MAX   (4 * 1024 * 1024)

typedef struct dict_session dict_session;

typedef struct { char *db, *title, *head, *text; } dict_def;  /* text: lines ended by \n */
typedef struct { dict_def *v; int n; } dict_defs;
/* SHOW DB and SHOW STRAT: name and description. MATCH: database and headword. */
typedef struct { char *name, *title; } dict_pair;
typedef struct { dict_pair *v; int n; } dict_pairs;

dict_session *dict_new(void);
void dict_abort(dict_session *d);              /* any thread */
void dict_free(dict_session *d);               /* after the driving thread is done */

/* Connect, read the greeting, name the client. 220 when ready. */
int  dict_connect(dict_session *d, const char *host, int port, int timeout_ms);
int  dict_show_db(dict_session *d, dict_pairs *out);
int  dict_show_strat(dict_session *d, dict_pairs *out);
int  dict_define(dict_session *d, const char *db, const char *word, dict_defs *out);
int  dict_match(dict_session *d, const char *db, const char *strat, const char *word,
                dict_pairs *out);
void dict_quit(dict_session *d);

void dict_defs_free(dict_defs *p);
void dict_pairs_free(dict_pairs *p);

/* What a result means, for a status line. */
const char *dict_message(int rc);

/* A word as typed, made ready to send: blanks trimmed, NFC, UTF-8. */
#define DICT_WORD_OK       0
#define DICT_WORD_EMPTY    1
#define DICT_WORD_REFUSED  2       /* a quotation mark, a line break, a control character */
#define DICT_WORD_LONG     3
int  dict_word_prepare(const wchar_t *in, char *out, size_t cap);

/* One line of an answer for a 7-bit terminal: accents dropped, typographic
 * marks and ligatures spelled out, a /pronunciation/ the terminal cannot
 * show left out whole, anything else unknown a '?'. */
void dict_line_ascii(const char *utf8, int n, char *out, size_t cap);

/* A dict:// address (RFC 2229 section 5):
 *   dict://host[:port]/d:word[:database[:n]]
 *   dict://host[:port]/m:word[:database[:strategy[:n]]]
 * Defaults: port 2628, database "!", strategy ".", n 0 (all). An address
 * with no path names the server alone (word empty). */
typedef struct {
    char host[256];
    int  port;
    int  is_match;
    char word[DICT_WORD_MAX];
    char db[DICT_NAME_MAX];
    char strat[DICT_NAME_MAX];
    int  n;
} dict_url;
#define DICT_URL_OK     0
#define DICT_URL_NOT    1          /* not a dict:// address at all */
#define DICT_URL_BAD    2
#define DICT_URL_WORD   3          /* the word holds what a word may not */
#define DICT_URL_LOGIN  4          /* it asks for a login, which Navigator does not do */
int  dict_url_parse(const char *s, dict_url *out);
/* The other way: the address of a lookup, so that dict_url_parse gives the
 * same one back. Everything but letters, digits and -._~*! is percent-encoded
 * in every field: a database name may hold a colon (freedict:fra-eng, on
 * dict.catflap.org), which would otherwise end the field. 0 when it does not
 * fit. */
int  dict_url_build(const dict_url *u, char *out, size_t cap);

#endif /* DICT_CLIENT_H */
