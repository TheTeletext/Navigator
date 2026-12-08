/*
 * suite_shell.h - Public interface shared across Navigator's shell and modules.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * This file is part of Teletext Navigator.
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 */

#ifndef SUITE_SHELL_H
#define SUITE_SHELL_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "suite_version.h"

/* The version is single-sourced in suite_version.h, which suite.rc and
 * the MSI build read too. This alias is kept because the title bar and
 * the About box have always spelled it this way. */
#define SUITE_VERSION_STRING SUITE_VERSION_DISPLAY

/* The display name. Both names and the composed window title live in
 * suite_version.h so the application and the MSI read the same source.
 * SUITE_APP_TITLE is the LONG name and is what message-box captions and
 * the About dialog use. */
#define SUITE_APP_TITLE      SUITE_APP_NAME_LONG

/* Module descriptor: one row per protocol module. See BLUEPRINT section 3.3.
 * on_resize and on_command are optional (may be NULL).
 *   on_resize:  called when the content panel changes size; modules with
 *               multiple controls (e.g. WAIS list + view pane) reflow here.
 *   on_command: called when a WM_COMMAND arrives at the content panel
 *               (from buttons, edits, listboxes inside the panel). Returns
 *               TRUE if the module handled the notification. */
typedef struct suite_module {
    const char *button_label;
    int         command_id;
    void      (*on_activate)(HWND content_panel);
    void      (*on_deactivate)(HWND content_panel);
    void      (*on_resize)(HWND content_panel, int w, int h);
    BOOL      (*on_command)(HWND content_panel, WPARAM wParam, LPARAM lParam);
    BOOL      (*has_unsaved_state)(void);
    /* Navigator 2.1 (2026-11-30, docs/2026-11-30_NAVIGATOR_21_GEMINI_SECURE_PHASE2.md):
     * TRUE for a module that has NO ribbon button and is opened only from
     * its Active Desktop icon (ARPANET FTP-Mail). It stays in the module
     * table because the desktop opens a module by looking its command id
     * up there (suite_set_active_module). The default, FALSE, is a ribbon
     * tab, so a row that leaves this out is never silently hidden. */
    BOOL        desktop_only;
} suite_module_t;

/* Module command IDs (Phase 6a F1-F6 ordering). Exposed here so the
 * Active Desktop module (Phase 6b) can call suite_set_active_module
 * with the right id when a Channel Bar item or a ticker link click
 * needs to hand off to Retro Web (F2). */
#define SUITE_ID_BTN_BASE     100
#define SUITE_ID_BTN_WAIS     (SUITE_ID_BTN_BASE + 0)
#define SUITE_ID_BTN_ARPAMAIL (SUITE_ID_BTN_BASE + 1)
#define SUITE_ID_BTN_WEB      (SUITE_ID_BTN_BASE + 2)
#define SUITE_ID_BTN_DESKTOP  (SUITE_ID_BTN_BASE + 3)  /* retired 2026-08-01 */
#define SUITE_ID_BTN_RIPSCRIP (SUITE_ID_BTN_BASE + 9)
#define SUITE_ID_BTN_GOPHER   (SUITE_ID_BTN_BASE + 4)
#define SUITE_ID_BTN_TELNET   (SUITE_ID_BTN_BASE + 5)
#define SUITE_ID_BTN_CUSEEME  (SUITE_ID_BTN_BASE + 6)
#define SUITE_ID_BTN_IRC      (SUITE_ID_BTN_BASE + 7)
#define SUITE_ID_BTN_ARCHIE   (SUITE_ID_BTN_BASE + 8)
/* SUITE_ID_BTN_BASE + 10 was the external-player NABU tab, retired
 * 2026-08-07. The id is left unused rather than recycled, so an old
 * WM_COMMAND from anywhere cannot land on a different tab. */
#define SUITE_ID_BTN_NABUNAT  (SUITE_ID_BTN_BASE + 11)
#define SUITE_ID_BTN_NAPLPS   (SUITE_ID_BTN_BASE + 12)
#define SUITE_ID_BTN_GWBASIC  (SUITE_ID_BTN_BASE + 13)  /* 2026-10-20 */
#define SUITE_ID_BTN_FTP      (SUITE_ID_BTN_BASE + 14)  /* 2026-11-12, docs/2026-11-12_FTP_TAB.md */
#define SUITE_ID_BTN_NEWSGROUPS (SUITE_ID_BTN_BASE + 15) /* 2026-11-13, docs/2026-11-13_NETNEWS_TAB.md */
#define SUITE_ID_BTN_BBS      (SUITE_ID_BTN_BASE + 16)  /* 2026-11-15, docs/2026-11-15_NAVIGATOR_17_BBS_TAB.md */
#define SUITE_ID_BTN_DICT     (SUITE_ID_BTN_BASE + 18)  /* 2026-12-06, Navigator 2.1, docs/2026-12-06_DICT_Phase2_Navigator_Client.md */
#define SUITE_ID_BTN_GEMINI   (SUITE_ID_BTN_BASE + 17)  /* 2026-11-30, Navigator 2.1, docs/2026-11-30_NAVIGATOR_21_GEMINI_SECURE_PHASE2.md */
/* Navigator 1.5: the Home launcher, the first ribbon button and the
 * launch default. Kept apart from the tab block so no old id moves. */
#define SUITE_ID_HOME         150
/* 2026-12-05 (docs/2026-12-05_Navigator_Newspaper_Module.md): the
 * Newspaper, a desktop_only module like ARPANET: a g_modules[] row with
 * desktop_only TRUE (and its parallel g_ribbon[] row, for the F1 topic),
 * so no ribbon button and the 1280 x 960 minimum is unchanged. Opened by
 * suite_set_active_module from its Active Desktop icon. Kept beside SUITE_ID_HOME, outside the tab
 * block, so no old id moves. */
#define SUITE_ID_NEWSPAPER    151
/* 2026-12-06 (docs/2026-12-06_Document_Viewer_B1.md): the Document
 * module (PDF and DjVu from the Web tab's links). desktop_only like
 * ARPANET and the Newspaper, but with NO desktop icon either: only the
 * Web tab opens it (web_navigate_ex), with suite_set_active_module. */
#define SUITE_ID_DOCUMENT     152

/* Amendment 4: drag-resize gate. The shell sets a flag while the user
 * is in a continuous window-edge drag (WM_ENTERSIZEMOVE ..
 * WM_EXITSIZEMOVE) so MF-based modules can suppress per-frame
 * IMFMediaEngineEx::UpdateVideoStream calls that would stall the
 * swap chain. WM_APP_RESIZE_ENDED is broadcast to the active content
 * window on WM_EXITSIZEMOVE so the module can do one explicit
 * swap-chain rebuild at the stabilized size. */
#define WM_APP_RESIZE_ENDED  (WM_APP + 17)
BOOL suite_shell_in_user_resize(void);

/* Status line API exposed to modules. */
void suite_set_status(const char *text);

/* Compute centered (x, y) screen coordinates for a popup of size
 * (w, h) anchored on Navigator's top-level window. The hint HWND can
 * be any HWND owned by Navigator (a child control, the content
 * panel, or the main window itself); GetAncestor(GA_ROOT) climbs to
 * the top-level. If the lookup fails the result falls back to a
 * screen-centered position. Used by the audio status window and the
 * F3 image viewer so popups follow Navigator onto a secondary
 * monitor instead of leaping to the primary. */
void suite_center_popup(HWND hint_hwnd, int w, int h, int *out_x, int *out_y);

/* Phase 6b cross-module switch. Activates the module with the given
 * command id (one of SUITE_ID_BTN_*). No-op if the id is unknown or
 * if the module is already active. The standing unsaved-content
 * confirmation discipline in switch_to_module still applies. */
void suite_set_active_module(int command_id);

/* The status bar's progress well (2026-11-11,
 * docs/2026-11-11_STATUS_PROGRESS.md): pct 0..100 shows the Windows 3.1
 * bar (refshots/ref18: a sunken well, a dark fill, the percentage in bold)
 * at the status bar's right end; pct -1 empties it. Since Navigator 2.0
 * (2026-11-23, part 5) the well is always shown, on every tab, empty when
 * idle (window text "" then, "NN%" while filled). A fill is shown ONLY for
 * a load with a real total (never an estimate). owner is the calling
 * tab's ribbon id (SUITE_ID_BTN_*): ignored unless that tab is active, and
 * a tab switch hides the bar. UI thread only; workers report through
 * their tab's own timer. */
void suite_set_progress(int owner, int pct);

/* The Gopher+ lamp (2026-11-22, docs/2026-11-22_GOPHER_PLUS_LAMP.md,
 * refshots/ref47): a VFD readout at the status bar's far right (a progress
 * well, when shown, sits to its left). state -1 hides it, 0 dark, 1 lit.
 * owner is the calling tab's ribbon id: ignored unless that tab is active,
 * and a tab switch hides it (the tab shows it again on activate). A status
 * light only. Its window text ("Gopher+ lamp: lit" / "...: dark") is
 * readable by a test harness. UI thread only. */
void suite_set_gopher_lamp(int owner, int state);

/* Navigator 2.0 (2026-11-23, docs/2026-11-23_NAVIGATOR_2.0_UI.md, part 2):
 * the lamp is no longer in the status bar. It is a child of the content
 * window, SUITE_LAMP_W x SUITE_LAMP_H, and the Gopher tab places it with
 * its right edge at `right` and its top at `top` (content client
 * coordinates): just above the menu, below the Stop button. */
#define SUITE_LAMP_W 76
#define SUITE_LAMP_H 16
void suite_place_gopher_lamp(int right, int top);

/* Shared GDI resources, owned by suite_fonts. */
extern HFONT  g_hFontUI;
extern HFONT  g_hFontOutput;
extern HBRUSH g_hBrushBlack;

void suite_fonts_init(void);
void suite_fonts_cleanup(void);

/* About dialog. */
void suite_about_show(HWND parent);

/* Help > Check for Updates. Implemented in suite_update.c. */
#include "suite_update.h"

/* Module entry points, implemented in <module>_module.c. */
/* The FTP tab (2026-11-12): anonymous, download-only; ftp_module.c. */
void ftp_module_activate(HWND content);
void ftp_module_deactivate(HWND content);
void ftp_module_resize(HWND content, int w, int h);
BOOL ftp_module_on_command(HWND content, WPARAM wParam, LPARAM lParam);
BOOL ftp_module_has_unsaved(void);
void ftp_module_shutdown(void);
/* Open an ftp:// URL in the FTP tab (the Web tab diverts them here). */
void ftp_module_open_url(const char *url);

/* The Newsgroups tab (2026-11-13): a read-only Netnews reader (RFC 3977);
 * newsgroups_module.c. */
void newsgroups_module_activate(HWND content);
void newsgroups_module_deactivate(HWND content);
void newsgroups_module_resize(HWND content, int w, int h);
BOOL newsgroups_module_on_command(HWND content, WPARAM wParam, LPARAM lParam);
BOOL newsgroups_module_has_unsaved(void);
void newsgroups_module_shutdown(void);

void wais_module_activate(HWND content);
void wais_module_deactivate(HWND content);
void wais_module_resize(HWND content, int w, int h);
BOOL wais_module_on_command(HWND content, WPARAM wParam, LPARAM lParam);
BOOL wais_module_has_unsaved(void);

void arpamail_module_activate(HWND content);
void arpamail_module_deactivate(HWND content);
void arpamail_module_resize(HWND content, int w, int h);
BOOL arpamail_module_on_command(HWND content, WPARAM wParam, LPARAM lParam);
BOOL arpamail_module_has_unsaved(void);

/* The Dictionary tab (Navigator 2.1, 2026-12-06): dict_module.c. */
void dict_module_activate(HWND content);
void dict_module_deactivate(HWND content);
void dict_module_resize(HWND content, int w, int h);
BOOL dict_module_on_command(HWND content, WPARAM wParam, LPARAM lParam);
BOOL dict_module_has_unsaved(void);

/* The Gemini tab (Navigator 2.1, 2026-11-30): gemini_module.c. */
void gemini_module_activate(HWND content);
void gemini_module_deactivate(HWND content);
void gemini_module_resize(HWND content, int w, int h);
BOOL gemini_module_on_command(HWND content, WPARAM wParam, LPARAM lParam);
BOOL gemini_module_has_unsaved(void);

void web_module_activate(HWND content);
void web_module_deactivate(HWND content);
void web_module_resize(HWND content, int w, int h);
BOOL web_module_on_command(HWND content, WPARAM wParam, LPARAM lParam);
BOOL web_module_has_unsaved(void);

/* Phase 6a: Active Desktop module skeleton (the Channel Bar / scene
 * / ticker arrive in Phase 6b per the Active Channel blueprint).
 *
 * Not part of the tab bar; these entry points are declared but unused
 * by Navigator. */
void activedesktop_module_activate(HWND content);
void activedesktop_module_deactivate(HWND content);
void activedesktop_module_resize(HWND content, int w, int h);
BOOL activedesktop_module_on_command(HWND content, WPARAM wParam, LPARAM lParam);
BOOL activedesktop_module_has_unsaved(void);

/* Gopher and Terminal (Telnet) tabs (placeholders in Phase 6a; real
 * engines since). */
void gopher_module_activate(HWND content);
void gopher_module_deactivate(HWND content);
void gopher_module_resize(HWND content, int w, int h);
BOOL gopher_module_on_command(HWND content, WPARAM wParam, LPARAM lParam);
BOOL gopher_module_has_unsaved(void);

void telnet_module_activate(HWND content);
void telnet_module_deactivate(HWND content);
void telnet_module_resize(HWND content, int w, int h);
BOOL telnet_module_on_command(HWND content, WPARAM wParam, LPARAM lParam);
BOOL telnet_module_has_unsaved(void);

/* F7: CU-SeeMe Live TV (receive-only CU-SeeMe client). */
void cuseeme_module_activate(HWND content);
void cuseeme_module_deactivate(HWND content);
void cuseeme_module_resize(HWND content, int w, int h);
BOOL cuseeme_module_on_command(HWND content, WPARAM wParam, LPARAM lParam);
BOOL cuseeme_module_has_unsaved(void);

/* F8: IRC (receive-only IRCv3 broadcast viewer for #retro). */
void irc_module_activate(HWND content);
void irc_module_deactivate(HWND content);
void irc_module_resize(HWND content, int w, int h);
BOOL irc_module_on_command(HWND content, WPARAM wParam, LPARAM lParam);
BOOL irc_module_has_unsaved(void);

/* RIPscrip 1.54 graphical terminal (native EGA renderer over the shared
 * telnet transport). */
void ripscrip_module_activate(HWND content);
void ripscrip_module_deactivate(HWND content);
void ripscrip_module_resize(HWND content, int w, int h);
BOOL ripscrip_module_on_command(HWND content, WPARAM wParam, LPARAM lParam);
BOOL ripscrip_module_has_unsaved(void);

/* The external-player NABU tab, which launched the bundled NABU-only
 * emulator as a separate process, was retired on 2026-08-07 and its
 * prototypes removed with it. The in-Navigator port below took over the name.
 * See docs/2026-08-07_NABU_CONNECTION_PANEL.md. */

/* NABU Native. The in-Navigator port of Marduk: the machine runs on a worker
 * thread inside this process and its screen is drawn in the tab. Separate
 * from the NABU tab above, which launches the bundled emulator as its own
 * process and is what ships today; Phase 4 folds the two together. */
void nabu_native_module_activate(HWND content);
void nabu_native_module_deactivate(HWND content);
void nabu_native_module_resize(HWND content, int w, int h);
BOOL nabu_native_module_on_command(HWND content, WPARAM wParam, LPARAM lParam);
BOOL nabu_native_module_has_unsaved(void);

void gwbasic_module_activate(HWND content);
void gwbasic_module_deactivate(HWND content);
void gwbasic_module_resize(HWND content, int w, int h);
BOOL gwbasic_module_on_command(HWND content, WPARAM wParam, LPARAM lParam);
BOOL gwbasic_module_has_unsaved(void);

/* NAPLPS (videotex). A clean-room videotex terminal: the decoder and the
 * 256x200 SRM raster are in naplps_decode.[ch] and naplps_surface.[ch],
 * derived from ANSI X3.110-1983 / CSA T500-1983. Opens local .nap frames
 * and connects over the shared telnet transport. */
void naplps_module_activate(HWND content);
void naplps_module_deactivate(HWND content);
void naplps_module_resize(HWND content, int w, int h);
BOOL naplps_module_on_command(HWND content, WPARAM wParam, LPARAM lParam);
BOOL naplps_module_has_unsaved(void);

/* Archie Search (native Prospero/ARDP client, tab immediately after WAIS). */
void archie_module_activate(HWND content);
void archie_module_deactivate(HWND content);
void archie_module_resize(HWND content, int w, int h);
BOOL archie_module_on_command(HWND content, WPARAM wParam, LPARAM lParam);
BOOL archie_module_has_unsaved(void);

#endif /* SUITE_SHELL_H */
