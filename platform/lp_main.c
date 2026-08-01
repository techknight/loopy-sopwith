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
// Program entry point for the Casio Loopy build of Sopwith.
//
// Replaces src/sdl/main.c.
//

#include "loopy.h"

#include "swmain.h"

#include "lp_platform.h"

int main(void)
{
	LP_TRACE(1);
	// Blank the screen until Vid_Init programs the display properly.
	VDP.SCREENPRIO = 0;
	VDP.BACKDROP_A = 0;
	VDP.BACKDROP_B = 0;

	// Controller scanning is turned off here and re-enabled by Vid_Init;
	// the BIOS needs a few fields with scanning disabled before it will
	// report the attached device type correctly.
	bios_vdpMode(CONTROL_MODE_NONE, 0);
	LP_TRACE(2);

	// There are no command line arguments on a games console. swinit()
	// treats argc == 1 as "no options given", which is what we want.
	return swmain(1, 0);
}
