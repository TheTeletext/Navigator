/*
 * docrender_djvu.h - The render helper's DjVu decoder. Helper side only.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * This file is part of Teletext Navigator.
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 *
 * docs/2026-12-06_Document_Viewer_B3.md.
 */
#ifndef DOCRENDER_DJVU_H
#define DOCRENDER_DJVU_H

#include <stddef.h>

typedef struct DjvuDoc DjvuDoc;

typedef struct DjvuImage {
    int            w, h;                 /* pixels */
    float          page_w_pt, page_h_pt; /* the page's size at its own dpi */
    unsigned char *bgra;                 /* w * h * 4, malloc'd: the caller frees */
} DjvuImage;

/* Open a DjVu document from memory. NULL if it cannot be. */
DjvuDoc *djvu_doc_open(const unsigned char *bytes, size_t len, int *pages);
/* Draw one page (0-based); the request's fields as in DR_RENDER. 1 on success. */
int      djvu_doc_render(DjvuDoc *d, int pageno, unsigned mode, unsigned zoom_permille,
                         unsigned box_w, unsigned box_h, DjvuImage *out);
void     djvu_doc_close(DjvuDoc *d);

/* Pixels per point for a render request, the 6000 px side cap applied
 * (docrender_helper.c). The same for PDF and DjVu. */
float    dr_page_scale(unsigned mode, unsigned zoom_permille,
                       unsigned box_w, unsigned box_h, float page_w_pt, float page_h_pt);

#endif /* DOCRENDER_DJVU_H */
