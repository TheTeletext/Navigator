/*
 * docrender_djvu.c - The render helper's DjVu decoder (DjVuLibre's
 *                    ddjvuapi). Runs only inside the sandboxed helper.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * This file is part of Teletext Navigator.
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 *
 * docs/2026-12-06_Document_Viewer_B3.md. third_party/djvulibre/libdjvu/
 * ddjvuapi.h is the contract followed here:
 *   - the document is created with no address and its bytes are written to
 *     stream 0 ("data can be written to stream <0> as soon as the
 *     <ddjvu_document_t> object is created");
 *   - any further <m_newstream> asks for an auxiliary file of an INDIRECT
 *     document. There is none to give, and nothing is fetched: the stream
 *     is closed with stop = TRUE, so the decoder gives that page up;
 *   - a page is created, its decoding waited for through the message
 *     queue, rendered once, and released: one page at a time, no cache.
 * The text layer, annotations and links are never read. DjVuLibre decodes
 * on threads of its own inside this process. Its memory is bounded by the
 * Job object (1 GB), its time by the UI's watchdog: a wait here that never
 * ends is ended there.
 */
#include <stdlib.h>
#include <string.h>

#include "docrender_djvu.h"
#include "docrender_proto.h"
#include "ddjvuapi.h"

struct DjvuDoc {
    ddjvu_context_t  *ctx;
    ddjvu_document_t *doc;
    int               errors;      /* error messages since last cleared */
};

static void dj_messages(DjvuDoc *d, int wait)
{
    const ddjvu_message_t *m;
    if (wait) ddjvu_message_wait(d->ctx);
    while ((m = ddjvu_message_peek(d->ctx)) != NULL) {
        if (m->m_any.tag == DDJVU_ERROR)
            d->errors++;
        else if (m->m_any.tag == DDJVU_NEWSTREAM && m->m_newstream.streamid > 0)
            ddjvu_stream_close(d->doc, m->m_newstream.streamid, 1);
        ddjvu_message_pop(d->ctx);
    }
}

DjvuDoc *djvu_doc_open(const unsigned char *bytes, size_t len, int *pages)
{
    DjvuDoc *d = (DjvuDoc *)calloc(1, sizeof *d);
    *pages = 0;
    if (!d) return NULL;
    d->ctx = ddjvu_context_create("TeletextNavigator");
    if (!d->ctx) { free(d); return NULL; }
    d->doc = ddjvu_document_create(d->ctx, NULL, 0);
    if (!d->doc) { djvu_doc_close(d); return NULL; }
    ddjvu_stream_write(d->doc, 0, (const char *)bytes, (unsigned long)len);
    ddjvu_stream_close(d->doc, 0, 0);
    while (!ddjvu_document_decoding_done(d->doc)) dj_messages(d, 1);
    dj_messages(d, 0);
    if (ddjvu_document_decoding_error(d->doc)) { djvu_doc_close(d); return NULL; }
    *pages = ddjvu_document_get_pagenum(d->doc);
    if (*pages <= 0) { djvu_doc_close(d); return NULL; }
    return d;
}

void djvu_doc_close(DjvuDoc *d)
{
    if (!d) return;
    if (d->doc) ddjvu_document_release(d->doc);
    if (d->ctx) ddjvu_context_release(d->ctx);
    free(d);
}

int djvu_doc_render(DjvuDoc *d, int pageno, unsigned mode, unsigned zoom_permille,
                    unsigned box_w, unsigned box_h, DjvuImage *out)
{
    /* BGRA in memory: blue in the low byte; alpha set by the xor mask */
    unsigned int masks[4] = { 0x00ff0000u, 0x0000ff00u, 0x000000ffu, 0xff000000u };
    ddjvu_page_t *page;
    ddjvu_format_t *fmt = NULL;
    ddjvu_rect_t r;
    int pw, ph, dpi, w, h, ok = 0;
    float s;

    memset(out, 0, sizeof *out);
    if (pageno < 0 || pageno >= ddjvu_document_get_pagenum(d->doc)) return 0;
    d->errors = 0;
    page = ddjvu_page_create_by_pageno(d->doc, pageno);
    if (!page) return 0;
    while (!ddjvu_page_decoding_done(page)) dj_messages(d, 1);
    dj_messages(d, 0);
    if (ddjvu_page_decoding_error(page)) goto done;

    pw = ddjvu_page_get_width(page);
    ph = ddjvu_page_get_height(page);
    dpi = ddjvu_page_get_resolution(page);
    if (pw <= 0 || ph <= 0 || dpi <= 0) goto done;
    out->page_w_pt = pw * 72.0f / dpi;
    out->page_h_pt = ph * 72.0f / dpi;
    s = dr_page_scale(mode, zoom_permille, box_w, box_h, out->page_w_pt, out->page_h_pt);
    w = (int)(out->page_w_pt * s + 0.5f);
    h = (int)(out->page_h_pt * s + 0.5f);
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (w > DR_MAX_PIXELS_SIDE) w = DR_MAX_PIXELS_SIDE;
    if (h > DR_MAX_PIXELS_SIDE) h = DR_MAX_PIXELS_SIDE;

    out->bgra = (unsigned char *)malloc((size_t)w * h * 4);
    fmt = ddjvu_format_create(DDJVU_FORMAT_RGBMASK32, 4, masks);
    if (!out->bgra || !fmt) goto done;
    memset(out->bgra, 0xff, (size_t)w * h * 4);          /* white paper */
    ddjvu_format_set_row_order(fmt, 1);                  /* top to bottom */
    ddjvu_format_set_y_direction(fmt, 1);
    r.x = 0; r.y = 0; r.w = (unsigned)w; r.h = (unsigned)h;
    ok = ddjvu_page_render(page, DDJVU_RENDER_COLOR, &r, &r, fmt, (unsigned long)w * 4, (char *)out->bgra);
    if (!ok) {
        /* nothing drawn: an empty page is white paper; a page that met an
         * error on the way (decoding included) is not shown as one */
        dj_messages(d, 0);
        ok = (d->errors == 0);
    }
    out->w = w;
    out->h = h;
done:
    if (fmt) ddjvu_format_release(fmt);
    ddjvu_page_release(page);
    dj_messages(d, 0);
    if (!ok) { free(out->bgra); out->bgra = NULL; }
    return ok ? 1 : 0;
}
