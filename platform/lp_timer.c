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
// Casio Loopy timer backend for Sopwith.
//
// Replaces src/sdl/timer.c.
//
// We derive time from the video field counter rather than one of the SH7021
// ITU channels: the field rate is fixed by the video standard, whereas the
// exact CPU clock (and hence a suitable ITU prescaler) is not something we
// can rely on across hardware revisions and emulators. Sopwith only needs
// ~100ms resolution to pace its 10Hz tic, so counting fields is ample.
//

#include "loopy.h"

#include "timer.h"

// Incremented once per field by whichever code actually waited for vblank
// (Vid_Update, the menu poll loop, or Timer_Sleep below).
static volatile uint32_t frame_count;

void Timer_CountFrame(void)
{
	++frame_count;
}

void Timer_Init(void)
{
	frame_count = 0;
}

int Timer_GetMS(void)
{
	// 1000/60 ms per field, kept in integer arithmetic. The SH-1 has no
	// hardware divide, so prefer the multiply and let the compiler turn
	// the constant division into a shift-and-multiply sequence.
	return (int) ((frame_count * 50u) / 3u);
}

// Note: despite the parameter name inherited from the original interface,
// this is milliseconds (the SDL backend passed it straight to SDL_Delay).
void Timer_Sleep(int usec)
{
	int fields;

	if (usec <= 0) {
		return;
	}

	// Round up to whole fields, and always wait at least one so callers
	// polling in a loop cannot spin the CPU.
	fields = (usec + 16) / 17;
	if (fields < 1) {
		fields = 1;
	}

	while (fields-- > 0) {
		bios_vsync();
		++frame_count;
	}
}
