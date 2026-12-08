/*
 * docrender_proto.h - The Document module's render helper: the pipe protocol.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * This file is part of Teletext Navigator.
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 *
 * docs/2026-12-06_Document_Viewer_B2.md. Navigator renders a document in a
 * helper: its own exe started as "--doc-render <in> <out> [--selftest]",
 * in an AppContainer with no capabilities (no network) and a Job object
 * (docrender_client.c). The two processes speak over two anonymous pipes,
 * in messages of a 12-byte header and a payload. All integers are
 * little-endian uint32 unless marked.
 *
 *   UI -> helper
 *     DR_DOC      flags(DR_F_*) | the document's bytes        (first, once)
 *     DR_RENDER   page | mode(DR_MODE_*) | zoom_permille | box_w | box_h
 *     DR_SELFTEST port | path_len | path (UTF-16LE)           (--selftest only)
 *     DR_QUIT     (empty)
 *   helper -> UI
 *     DR_INFO     pages | title_len | title (UTF-8)
 *     DR_PAGE     page | w | h | page_w_pt*100 | page_h_pt*100 | BGRA rows (w*4 each)
 *     DR_SELFRES  text (ASCII)
 *     DR_ERROR    code | text (ASCII)
 */
#ifndef DOCRENDER_PROTO_H
#define DOCRENDER_PROTO_H

#include <stdint.h>

#define DR_MAGIC        0x52444e54u     /* "TNDR" */

#define DR_DOC          1u
#define DR_RENDER       2u
#define DR_SELFTEST     3u
#define DR_QUIT         4u
#define DR_INFO         101u
#define DR_PAGE         102u
#define DR_SELFRES      103u
#define DR_ERROR        199u

#define DR_F_JPX        1u              /* PDF: JPX (JPEG 2000) images allowed */
#define DR_F_DJVU       2u              /* the document is DjVu (DjVuLibre), not PDF (MuPDF) */

#define DR_MODE_FIT_PAGE   0u           /* the whole page in box_w x box_h */
#define DR_MODE_FIT_WIDTH  1u           /* the page's width = box_w */
#define DR_MODE_ZOOM       2u           /* zoom_permille / 1000 x 96 dpi */

#define DR_MAX_PIXELS_SIDE 6000         /* no rendered side larger */
#define DR_MAX_PAYLOAD     (160u * 1024u * 1024u)  /* 6000*6000*4 + slack */

#define DR_ERR_OPEN     1u              /* not a document it can open */
#define DR_ERR_PAGE     2u              /* that page could not be drawn */
#define DR_ERR_MEMORY   3u              /* over the helper's memory ceiling */
#define DR_ERR_PROTO    4u

typedef struct DrHeader {
    uint32_t magic;
    uint32_t type;
    uint32_t len;                       /* payload bytes after the header */
} DrHeader;

#endif /* DOCRENDER_PROTO_H */
