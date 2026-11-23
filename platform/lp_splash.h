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
// The Sticker Shock splash at power-on (lp_splash.c).
//

#ifndef __LP_SPLASH_H__
#define __LP_SPLASH_H__

// Fades the splash in, holds it two seconds and fades it out, then leaves
// both pages blank with the game's palette back in place and any presses
// made meanwhile forgotten. Needs the clock and the video up (Timer_Init,
// Vid_Init). Returns when done.
void LP_Splash(void);

#endif
