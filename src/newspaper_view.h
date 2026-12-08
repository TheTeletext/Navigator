/*
 * newspaper_view.h - The Newspaper module's second view: the seam.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * This file is part of Teletext Navigator.
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 *
 * docs/2026-12-05_Navigator_Newspaper_Module.md. The Newspaper module
 * has one view today, the pages (BookReader over WebView2). A
 * second view of the same issue, the native DjVu renderer of a later
 * mission, plugs in here without touching the module:
 *
 *   - it registers ONE provider, once, before the module is first opened
 *     (newspaper_register_alt_view);
 *   - the body then shows the provider's button in its strip ("View as
 *     DjVu" for that mission), enabled only while available() says so
 *     for the issue on screen;
 *   - a click hides the pages view and asks the provider for a child
 *     window in the same well (create); a second click, or opening another
 *     issue, destroys it (destroy) and shows the pages again.
 *
 * With no provider registered (this mission) nothing of it is visible:
 * the button exists, hidden and disabled, so the strip's layout and
 * control ids do not move when the provider arrives.
 */
#ifndef NEWSPAPER_VIEW_H
#define NEWSPAPER_VIEW_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

typedef enum {
    NEWS_VIEW_PAGES = 0,     /* BookReader: the default and, today, the only view */
    NEWS_VIEW_ALT   = 1      /* the registered provider's view (DjVu, next mission) */
} news_view_kind;

typedef struct news_alt_view {
    /* The strip button's label while the pages are shown ("View as &DjVu")
     * and while the provider's view is shown ("View &Pages"). */
    const char *label_show_alt;
    const char *label_show_pages;
    /* May this issue be shown in the alternate view? is_latest is TRUE for
     * the index's newest evening edition (the only issue with a DjVu).
     * Called on the UI thread whenever the issue on screen changes. */
    BOOL (*available)(const char *issue_id, BOOL is_latest);
    /* A WS_CHILD window of parent showing issue_id; the body sizes it to
     * the well. NULL = could not (the body stays on the pages). */
    HWND (*create)(HWND parent, const char *issue_id);
    void (*destroy)(HWND view);
} news_alt_view;

/* Register the provider (NULL clears). Kept by pointer: pass a static. */
void newspaper_register_alt_view(const news_alt_view *provider);

#endif /* NEWSPAPER_VIEW_H */
