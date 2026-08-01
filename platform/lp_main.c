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
