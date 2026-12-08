/*
 * gopher_protocol.h - Plain RFC 1436 over TCP. Synchronous fetch.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * This file is part of Teletext Navigator.
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 *
 * Real Gopher, not an HTML emulation, not a protocol bridge: the client
 * opens a TCP connection to host:port, sends the selector + CRLF, reads
 * until either a "." terminator line (text/menu) or socket close
 * (binary), and hands the bytes back.
 *
 * Callers that must not block the UI thread (the F3 gopher_module
 * worker) spawn a thread around gopher_fetch_sync; no async I/O lives
 * inside this TU.
 */

#ifndef GOPHER_PROTOCOL_H
#define GOPHER_PROTOCOL_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    GOPHER_KIND_MENU   = 0,   /* gophermap; ".\r\n" terminator, dot-stuffed */
    GOPHER_KIND_TEXT   = 1,   /* item type '0'; same framing as MENU         */
    GOPHER_KIND_BINARY = 2    /* image / audio / file; raw bytes, server EOF */
} GopherFetchKind;

#define GOPHER_TIMEOUT_SEC 15

/* The connection was lost before anything arrived (2026-12-07). */
#define GOPHER_ERR_LOST      5
/* gopher_fetch_sync's return when Stop ended the fetch (2026-11-20). */
#define GOPHER_ERR_CANCELLED 6

/* Stop: close the socket of the fetch in progress, from any thread; the
 * fetch returns GOPHER_ERR_CANCELLED. The flag stays set until
 * gopher_fetch_cancel_reset(), which the caller runs before each new fetch
 * (on its own thread, while no fetch is running). */
void gopher_fetch_cancel(void);
void gopher_fetch_cancel_reset(void);

/* Synchronous fetch. Blocks the calling thread until the transfer is
 * complete, the timeout fires, or the connection drops.
 *
 * Returns 0 on success and writes a freshly-malloc'd buffer + length to
 * *out_bytes / *out_size; caller frees with free(). On any failure the
 * out parameters are not touched and the return value is non-zero.
 *
 * For MENU and TEXT kinds dot-stuffing is undone (leading ".." becomes
 * ".") and the terminating ".\r\n" line is stripped. For BINARY the
 * bytes pass through verbatim.
 *
 * Note: per RFC 1436 the server may simply close the socket on a menu
 * if it forgets the lone "." terminator; we accept either.
 *
 * *out_broken (2026-12-07) is 1 when the connection did not end with an
 * orderly close: a reset, another error, or the timeout. gopher.teletext.ca
 * resets a reply it has to cut, so what arrived is then only a part. A menu
 * or document whose "." line did arrive is whole, and is not marked. */
int gopher_fetch_sync(const char *host, int port,
                      const char *selector,
                      GopherFetchKind kind,
                      char **out_bytes, size_t *out_size, int *out_broken);

/* Whether a picture's own format says it is all there: 1 whole, 0 cut short,
 * -1 cannot tell (not a GIF, PNG or JPEG). Plain Gopher announces no length
 * and many servers close normally after a cut, so the end marker is the only
 * sign: the GIF trailer 3B, the PNG IEND chunk, the JPEG EOI marker. */
int gopher_picture_whole(const char *bytes, size_t n);

/* Bytes received so far by the running gopher_fetch_sync (reset at its
 * start), for the status bar: RFC 1436 carries no length, so a count is
 * all there is (2026-11-11, docs/2026-11-11_STATUS_PROGRESS.md). */
extern volatile LONG g_gopher_bytes_read;

/* ---------- Gopher+ (2026-11-22, docs/2026-11-22_GOPHER_PLUS_PHASE2.md) ----------
 *
 * A Gopher+ reply starts with a header line (memo s2.3): '+' success or '-'
 * failure, then a decimal token: N >= 0 = exactly N bytes follow, -1 = the
 * data ends with a lone "." line, -2 = the data ends when the server closes
 * (DataHead ::= Success Transfer CR-LF; Transfer ::= DigitSeq | '-1' | '-2').
 * A reply that does not start with such a line is a plain RFC 1436 reply:
 * the server did not take the request as Gopher+, and the caller shows the
 * bytes as such (status GPLUS_HDR_NONE). */
#define GPLUS_HDR_NONE   0   /* no header: a plain reply                      */
#define GPLUS_HDR_OK     1   /* '+' header                                    */
#define GPLUS_HDR_ERROR  2   /* '-' header: the body is the error text        */

typedef struct {
    int  status;             /* GPLUS_HDR_*                                   */
    long length;             /* the token: >= 0 exact count, -1 or -2         */
    int  short_body;         /* an exact count that was not reached           */
    int  broken;             /* as gopher_fetch_sync's *out_broken            */
} GopherPlusHeader;

/* Send `request` (request_n bytes, already complete: the selector, TAB and
 * the Gopher+ command, CRLF and any data block) and read the reply. The
 * header is removed and the framing applied: an exact count is cut to that
 * many bytes, a -1 body is un-stuffed and cut at its "." line, a -2 body is
 * kept whole. With no header the bytes are kept whole, and when text_body is
 * set (a menu or a document) un-stuffed as gopher_fetch_sync() does.
 * Same return codes, Stop hook and byte counter as gopher_fetch_sync(); the
 * buffer is NUL-terminated. The plain path never comes through here. */
int gopher_fetch_plus(const char *host, int port,
                      const char *request, size_t request_n,
                      int text_body,
                      char **out_bytes, size_t *out_size,
                      GopherPlusHeader *hdr);

/* The total of the running fetch when its header declared an exact length
 * (header line included, so it compares with g_gopher_bytes_read); 0 when
 * the length is not known. For a real progress percentage. */
extern volatile LONG g_gopher_bytes_total;

/* Parse a gopher:// URL. Accepted forms:
 *   gopher://host[:port]
 *   gopher://host[:port]/
 *   gopher://host[:port]/<type><selector>
 *   host[:port]                (scheme implied)
 *   host[:port]/<type><selector>
 * Default port = 70. Empty path / selector imply type '1'.
 * Allocates *out_host (caller frees) and *out_selector (caller frees).
 * Returns 0 on success. */
int gopher_parse_url(const char *url,
                     char **out_host, int *out_port,
                     char *out_type, char **out_selector);

/* Build "gopher://host[:port]/<type><selector>". Caller frees. */
char *gopher_build_url(const char *host, int port,
                       char type, const char *selector);

#ifdef __cplusplus
}
#endif

#endif /* GOPHER_PROTOCOL_H */
