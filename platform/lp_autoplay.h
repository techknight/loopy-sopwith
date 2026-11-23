//
// Copyright(C) 2026 Derek Quenneville
//
// You can redistribute and/or modify this program under the terms of the
// GNU General Public License version 2 as published by the Free Software
// Foundation, or any later version. This program is distributed WITHOUT
// ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
// FITNESS FOR A PARTICULAR PURPOSE.
//
//
// The autoplay ROM's pilot and menu hand (lp_autoplay.c). Only built into
// an AUTOPLAY=1 cartridge, and into the host harness (host/).
//

#ifndef __LP_AUTOPLAY_H__
#define __LP_AUTOPLAY_H__

#include <stdbool.h>

#include "video.h"

// The explosion seed every autoplay level starts from, so that each run is
// the same, on a console, in LoopyMSE and on the host.
#define LP_AUTOPLAY_SEED 7491u

// The keys for the tic about to be made, put into keysdown[] for
// Vid_GetGameKeys() to read. Call it where the pad would have been read for
// that tic (Vid_GetKey); it does nothing outside a game.
void LP_AutoplayTic(void);

// The menu button for this pass of a menu loop (Vid_ControllerMenuKey):
// on the title, "player vs. computer" picked after a pause long enough to be
// seen in a capture. Counts calls, not time.
enum menukey LP_AutoplayMenuKey(void);

// For the host harness only (host/host.c):

// The seed and the takeoff delay a level starts from (LP_AUTOPLAY_SEED and
// 0 in the ROM), varied to try the pilot against other runs.
extern unsigned int lp_autoplay_seed;
extern int lp_autoplay_delay;

// Whether the run's own course (lp_autoplay_run.h) is applied: not while the
// solver is finding a new one.
extern bool lp_autoplay_use_run;

// Called each tic with the buttons decided, which it may change: the
// solver's nudges.
extern int (*lp_autoplay_hook)(int tic, int keys);

// The buttons as the run stores them, a byte, and back.
int LP_AutoplayPack(int keys);
int LP_AutoplayUnpack(int b);

// What the pilot is doing ("bomb", "strafe", "home", ...), the x of the
// building it is working on (-1 for none), and what, if anything, it swerved
// from this tic ("plane", "ground", ...), for the trace.
extern const char *lp_autoplay_mode;
extern int lp_autoplay_goal_x;
extern const char *lp_autoplay_avoid;

#endif
