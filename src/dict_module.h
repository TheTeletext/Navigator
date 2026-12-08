/*
 * dict_module.h - the Dictionary tab: a DICT client (RFC 2229).
 *
 * The shell's entry points (dict_module_activate and the rest) are declared
 * in suite_shell.h with the other tabs'.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * This file is part of Teletext Navigator.
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 */
#ifndef DICT_MODULE_H
#define DICT_MODULE_H

/* Switch to the Dictionary tab and look up a dict:// address. An address
 * that cannot be used is explained on the status line there. */
void dict_module_open_url(const char *url);

#endif /* DICT_MODULE_H */
