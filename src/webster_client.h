/*
 * webster_client.h - a client for the Webster protocol (port 2627), the
 * single-dictionary service that came before DICT, on the shared line
 * connection.
 *
 * Original code, written from the project's wire reference (mgt-webster,
 * 2026-12-07_Webster_Wire_Reference.md) and checked against
 * webster.teletext.ca. Used by the Dictionary tab's Webster mode.
 *
 * The wire, in short:
 *   - no greeting; one connection serves any number of commands, in turn;
 *   - commands and replies are lines ended by CR LF;
 *   - a list or a definition ends with the single byte 0x80. A one-line
 *     reply ends with its line and has none;
 *   - INDEX chooses the dictionary or the thesaurus for the commands after it
 *     on that connection. When accepted it is answered by nothing at all;
 *   - the server closes an idle connection without a word. That is not a
 *     fault: the next command opens a new one (webster_ask does it).
 *
 * DEFINE, SPELL, COMPLETE, ENDINGS and INDEX are the whole allowlist.
 * One thread drives a session at a time; webster_abort may be called from
 * any other. The protocol is seven-bit, so all text here is ASCII.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * This file is part of Teletext Navigator.
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 */
#ifndef WEBSTER_CLIENT_H
#define WEBSTER_CLIENT_H

#include "line_conn.h"

#define WEBSTER_DEFAULT_PORT 2627
#define WEBSTER_WORD_MAX     256       /* with the NUL */

/* Results below zero: an LC_ERR_* or one of these. */
#define WEBSTER_ERR_PROTO   (-40)      /* not a Webster reply */
#define WEBSTER_ERR_SIZE    (-41)      /* more than WEBSTER_REPLY_MAX */
#define WEBSTER_ERR_MEMORY  (-42)
#define WEBSTER_ERR_CUT     (-43)      /* closed in the middle of a reply */
#define WEBSTER_REPLY_MAX   (4 * 1024 * 1024)

/* What came back. */
enum {
    WEBSTER_NOTHING = 0,               /* INDEX accepted: silence */
    WEBSTER_DEFINITION,                /* text, and words: the cross-references */
    WEBSTER_SPELLING,                  /* words: none, or the near ones */
    WEBSTER_CORRECT,                   /* "SPELLING 1": the word is right */
    WEBSTER_WILD,                      /* words that fit a pattern */
    WEBSTER_MATCHES,                   /* words with this beginning */
    WEBSTER_COMPLETION,                /* words[0]: the whole word */
    WEBSTER_AMBIGUOUS,                 /* count: how many words it could be */
    WEBSTER_ERROR,                     /* text: what the server says; go on */
    WEBSTER_FATAL                      /* text: the same, and it hangs up */
};

typedef struct {
    int    kind;
    char **words;
    int    nwords;
    char  *text;                       /* lines ended by \n */
    int    count;
    int    refused;                    /* WEBSTER_ERROR: the server has no thesaurus */
} webster_reply;

typedef struct webster_session webster_session;

webster_session *webster_new(void);
void webster_abort(webster_session *w);        /* any thread */
void webster_free(webster_session *w);         /* after the driving thread is done */

/* Is the connection open and quiet? Sends nothing. */
int  webster_ready(webster_session *w);
/* Connect; nothing is sent or awaited. 0 or an LC_ERR_*. */
int  webster_connect(webster_session *w, const char *host, int port, int timeout_ms);

/* Look one word up, in the dictionary (thesaurus 0) or the thesaurus (1),
 * and read the whole reply. 0 and *out, or an error below zero. verb:
 * DEFINE, SPELL, COMPLETE or ENDINGS. INDEX goes out before every command,
 * so the book is right on whatever connection carries it: one the server
 * has closed since the last command is opened again, once, without a word.
 * Nothing is awaited for INDEX; should the server refuse the thesaurus, the
 * reply is its WEBSTER_ERROR with refused set. */
int  webster_ask(webster_session *w, int thesaurus, const char *verb, const char *word, webster_reply *out);

/* Has this server a thesaurus? Acceptance is silence, so a yes takes a
 * few seconds: ask once for a server, not for a lookup. Yes is
 * WEBSTER_NOTHING; no is the server's WEBSTER_ERROR, with refused set. */
int  webster_probe_thesaurus(webster_session *w, webster_reply *out);

void webster_reply_free(webster_reply *r);

/* What a result below zero means, for a status line. */
const char *webster_message(int rc);

/* A word as typed, made ready to send: seven-bit, accents dropped, blanks
 * squeezed. */
#define WEBSTER_WORD_OK       0
#define WEBSTER_WORD_EMPTY    1
#define WEBSTER_WORD_REFUSED  2        /* a line break or a control character */
#define WEBSTER_WORD_LONG     3
#define WEBSTER_WORD_SCRIPT   4        /* letters of another alphabet */
int  webster_word_prepare(const wchar_t *in, char *out, size_t cap);

#endif /* WEBSTER_CLIENT_H */
