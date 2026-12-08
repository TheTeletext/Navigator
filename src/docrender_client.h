/*
 * docrender_client.h - Start and talk to the sandboxed document render
 *                      helper (the UI side).
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * This file is part of Teletext Navigator.
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 *
 * docs/2026-12-06_Document_Viewer_B2.md. One helper per open document:
 * Navigator's own exe as "--doc-render", started SUSPENDED inside an
 * AppContainer with no capabilities (no network) and put in a Job object
 * (a process memory ceiling, one process, kill on close, UI limits) before
 * it runs. Every call blocks the calling thread (use a worker) and is
 * bounded by a watchdog: a late reply kills the helper. After a failure
 * the client is dead; dr_close it.
 */
#ifndef DOCRENDER_CLIENT_H
#define DOCRENDER_CLIENT_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <stddef.h>
#include <stdint.h>

typedef struct DrClient DrClient;

typedef struct DrPageImage {
    int            page;          /* 0-based */
    int            w, h;          /* pixels */
    float          page_w_pt, page_h_pt;
    unsigned char *bgra;          /* w * h * 4, malloc'd: the caller frees */
} DrPageImage;

/* Start a helper for these bytes (copied to it), of kind DOC_PDF or DOC_DJVU
 * (doc_kind.h), and wait for its page count. jpx_allowed is for a PDF only.
 * NULL on failure, with why in err. */
DrClient *dr_open(const unsigned char *bytes, size_t len, int kind, int jpx_allowed,
                  int selftest, char *err, size_t errcap);

int         dr_page_count(DrClient *c);
const char *dr_title(DrClient *c);          /* UTF-8, "" if none */
DWORD       dr_process_id(DrClient *c);

/* Render one page (0-based): mode DR_MODE_* (docrender_proto.h), zoom in
 * per mille of 96 dpi for DR_MODE_ZOOM, the box in pixels for the fits.
 * 1 on success. On a timeout or a crash the helper is gone: 0, and
 * dr_alive() turns 0. A page that cannot be drawn is 0 with the helper alive. */
int dr_render(DrClient *c, int page, int mode, int zoom_permille,
              int box_w, int box_h, DrPageImage *out, char *err, size_t errcap);

/* Gates only (the helper must have been started with selftest): the
 * helper's own report of what it may do (docrender_helper.c). */
int dr_selftest(DrClient *c, int port, const wchar_t *probe_path,
                char *out, size_t cap);

int  dr_alive(DrClient *c);
void dr_close(DrClient *c);                /* ends and frees it; NULL is fine */

/* The watchdog per request, ms (default 15000; [Document] RenderTimeoutMs). */
void dr_set_timeout(DWORD ms);

/* The helper's own entry (docrender_helper.c), from WinMain on
 * "--doc-render <in> <out> [--selftest]". Returns the exit code. */
int docrender_helper_main(void);

/* The helper's self-test (docrender_selftest.c), gates only. */
void docrender_selftest_run(const unsigned char *p, uint32_t n, char *out, size_t cap);

/* Gates only: start this exe as the helper instead of the running one
 * (a headless gate driver runs the shipping TeletextNavigator.exe). */
void dr_set_helper_exe(const wchar_t *exe);

/* Kill the helper now, from any thread (the call in flight then fails).
 * The client stays valid until dr_close. */
void dr_kill(DrClient *c);

#endif /* DOCRENDER_CLIENT_H */
