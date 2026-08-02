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
// the control help overlay is drawn as a single gamepad column to fit 32
// columns.
//
//
//        swgrph   -      SW screen graphics
//

#include <stdarg.h>

#include "timer.h"
#include "video.h"

#include "sw.h"
#include "swend.h"
#include "swgrpha.h"
#include "swinit.h"
#include "swmain.h"
#include "swmove.h"
#include "swsplat.h"
#include "swstbar.h"
#include "swtext.h"

#ifdef CASIO_LOOPY
#include "lp_profile.h"
#else
#define LP_PROF_ENTER(p) ((void) 0)
#define LP_PROF_LEAVE(p) ((void) 0)
#endif

#define NOTIFICATION_BUF_SIZE ((SCR_WDTH / 8) + 1)
#define NOTIFICATION_TIME_MS  2000

static char notification_buf[NOTIFICATION_BUF_SIZE] = "";
static int notification_time;

void Notification(const char *s, ...)
{
	va_list args;
	va_start(args, s);
	vsnprintf(notification_buf, sizeof(notification_buf), s, args);
	va_end(args);
	notification_time = Timer_GetMS();
}

void swground(GRNDTYPE *gptr, int xstart, int w, ground_render_t render)
{
	if (render == GROUND_RENDER_PREF) {
		render =
		    conf_solidground ? GROUND_RENDER_SOLID : GROUND_RENDER_LINE;
	}
	if (render == GROUND_RENDER_SOLID) {
		Vid_DispGround_Solid(gptr, xstart, w);
	} else {
		Vid_DispGround(gptr, xstart, w);
	}
}

// sdh 14/2/2003: find the color of an object
// always draw bullets white
static inline int ob_color(OBJECTS *ob)
{
	if (ob->ob_type == SHOT) {
		return 3;
	} else {
		return ob->ob_clr;
	}
}

void swputsym(int x, int y, OBJECTS *ob)
{
	Vid_DispSymbol(x, y, ob->ob_symbol, ob_color(ob));
}

static void PrintHelp(void)
{
	const char *name;
	char buf[64];
	int i;
	const struct {
		char *name;
		int key;
	} items[] = {
	    {"Accelerate", KEY_ACCEL}, {"Decelerate", KEY_DECEL},
	    {"Pull Up", KEY_PULLUP},   {"Pull Down", KEY_PULLDOWN},
	    {"Flip Plane", KEY_FLIP},  {"Fire Gun", KEY_FIRE},
	    {"Drop Bomb", KEY_BOMB},   {"Fly Home", KEY_HOME},
#ifdef CASIO_LOOPY
	    // Loopy only: on the desktop this list is the beginner's help and
	    // deliberately covers flying rather than every binding.
	    {"Sound", KEY_SOUND},
#endif
	};

	// We usually only show the help text in novice mode. However, in
	// other single player modes, we do show the help text if the
	// player seems to be really struggling.
	switch (playmode) {
	case PLAYMODE_NOVICE:
		break;
	case PLAYMODE_SINGLE:
	case PLAYMODE_COMPUTER:
		if (consoleplayer->ob_crashcnt < 3) {
			return;
		}
		break;
	default:
		return;
	}

#ifdef CASIO_LOOPY
	// The console has no keyboard, so the two-column keyboard/gamepad
	// layout collapses to a single column of pad bindings -- the keyboard
	// column would have been blank, and the gamepad column at column 21
	// does not fit in the Loopy's 32. The Ctrl-R / Ctrl-Q lines are
	// dropped for the same reason: there is no key to press.
	swcolor(2);
	swposcur(1, 2);
	swputs("GAMEPAD CONTROLS");

	swcolor(3);
	for (i = 0; i < arrlen(items); i++) {
		name = Vid_ControllerButtonName(items[i].key);
		snprintf(buf, sizeof(buf), "%-11s- %s", items[i].name,
		         name != NULL ? name : "");
		swposcur(1, i + 3);
		swputs(buf);
	}
#else
	swcolor(2);
	swposcur(1, 2);
	swputs("BEGINNER'S HELP");
	if (Vid_HaveController()) {
		swposcur(21, 2);
		swputs("GAMEPAD CONTROLS:");
	}

	swcolor(3);
	for (i = 0; i < arrlen(items); i++) {
		snprintf(buf, sizeof(buf), "%-11s- %s", items[i].name,
		         Vid_KeyName(keybindings[items[i].key]));
		swposcur(1, i + 3);
		swputs(buf);
		if (Vid_HaveController()) {
			name = Vid_ControllerButtonName(items[i].key);
			if (name != NULL) {
				swposcur(21, i + 3);
				swputs(name);
			}
		}
	}
	snprintf(buf, sizeof(buf), "%-11s- %s", "Restart", "Ctrl-R");
	swposcur(1, i + 3);
	swputs(buf);
	++i;

	snprintf(buf, sizeof(buf), "%-11s- %s", "End Game", "Ctrl-Q");
	swposcur(1, i + 3);
	swputs(buf);
#endif
}

void swdisp(void)
{
	OBJECTS *ob;

	LP_PROF_ENTER(LP_PHASE_DRAW);

	Vid_ClearBuf();

	// display the status bar
	dispstatusbar();

	// heads up splats
	if (conf_hudsplats) {
		swdispsplats();
	}

	// "the end"
	dispendmessage();

	// Display help text if the player is just starting off. We only
	// show this on the first level, and stop showing it once the
	// player demonstrates the ability to take off successfully.
	if (consoleplayer->ob_athome && !successful_flight && gamenum == 0 &&
	    consoleplayer->ob_state == FLYING) {
		PrintHelp();
	}

	// calculate displx from the player position
	// do sanity checks to make sure we never go out of range
	displx = clamp_range(0, consoleplayer->ob_x - SCR_CENTR,
	                     currgame->gm_max_x - SCR_WDTH - 1);

	// draw objects
	for (ob = objtop; ob; ob = ob->ob_next) {
		int x, y;

		x = ob->ob_x;
		y = ob->ob_y;

		if (ob->ob_drwflg && in_range(displx - ob->ob_symbol->w, x,
		                              displx + SCR_WDTH - 1)) {
			swputsym(x - displx, y, ob);

			if (ob->ob_soundf) {
				(*(ob->ob_soundf))(ob);
			}
		}
	}

	swground(ground + displx, 0, SCR_WDTH, GROUND_RENDER_PREF);

	if (Timer_GetMS() - notification_time < NOTIFICATION_TIME_MS) {
		swposcur(0, 0);
		swcolor(3);
		swputs(notification_buf);
	}

	LP_PROF_LEAVE(LP_PHASE_DRAW);

#ifdef LP_PROFILE
	{
		// Drawn after the span closes, so the profiler never charges
		// the frame for the cost of reporting on it. Row 1 keeps it
		// clear of the notification line above.
		const char *line = LP_ProfileFrame();

		if (line != 0) {
			swposcur(0, 1);
			swcolor(3);
			swputs(line);
		}
	}
#endif

	// need to update the screen as we arent writing
	// directly into vram any more
	Vid_Update();
}

void colorscreen(int color)
{
	// Game-y 19 up to SCR_HGHT-1 inclusive. Vid_Box starts at the top of
	// that span and walks downward for h+1 rows, so h is the span minus one.
	// This was 46,336 single-pixel calls.
	// Vid_Box does not mask, where the per-pixel path used to; keep the
	// guarantee so an out-of-range colour cannot reach the framebuffer.
	Vid_Box(0, SCR_HGHT - 1, SCR_WDTH, SCR_HGHT - 1 - 19, color & 3);
}

//
// 2003-02-14: Code was checked into version control; no further entries
// will be added to this log.
//
// sdh 14/2/2003: change license header to GPL
// 		  fix bullets being colored (should be white)
// sdh 27/7/2002: removed old collision detection code
// sdh 27/6/2002: move to new sopsym_t for symbols
// sdh 26/03/2002: moved all drawing functions into platform specific
//                 files
//                 change CGA_ to Vid_
// sdh 28/10/2001: get_type/set_type removed
// sdh 28/10/2001: moved auxdisp and auxdisp functions here
// sdh 24/10/2001: fix auxdisp buffer
// sdh 21/10/2001: use new obtype_t and obstate_t
// sdh 21/10/2001: rearranged headers, added cvs tags
// sdh 21/10/2001: added #define for solid ground (sopwith 1 style)
// sdh 21/10/2001: reformatted with indent, adjusted some code by hand
//                 to make more readable
// sdh 19/10/2001: removed extern definitions, these are in headers now
//                 shuffled some functions round to shut up the compiler
// sdh 18/10/2001: converted all functions to ANSI-style arguments
//
// 87-03-09        Microsoft compiler.
// 85-11-05        Atari
// 84-06-13        PCjr Speed-up
// 84-02-21        Development
//
