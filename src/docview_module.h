/*
 * docview_module.h - The Document module: PDF and DjVu documents from the
 *                    Web tab's links.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * This file is part of Teletext Navigator.
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 *
 * docs/2026-12-06_Document_Viewer_B1.md (B1 of the four builds of
 * docs/2026-12-06_Native_PDF_Viewer_Discovery.md). A desktop_only shell
 * module like ARPANET and the Newspaper, but with NO desktop icon and no
 * ribbon button: it is opened only by the Web tab, when a link to a .pdf
 * or .djvu document has been fetched and its bytes really are one. START
 * or any ribbon button leaves it; Web returns to the page with the link.
 *
 * B1 is the host only: it holds the document's bytes and says what they
 * are. The native views (MuPDF in an isolated helper, B2; DjVuLibre, B3)
 * draw into this module later.
 */
#ifndef DOCVIEW_MODULE_H
#define DOCVIEW_MODULE_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <stddef.h>

/* The shell's module interface (suite_shell.c g_modules, desktop_only). */
void docview_module_activate(HWND content);
void docview_module_deactivate(HWND content);
void docview_module_resize(HWND content, int w, int h);
BOOL docview_module_on_command(HWND content, WPARAM wParam, LPARAM lParam);
BOOL docview_module_has_unsaved(void);

/* Show a fetched document. kind is DOC_PDF or DOC_DJVU (doc_kind.h), the
 * bytes' own kind; bytes is malloc'd and OWNED by the module from here
 * (freed when the next document replaces it); url is where it came from
 * (after redirects). Call it AFTER suite_set_active_module(SUITE_ID_DOCUMENT). */
void docview_open(int kind, unsigned char *bytes, size_t len, const char *url);

#endif /* DOCVIEW_MODULE_H */
