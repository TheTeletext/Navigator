/*
 * docrender_helper.c - The Document module's render helper (the sandboxed
 *                      side): renders one document, page by page. A PDF is
 *                      drawn by MuPDF, a DjVu by DjVuLibre (docrender_djvu.c).
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * This file is part of Teletext Navigator.
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 *
 * docs/2026-12-06_Document_Viewer_B2.md. Run as
 *     TeletextNavigator.exe --doc-render <in> <out> [--selftest]
 * by docrender_client.c, inside an AppContainer with NO capabilities (no
 * network, no file access beyond what is granted to it) and a Job object
 * (memory ceiling, kill on close, UI limits). <in> and <out> are the
 * inherited pipe handles, in hex. Nothing else of Navigator starts: no
 * window, no Winsock, no module.
 *
 * MuPDF here is the lean build of third_party/mupdf (nav_build_mupdf.sh):
 * PDF only, no JavaScript engine compiled in (FZ_ENABLE_JS=0), no network
 * code. On top of that:
 *   - a counting allocator refuses past DR_HELPER_MEM_CAP, so a hostile
 *     document meets an out-of-memory error inside MuPDF (the Job object's
 *     ProcessMemoryLimit is the backstop above it);
 *   - JPX (JPEG 2000) is off unless the UI says the document is from a
 *     Teletext host (DR_F_JPX; fz_nav_set_jpx_allowed, NAVIGATOR-CHANGES.md);
 *   - pages are rendered only, onto white: no links followed, no forms, no
 *     actions; a rendered side is never larger than DR_MAX_PIXELS_SIDE.
 * The UI's watchdog kills this process if a reply is late.
 *
 * B3 (docs/2026-12-06_Document_Viewer_B3.md): the UI says which kind it sent
 * (DR_F_DJVU). Only that kind's library is started. A DjVu's memory is
 * bounded by the Job object alone: DjVuLibre allocates for itself.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "mupdf/fitz.h"
#include "docrender_proto.h"
#include "docrender_client.h"
#include "docrender_djvu.h"

#define DR_HELPER_MEM_CAP  ((size_t)768 * 1024 * 1024)

static HANDLE g_in = INVALID_HANDLE_VALUE, g_out = INVALID_HANDLE_VALUE;

/* ---- the counting allocator --------------------------------------- */

typedef struct { size_t size; size_t pad; } DrBlock;   /* 16 bytes: keeps alignment */
static volatile LONG64 g_used = 0;

static void *dr_malloc(void *u, size_t n)
{
    DrBlock *b;
    (void)u;
    if (n > DR_HELPER_MEM_CAP || (size_t)g_used + n > DR_HELPER_MEM_CAP) return NULL;
    b = (DrBlock *)malloc(sizeof(DrBlock) + n);
    if (!b) return NULL;
    b->size = n;
    InterlockedAdd64(&g_used, (LONG64)n);
    return b + 1;
}

static void dr_free(void *u, void *p)
{
    DrBlock *b;
    (void)u;
    if (!p) return;
    b = (DrBlock *)p - 1;
    InterlockedAdd64(&g_used, -(LONG64)b->size);
    free(b);
}

static void *dr_realloc(void *u, void *p, size_t n)
{
    DrBlock *b, *nb;
    size_t old;
    if (!p) return dr_malloc(u, n);
    if (n == 0) { dr_free(u, p); return NULL; }
    b = (DrBlock *)p - 1;
    old = b->size;
    if (n > old && (size_t)g_used + (n - old) > DR_HELPER_MEM_CAP) return NULL;
    nb = (DrBlock *)realloc(b, sizeof(DrBlock) + n);
    if (!nb) return NULL;
    nb->size = n;
    InterlockedAdd64(&g_used, (LONG64)n - (LONG64)old);
    return nb + 1;
}

static const fz_alloc_context g_alloc = { NULL, dr_malloc, dr_realloc, dr_free };

/* ---- the pipe ------------------------------------------------------ */

static int dr_read_all(void *buf, uint32_t n)
{
    unsigned char *p = (unsigned char *)buf;
    while (n) {
        DWORD got = 0;
        if (!ReadFile(g_in, p, n > 0x100000 ? 0x100000 : n, &got, NULL) || got == 0) return 0;
        p += got; n -= got;
    }
    return 1;
}

static int dr_write_all(const void *buf, uint32_t n)
{
    const unsigned char *p = (const unsigned char *)buf;
    while (n) {
        DWORD put = 0;
        if (!WriteFile(g_out, p, n > 0x100000 ? 0x100000 : n, &put, NULL) || put == 0) return 0;
        p += put; n -= put;
    }
    return 1;
}

static int dr_send(uint32_t type, const void *a, uint32_t alen, const void *b, uint32_t blen)
{
    DrHeader h;
    h.magic = DR_MAGIC; h.type = type; h.len = alen + blen;
    return dr_write_all(&h, sizeof h) && (!alen || dr_write_all(a, alen)) && (!blen || dr_write_all(b, blen));
}

static int dr_error(uint32_t code, const char *text)
{
    return dr_send(DR_ERROR, &code, 4, text, (uint32_t)strlen(text));
}

/* ---- rendering ------------------------------------------------------ */

float dr_page_scale(unsigned mode, unsigned zoom_permille,
                    unsigned box_w, unsigned box_h, float pw, float ph)
{
    float s;
    if (mode == DR_MODE_FIT_WIDTH && box_w > 0)
        s = (float)box_w / pw;
    else if (mode == DR_MODE_ZOOM)
        s = (float)zoom_permille / 1000.0f * 96.0f / 72.0f;
    else {
        float sx = box_w > 0 ? (float)box_w / pw : 1.0f;
        float sy = box_h > 0 ? (float)box_h / ph : 1.0f;
        s = sx < sy ? sx : sy;
    }
    if (s <= 0) s = 1.0f;
    if (pw * s > DR_MAX_PIXELS_SIDE) s = DR_MAX_PIXELS_SIDE / pw;   /* the side caps */
    if (ph * s > DR_MAX_PIXELS_SIDE) s = DR_MAX_PIXELS_SIDE / ph;
    return s;
}

static void dh_send_page(uint32_t page, int w, int h, float pw, float ph, const unsigned char *bgra)
{
    uint32_t hd[5];
    hd[0] = page; hd[1] = (uint32_t)w; hd[2] = (uint32_t)h;
    hd[3] = (uint32_t)(pw * 100.0f); hd[4] = (uint32_t)(ph * 100.0f);
    dr_send(DR_PAGE, hd, sizeof hd, bgra, (uint32_t)((size_t)w * h * 4));
}

static void dh_render_djvu(DjvuDoc *dj, const unsigned char *p, uint32_t n)
{
    uint32_t a[5];
    DjvuImage im;
    if (n < sizeof a) { dr_error(DR_ERR_PROTO, "short render request"); return; }
    memcpy(a, p, sizeof a);
    if (!djvu_doc_render(dj, (int)a[0], a[1], a[2], a[3], a[4], &im)) {
        dr_error(DR_ERR_PAGE, "page could not be drawn");
        return;
    }
    dh_send_page(a[0], im.w, im.h, im.page_w_pt, im.page_h_pt, im.bgra);
    free(im.bgra);
}

static void dh_render(fz_context *ctx, fz_document *doc, const unsigned char *p, uint32_t n)
{
    uint32_t a[5];
    fz_page *page = NULL;
    fz_pixmap *pix = NULL;
    fz_device *dev = NULL;
    unsigned char *bgra = NULL;
    int w = 0, h = 0, failed = 0;
    float pw = 0, ph = 0;
    if (n < sizeof a) { dr_error(DR_ERR_PROTO, "short render request"); return; }
    memcpy(a, p, sizeof a);

    fz_var(page); fz_var(pix); fz_var(dev); fz_var(bgra);
    fz_try(ctx)
    {
        fz_rect b;
        fz_matrix ctm;
        fz_irect box;
        float s;
        fz_cookie cookie;
        int x, y, stride;
        const unsigned char *src;

        memset(&cookie, 0, sizeof cookie);
        page = fz_load_page(ctx, doc, (int)a[0]);
        b = fz_bound_page(ctx, page);
        pw = b.x1 - b.x0; ph = b.y1 - b.y0;
        if (pw <= 0 || ph <= 0) fz_throw(ctx, FZ_ERROR_FORMAT, "empty page");
        s = dr_page_scale(a[1], a[2], a[3], a[4], pw, ph);
        ctm = fz_scale(s, s);
        box = fz_round_rect(fz_transform_rect(b, ctm));
        if (box.x1 - box.x0 > DR_MAX_PIXELS_SIDE) box.x1 = box.x0 + DR_MAX_PIXELS_SIDE;
        if (box.y1 - box.y0 > DR_MAX_PIXELS_SIDE) box.y1 = box.y0 + DR_MAX_PIXELS_SIDE;
        pix = fz_new_pixmap_with_bbox(ctx, fz_device_bgr(ctx), box, NULL, 0);
        fz_clear_pixmap_with_value(ctx, pix, 255);          /* white paper */
        dev = fz_new_draw_device(ctx, fz_identity, pix);
        fz_run_page(ctx, page, dev, ctm, &cookie);
        fz_close_device(ctx, dev);
        w = fz_pixmap_width(ctx, pix);
        h = fz_pixmap_height(ctx, pix);
        stride = fz_pixmap_stride(ctx, pix);
        src = fz_pixmap_samples(ctx, pix);
        bgra = (unsigned char *)fz_malloc(ctx, (size_t)w * h * 4);
        for (y = 0; y < h; y++) {
            const unsigned char *s3 = src + (size_t)y * stride;
            unsigned char *d4 = bgra + (size_t)y * w * 4;
            for (x = 0; x < w; x++) { d4[0] = s3[0]; d4[1] = s3[1]; d4[2] = s3[2]; d4[3] = 255; s3 += 3; d4 += 4; }
        }
    }
    fz_always(ctx)
    {
        fz_drop_device(ctx, dev);
        fz_drop_pixmap(ctx, pix);
        fz_drop_page(ctx, page);
    }
    fz_catch(ctx)
    {
        failed = 1;
    }
    if (failed || !bgra) {
        fz_free(ctx, bgra);
        dr_error(DR_ERR_PAGE, "page could not be drawn");
        return;
    }
    dh_send_page(a[0], w, h, pw, ph, bgra);
    fz_free(ctx, bgra);
}

static int dr_parse_handle(const wchar_t *s, HANDLE *out)
{
    unsigned long long v = 0;
    if (!s || !*s) return 0;
    v = wcstoull(s, NULL, 16);
    if (!v) return 0;
    *out = (HANDLE)(uintptr_t)v;
    return 1;
}

int docrender_helper_main(void)
{
    int argc = 0, selftest = 0, i;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    fz_context *ctx = NULL;
    fz_document *doc = NULL;
    DjvuDoc *dj = NULL;
    unsigned char *docbytes = NULL;
    uint32_t doclen = 0, flags = 0;
    DrHeader h;

    /* no error boxes from this process, ever: a fault ends it */
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    if (!argv || argc < 4 || !dr_parse_handle(argv[2], &g_in) || !dr_parse_handle(argv[3], &g_out))
        return 2;
    for (i = 4; i < argc; i++) if (wcscmp(argv[i], L"--selftest") == 0) selftest = 1;
    LocalFree(argv);

    /* the document first */
    if (!dr_read_all(&h, sizeof h) || h.magic != DR_MAGIC || h.type != DR_DOC || h.len < 4 || h.len > DR_MAX_PAYLOAD)
        return 3;
    if (!dr_read_all(&flags, 4)) return 3;
    doclen = h.len - 4;
    docbytes = (unsigned char *)malloc(doclen ? doclen : 1);
    if (!docbytes || !dr_read_all(docbytes, doclen)) return 3;

    if (flags & DR_F_DJVU) {
        uint32_t info[2] = { 0, 0 };
        int pages = 0;
        dj = djvu_doc_open(docbytes, doclen, &pages);
        free(docbytes);                        /* DjVuLibre keeps its own copy */
        docbytes = NULL;
        if (!dj) { dr_error(DR_ERR_OPEN, "not a DjVu document that can be opened"); return 5; }
        info[0] = (uint32_t)pages;
        dr_send(DR_INFO, info, sizeof info, NULL, 0);
        goto serve;
    }

    ctx = fz_new_context(&g_alloc, NULL, (size_t)64 * 1024 * 1024);
    if (!ctx) { dr_error(DR_ERR_MEMORY, "no context"); return 4; }
    fz_nav_set_jpx_allowed((flags & DR_F_JPX) ? 1 : 0);
    fz_var(doc);

    fz_try(ctx)
    {
        fz_stream *st = NULL;
        char title[512];
        uint32_t info[2];
        fz_register_document_handlers(ctx);
        st = fz_open_memory(ctx, docbytes, doclen);
        fz_try(ctx)
            doc = fz_open_document_with_stream(ctx, "application/pdf", st);
        fz_always(ctx)
            fz_drop_stream(ctx, st);
        fz_catch(ctx)
            fz_rethrow(ctx);
        title[0] = 0;
        if (fz_lookup_metadata(ctx, doc, FZ_META_INFO_TITLE, title, sizeof title) < 0) title[0] = 0;
        title[sizeof title - 1] = 0;
        info[0] = (uint32_t)fz_count_pages(ctx, doc);
        info[1] = (uint32_t)strlen(title);
        dr_send(DR_INFO, info, sizeof info, title, info[1]);
    }
    fz_catch(ctx)
    {
        dr_error(DR_ERR_OPEN, "not a PDF document that can be opened");
        fz_drop_document(ctx, doc);
        fz_drop_context(ctx);
        return 5;
    }

serve:
    for (;;) {
        unsigned char *p = NULL;
        if (!dr_read_all(&h, sizeof h) || h.magic != DR_MAGIC || h.len > 1024 * 1024) break;
        if (h.len) {
            p = (unsigned char *)malloc(h.len);
            if (!p || !dr_read_all(p, h.len)) { free(p); break; }
        }
        if (h.type == DR_RENDER) {
            if (dj) dh_render_djvu(dj, p, h.len);
            else dh_render(ctx, doc, p, h.len);
        }
        else if (h.type == DR_SELFTEST && selftest) {
            char res[600];
            docrender_selftest_run(p, h.len, res, sizeof res);
            dr_send(DR_SELFRES, res, (uint32_t)strlen(res), NULL, 0);
        }
        else if (h.type == DR_QUIT) { free(p); break; }
        else dr_error(DR_ERR_PROTO, "unknown request");
        free(p);
    }
    if (dj) { djvu_doc_close(dj); return 0; }
    fz_drop_document(ctx, doc);
    fz_drop_context(ctx);
    free(docbytes);
    return 0;
}
