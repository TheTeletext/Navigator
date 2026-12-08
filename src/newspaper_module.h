/*
 * newspaper_module.h - The Newspaper module: The Teletext in BookReader.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * This file is part of Teletext Navigator.
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 *
 * docs/2026-12-05_Navigator_Newspaper_Module.md. A desktop_only shell
 * module (ARPANET's pattern): the content area below the ribbon, reached
 * from the Active Desktop's Newspaper icon, left with START or any ribbon
 * button. A Windows
 * 3.1 strip (Back Issues..., Save PDF..., Print..., the second view's
 * button, "Page N of M") over BookReader (AGPLv3, SERVED by
 * newspaper.teletext.ca, not shipped) in a WebView2 host locked to that
 * origin.
 */
#ifndef NEWSPAPER_MODULE_H
#define NEWSPAPER_MODULE_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

/* The shell's module interface (suite_shell.c g_modules, desktop_only). */
void newspaper_module_activate(HWND content);
void newspaper_module_deactivate(HWND content);
void newspaper_module_resize(HWND content, int w, int h);
BOOL newspaper_module_on_command(HWND content, WPARAM wParam, LPARAM lParam);
BOOL newspaper_module_has_unsaved(void);

#endif /* NEWSPAPER_MODULE_H */
