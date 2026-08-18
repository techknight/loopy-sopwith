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
// menus are re-laid out for 32 columns and gamepad-only navigation, with
// scroll arrows in place of the keyboard shortcut letters.
//
//
// Menu system for main menu and options menus
//

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "pcsound.h"
#include "timer.h"
#include "video.h"

#include "sw.h"
#include "hiscore.h"
#include "swconf.h"
#include "swend.h"
#include "swmain.h"
#include "swmenu.h"
#include "swsound.h"
#include "swtext.h"
#include "swtitle.h"

#ifdef CASIO_LOOPY
// 32 text columns instead of 40, so the settings column moves left to leave
// room for the longest value string ("Mono Amber", 10 characters).
#define CONFIG_SETTING_COLUMN 22
#else
#define CONFIG_SETTING_COLUMN 28
#endif

static const char menukeys[] = "1234567890ABCDEFGHIJKL";

static void ChangeKeyBinding(const struct menuitem *item)
{
	const struct conf_option *opt;
	const char *config_name = item->user_data;
	int key;

	Vid_ClearBuf();

	swcolor(3);
	swposcur(10, 5);
	swputs("Press the new key for: ");

	swcolor(2);
	swposcur(14, 7);
	swputs(item->label);

	swcolor(1);
	swposcur(1, 22);
	swputs("   ESC - Cancel");

	Vid_Update();

	while ((key = Vid_GetKey()) == 0) {
		Timer_Sleep(50);

		swsndupdate();
		if (ctlbreak()) {
			return;
		}
	}

	if (!strcasecmp(Vid_KeyName(key), "Escape")) {
		return;
	}

	opt = ConfOptionByName(config_name);
	if (opt == NULL) {
		return;
	}
	*opt->value.i = key;
}

enum menu_action ToggleConfigOption(const struct menuitem *item)
{
	const char *config_name = item->user_data;
	const struct conf_option *opt;

	opt = ConfOptionByName(config_name);
	if (opt == NULL) {
		return MENU_ACTION_NONE;
	}
	switch (opt->type) {
	case CONF_BOOL:
		*opt->value.b = !*opt->value.b;
		break;
	case CONF_INT:
		// TODO: This should not be a special case.
		if (!strcasecmp(opt->name, "conf_video_palette")) {
			*opt->value.i =
			    (*opt->value.i + 1) % Vid_GetNumVideoPalettes();
			Vid_SetVideoPalette(*opt->value.i);
		}
		break;
	case CONF_KEY:
		ChangeKeyBinding(item);
		break;
	default:
		break;
	}

	// reset the screen if we need to
	if (opt->value.b == &vid_fullscreen) {
		Vid_Reset();
	}

	swsaveconf();

	return MENU_ACTION_NONE;
}

void FullscreenBackground(void *_title)
{
	const char *title = _title;
	int title_len = strlen(title), x = 19 - title_len / 2;

	// Planes on the menus look decorative but serve a real
	// purpose: they give you an impression of what the game will
	// look like under the different palettes.
	Vid_DispSymbol(x * 8 - 32, SCR_HGHT - 10, &symbol_plane[0].sym[0],
	               FACTION_PLAYER1);
	Vid_DispSymbol((x + title_len) * 8 + 16, SCR_HGHT - 10,
	               &symbol_plane[0].sym[6], FACTION_PLAYER2);

	swcolor(2);
	swposcur(x, 2);
	swputs(title);

	swcolor(1);

#ifdef CASIO_LOOPY
	// No keyboard, so spell out what each gamepad button does here. The
	// longest line is 29 characters, which fits the 32-column screen at
	// column 1. Menu entries occupy rows 5 upwards, so rows 20-23 are free.
	// See Vid_ControllerMenuKey in platform/lp_video.c for the bindings.
	swposcur(1, 20);
	swputs("A - Change Selected Option");
	swposcur(1, 21);
	swputs("B - Exit Menu");
	swposcur(1, 22);
	swputs("C - Reset Settings to Default");
	swposcur(1, 23);
	swputs("D - Reset High Score Table");
#else
	swposcur(1, 22);
	swputs("   ESC - Exit Menu");
#endif

	swposcur(0, 5);
}

static void DrawConfigOption(const struct menuitem *item)
{
	const struct conf_option *opt;
	int x, y;

	GetCursorPosition(&x, &y);
	if (x >= CONFIG_SETTING_COLUMN) {
		++y;
	}
	swposcur(CONFIG_SETTING_COLUMN, y);

	opt = ConfOptionByName(item->user_data);
	if (opt == NULL) {
		return;
	}
	switch (opt->type) {
	case CONF_BOOL:
		swputs(*opt->value.b ? "on" : "off");
		break;
	case CONF_INT:
		if (!strcasecmp(opt->name, "conf_video_palette")) {
			swputs(Vid_GetVideoPaletteName(*opt->value.i));
		}
		break;
	case CONF_KEY:
		swputs(Vid_KeyName(*opt->value.i));
		break;
	default:
		break;
	}
}

static void DrawMenu(const struct menu *menu, int selected)
{
	const struct menuitem *items = menu->items;
	int i, y, keynum;
	char buttons[32];
	int num_buttons = 0;

	Vid_ClearBuf();
	swposcur(0, 0);

#ifdef CASIO_LOOPY
	// Keep the tune moving while we draw.
	//
	// A title screen redraw used to cost upwards of 100ms on real hardware
	// -- some 16,000 single-pixel calls out of uncached cart ROM, plus two
	// waits for vblank. That is nearly two sound ticks, so without these
	// the anthem holds a note for twice its length and then rattles
	// through the backlog one note per frame afterwards, which is heard as
	// a note played too long followed by a missing one. The emulator does
	// not model the ROM fetch penalty, so it never shows up there.
	//
	// Inlining Vid_PlotPixel and turning clrprmpt() into a Vid_Box took
	// most of that out, and the pumps that used to sit inside the fills
	// themselves are gone. These stay: the text and artwork around them are
	// still per-pixel work, and `make PROFILE=1` reports the redraw time
	// (the T field) if the margin needs checking again.
	//
	// swsndupdate() advances at most one tick per call and is paced off
	// the hardware clock, so calling it often is free and cannot run the
	// tune fast; see swsound.c.
	swsndupdate();
#endif

	if (menu->draw_background != NULL) {
		menu->draw_background(menu->draw_background_data);
	}

#ifdef CASIO_LOOPY
	swsndupdate();
#endif

	swcolor(3);

#ifdef CASIO_LOOPY
	// Find the first and last selectable entries so they can be marked
	// with scroll arrows below.
	int first_item = -1, last_item = -1;

	for (i = 0; items[i].label != NULL; ++i) {
		if (strlen(items[i].label) > 0) {
			if (first_item < 0) {
				first_item = i;
			}
			last_item = i;
		}
	}
#endif

	for (i = 0, keynum = 0; items[i].label != NULL; ++i) {
		char *prefix, *suffix;
		char buf[40];
		int key;

		if (strlen(items[i].label) == 0) {
			swputs("\n");
			continue;
		}

		key = items[i].key;
		prefix = i == 0 ? "Key:" : "";
		suffix = "";

		if (key == '1') {
			key = menukeys[keynum];
			++keynum;
			suffix = ":";
		}
		// If we have a game controller connected, we show a
		// cursor and allow navigation using the D-pad.
		if (Vid_HaveController()) {
			prefix = i == selected ? "   \x1a" : "";
			swcolor(i == selected ? 2 : 3);
		} else if (strstr(items[i].label, ">>>")) {
			swcolor(2);
		} else {
			swcolor(3);
		}
#ifdef CASIO_LOOPY
		// There is no keyboard, so the shortcut key shown against each
		// entry is noise on every menu. Draw the label on its own and
		// use the gutter for scroll hints instead.
		snprintf(buf, sizeof(buf), "%s%s", items[i].label, suffix);
#else
		snprintf(buf, sizeof(buf), "%-5s%c - %s%s", prefix, key,
		         items[i].label, suffix);
#endif

		GetCursorPosition(NULL, &y);
#ifdef CASIO_LOOPY
		// The arrow glyphs have to be given as Unicode code points:
		// swputs() decodes UTF-8 and maps to CP437, and a raw
		// 0x18/0x19 byte fails that lookup and silently draws nothing.
		if (i == first_item) {
			swposcur(1, y);
			swputs("↑");
		} else if (i == last_item) {
			swposcur(1, y);
			swputs("↓");
		}
		// Label starts past the gutter. Leaving the cursor here also
		// keeps DrawConfigOption's overrun check (which reads the
		// cursor column) meaningful.
		swposcur(5, y);
#else
		swposcur(0, y);
#endif
		swputs(buf);

		if (num_buttons < sizeof(buttons) - 1) {
			buttons[num_buttons] = key;
			++num_buttons;
		}
		if (strlen(items[i].label) == 0) {
			continue;
		}
		if (items[i].callback == ToggleConfigOption) {
			DrawConfigOption(&items[i]);
		}
		swputs("\n");
	}

	buttons[num_buttons] = '\0';
	Vid_ShowTouchKeys(buttons);

#ifdef CASIO_LOOPY
	swsndupdate();
#endif

	Vid_Update();
}

static const struct menuitem *MenuItemForKey(const struct menu *menu, int key)
{
	const struct menuitem *items = menu->items;
	int i, keynum;

	if (key <= 0) {
		return NULL;
	}

	for (i = 0, keynum = 0; items[i].label != NULL; ++i) {
		int itemkey;
		if (items[i].key == 0) {
			continue;
		} else if (items[i].key == '1') {
			itemkey = menukeys[keynum];
			++keynum;
		} else {
			itemkey = items[i].key;
		}
		if (key == itemkey) {
			return &items[i];
		}
	}

	return NULL;
}

static bool MenuKeypress(const struct menu *menu, enum menu_action *result)
{
	const struct menuitem *pressed;
	enum menu_action a;
	int key;

	key = Vid_GetChar();
	if (key == 0) {
		return true;
	}
	if (key == 27) {
		*result = MENU_ACTION_NONE;
		return false;
	}

	key = toupper(key);

	// check if a number has been pressed for a menu option
	pressed = MenuItemForKey(menu, key);
	if (pressed == NULL) {
		return true;
	}
	if (pressed->callback == NULL) {
		return true;
	}

	a = pressed->callback(pressed);
	if (a == MENU_ACTION_RETURN) {
		*result = MENU_ACTION_RETURN;
		return false;
	}

	return true;
}

static int MoveCursor(const struct menu *menu, int orig_selected, int direction)
{
	const struct menuitem *items = menu->items;
	int selected = orig_selected;

	for (;;) {
		selected += direction;
		if (selected < 0 || items[selected].label == NULL) {
			break;
		}
		if (strlen(items[selected].label) > 0) {
			return selected;
		}
	}

	// Reached top or bottom of list.
	return orig_selected;
}

#ifdef CASIO_LOOPY
// Confirm a reset on screen. Both resets are invisible from the options menu
// otherwise -- the high score one changes nothing on this screen at all -- so
// without this you cannot tell the button press registered. Row 18 sits
// between the settings list and the button legend.
static void ShowMenuMessage(const char *msg)
{
	swcolor(2);
	swposcur(1, 18);
	swputs(msg);
	Vid_Update();
	Timer_Sleep(1500);
}
#endif

static bool ControllerPress(const struct menu *menu, enum menu_action *result,
                            int *selected, bool *acted)
{
	const struct menuitem *i;
	enum menu_action a;
	enum menukey key = Vid_ControllerMenuKey();

	// Anything other than "nothing pressed" changes what should be on
	// screen: a moved cursor, a toggled setting, a reset message. RunMenu
	// uses this to decide whether the menu needs redrawing.
	*acted = key != MENUKEY_NONE;

	switch (key) {
	case MENUKEY_START:
		i = &menu->items[*selected];
		a = i->callback(i);
		if (a == MENU_ACTION_RETURN) {
			*result = MENU_ACTION_RETURN;
			return false;
		}
		return true;

	case MENUKEY_BACK:
		*result = MENU_ACTION_NONE;
		return false;

	case MENUKEY_UP:
		*selected = MoveCursor(menu, *selected, -1);
		return true;

	case MENUKEY_DOWN:
		*selected = MoveCursor(menu, *selected, 1);
		return true;

#ifdef CASIO_LOOPY
	// C and D are the two reset actions, and only on the settings menu --
	// they are destructive, so they must not fire from the title menu
	// where the legend describing them is not even on screen.
	case MENUKEY_C:
		if (menu == &options_menu) {
			ResetConfToDefaults();
			ShowMenuMessage("Settings reset to defaults");
		}
		return true;

	case MENUKEY_D:
		if (menu == &options_menu) {
			ResetHighScoreTable();
			ShowMenuMessage("High score table reset");
		}
		return true;

	// R opens the high-score sticker print flow, and only from the title
	// menu -- it is the gameplay throttle everywhere a game is running,
	// and no other menu has a use for it.
	case MENUKEY_R:
		if (menu == &main_menu) {
			PrintHighScoreFlow();
		}
		return true;
#endif

	default:
		return true;
	}
}

// Present the given menu to the user. Returns zero if escape was pushed
// to exit the menu, or if a >jump item was chosen, it returns the key
// binding associated with it.
enum menu_action RunMenu(const struct menu *menu)
{
	enum menu_action result;
	int selected = 0;
	bool acted = false;
#ifdef CASIO_LOOPY
	bool needs_redraw = true;
	int last_page, page;
#endif

	// Clear out any controller presses from before the menu opened. Each
	// call now reports and clears a single button, so drain until nothing
	// is left; in the common case of nothing pending that is one call.
	while (Vid_ControllerMenuKey() != MENUKEY_NONE) {
	}

#ifdef CASIO_LOOPY
	last_page = swtitlpage();
#endif

	for (;;) {
		int was_selected = selected;

#ifdef CASIO_LOOPY
		// Keep the title music moving. Every other pump point in the
		// game sits in a loop this menu replaces, so without this the
		// tune starts on its first note and stays there.
		swsndupdate();

		// Redraw only when the screen actually changes.
		//
		// Redrawing the whole background costs far more than a field,
		// and the pad is only sampled around the calls that wait for
		// vblank. Doing it every iteration therefore left a long
		// window, in the middle of the redraw, in which a press could
		// begin and end unseen -- which is why menus dropped inputs.
		// Skipping it leaves the loop paced by the vblank wait inside
		// Vid_ControllerMenuKey(), so the pad is sampled every field
		// and a press is acted on within one.
		//
		// The only thing that changes on its own is the title screen
		// alternating to the high score table, so ask swtitle.c which
		// page it would draw and redraw when the answer changes. This
		// replaces a 250ms timer that was firing roughly thirty
		// redraws for every one that painted anything different --
		// each of them a hundred millisecond stall on real hardware.
		page = swtitlpage();
		if (needs_redraw || page != last_page) {
			DrawMenu(menu, selected);
			needs_redraw = false;
			last_page = page;
		}
#else
		DrawMenu(menu, selected);
#endif

		if (ctlbreak()) {
			swend(NULL, false);
		}

		if (!MenuKeypress(menu, &result) ||
		    !ControllerPress(menu, &result, &selected, &acted)) {
			return result;
		}

#ifdef CASIO_LOOPY
		if (acted || selected != was_selected) {
			needs_redraw = true;
		}
#else
		(void) was_selected;
		// Wait for a keypress:
		Timer_Sleep(50);
#endif
	}
}

enum menu_action SubMenu(const struct menuitem *item)
{
	return RunMenu(item->user_data);
}
