/*
 * doc_kind.h - What a document address and a document's bytes are.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * This file is part of Teletext Navigator.
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 *
 * docs/2026-12-06_Document_Viewer_B1.md. Pure functions (no libwww, no
 * window), shared by the Web tab's routing (web_module.c) and the
 * Document module (docview_module.c), and unit-tested on their own.
 *
 *   - The ADDRESS routes: a path ending ".pdf" is a PDF, ".djvu"/".djv" a
 *     DjVu document, case-insensitive, the query and fragment ignored, any
 *     host.
 *   - The BYTES decide: a document is opened only when its first bytes
 *     say it is one ("%PDF-" within the first 1024 bytes; "AT&TFORM" then
 *     "DJVU" or "DJVM" at offset 12). Neither the address nor the
 *     server's Content-Type is trusted.
 */
#ifndef DOC_KIND_H
#define DOC_KIND_H

#include <stddef.h>

#define DOC_NONE  0
#define DOC_PDF   1
#define DOC_DJVU  2

/* DOC_PDF / DOC_DJVU by the address's path, else DOC_NONE. */
int doc_kind_from_url(const char *url);

/* DOC_PDF / DOC_DJVU when the bytes are one, else DOC_NONE. */
int doc_kind_from_bytes(const unsigned char *b, size_t n);

/* "PDF", "DjVu", or "" */
const char *doc_kind_name(int kind);

/* 1 when the address is https:// (case-insensitive). */
int doc_url_is_https(const char *url);

/* The host of an absolute address ("www.teletext.ca"), "" if none. */
void doc_url_host(const char *url, char *out, size_t cap);

/* B2 (docs/2026-12-06_Document_Viewer_B2.md): 1 when the address is on a
 * Teletext host, the only documents whose JPX (JPEG 2000) images the
 * render helper decodes. The rule: an http or https address with no
 * user@ part whose host name, port aside, is "teletext.ca" or ends in
 * ".teletext.ca", compared without regard to case. Parsed, not searched,
 * so "www.teletext.ca.example.com" and "teletext.ca@example.com" are NOT
 * Teletext hosts. The address is the one the document finally came from
 * (after redirects). */
int doc_url_is_teletext(const char *url);

#endif /* DOC_KIND_H */
