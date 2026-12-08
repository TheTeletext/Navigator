/*
 * gemini_ui.h - the Gemini tab's modern dialogs: the message box (the
 * certificate refusals, the https message, Page Info) and Settings >
 * Gemini... (the recorded certificates, with Forget).
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 *
 * Navigator 2.1 (2026-11-30, docs/2026-11-30_NAVIGATOR_21_GEMINI_RESTYLE.md):
 * drawn in the tab's lavender style (gemini_style.h), a deliberate modern
 * exception to the Win 3.1 dialogs of the rest of Navigator. Window class
 * "NavGemDialog"; the body is a child "NavGemText" and each button a child
 * "NavGemButton" whose window text is its label, so test harnesses read
 * them as they read any dialog. Enter = the default button, Esc = close.
 */
#ifndef GEMINI_UI_H
#define GEMINI_UI_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Modal. body: UTF-8, LF line ends. width 0 = 480. ok_cancel: OK and
 * Cancel (else OK only). Returns IDOK or IDCANCEL. */
int  gm_message(HWND owner, const char *caption, const char *body, int width, int ok_cancel);

/* A modern popup menu at screen x, y. items[i] NULL = a separator;
 * enabled NULL = all enabled. Up, Down, Enter, Esc; a click outside closes
 * it. Returns the chosen item's 1-based index, or 0. Window class
 * "NavGemMenu". */
int  gm_menu(HWND owner, int x, int y, const wchar_t **items, const int *enabled, int n);

/* A one-line prompt (Go to..., the 10/11 INPUT prompt): the label, an
 * optional soft context line, optional site chips (a chip fills the field
 * with its value), the field pre-filled with initial (selected), masked
 * when asked; OK / Cancel, Enter / Esc. Returns 1 with a malloc'd UTF-8
 * answer in *out (an empty field counts as Cancel), else 0. */
int  gm_prompt(HWND owner, const char *caption, const char *label, const char *context,
               const char *initial, int masked, const char *const *chip_label,
               const char *const *chip_value, int nchips, char **out_utf8);

/* Save As: the file name (editable, pre-filled), the folder (dir, shown),
 * "Change folder..." (the standard folder chooser, only on request), Save
 * / Cancel, and a confirmation before an existing file is replaced.
 * Returns 1 with the full path in path_out, else 0. Writes nothing. */
int  gm_save_dialog(HWND owner, const wchar_t *name, const wchar_t *dir, wchar_t *path_out, size_t cap);

/* Settings > Gemini...: the identities (New, Delete) and the recorded
 * certificates (Forget). Caption "Gemini Settings" since 2026-11-30
 * (identities, docs/2026-11-30_NAVIGATOR_21_GEMINI_CLIENTCERT_PHASE2.md). */
void gemini_pins_dialog(HWND owner);

/* ---- 2026-11-30, identities ---------------------------------------- */

/* The kit's button (window class "NavGemButton"), for the tab's own
 * panels: a click sends WM_COMMAND BN_CLICKED to the parent. */
#define GM_BTN_PRIMARY 1
#define GM_BTN_ONCARD  8
HWND gm_button(HWND parent, int id, const wchar_t *label, int flags);

/* gm_message with its own button labels (ok_label primary). Returns IDOK
 * or IDCANCEL. */
int  gm_message_ex(HWND owner, const char *caption, const char *body, int width,
                   const char *ok_label, const char *cancel_label);

/* New Gemini Identity: Name (no default; the pseudonym note), Valid for
 * 1 / 5 / 10 years (5 preselected), and when host is given the scope:
 * "All of <host>" (preselected) or "Only <part>" (part = the path prefix).
 * Creates the identity (gemini_ident_create) on Create. Returns 1 with
 * its id in id_out and *only_part set, else 0. */
int  gm_identity_new(HWND owner, const char *host, const char *part, int *only_part,
                     char *id_out, size_t cap);

/* Use an Identity: the identities, the same scope choice, Use / New
 * identity... / Cancel. Returns 1 with the chosen id (and *only_part),
 * 2 for "New identity...", 0 cancelled. caption NULL = "Use an Identity". */
int  gm_identity_pick(HWND owner, const char *caption, const char *host, const char *part,
                      const char *exclude_id, int *only_part, char *id_out, size_t cap);

#ifdef __cplusplus
}
#endif
#endif /* GEMINI_UI_H */
