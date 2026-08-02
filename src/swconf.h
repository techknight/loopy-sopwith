//
// Copyright(C) 1984-2000 David L. Clark
// Copyright(C) 2001-2005 Simon Howard
//
// You can redistribute and/or modify this program under the terms of the
// GNU General Public License version 2 as published by the Free Software
// Foundation, or any later version. This program is distributed WITHOUT
// ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
// FITNESS FOR A PARTICULAR PURPOSE.
//
// Modified 2026-08 for the Casio Loopy port (loopy-sopwith):
// declares the reset-settings-to-defaults entry point.
//
//
// Configuration code
//
// Save game settings to a configuration file
//

#ifndef __SWCONF_H__
#define __SWCONF_H__

struct conf_option {
	char *name;
	enum {
		CONF_BOOL,
		CONF_INT,
		CONF_KEY,
	} type;
	union {
		void *v;
		bool *b;
		int *i;
	} value;
};

extern const struct conf_option *ConfOptionByName(const char *name);

extern void swloadconf(void);
extern void swsaveconf(void);

#ifdef CASIO_LOOPY
// Restore all settings to their compiled-in defaults and save.
extern void ResetConfToDefaults(void);
#endif

extern const struct menu options_menu;

#endif
