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
// Casio Loopy sound backend for Sopwith.
//
// Replaces src/sdl/pcsound.c.
//
// Sopwith's audio model is a PC speaker: swsound.c asks for a square wave at
// an arbitrary frequency, expressed as a divisor of the PC's 1.193MHz timer.
// The Loopy's sound hardware is not addressable that way from the BIOS -- the
// documented entry points (bios_playBgm / bios_playSfx) play back pre-baked
// track data rather than accepting a frequency. Driving the chip directly
// would mean reverse-engineering its register interface, which is beyond the
// scope of this port.
//
// So the speaker is stubbed out: the game runs silently, and every other
// system behaves normally. The sound toggle in the options menu still works;
// it simply has nothing to switch on. This file is the single place to change
// if the sound chip is documented later.
//

#include "loopy.h"

#include "pcsound.h"

bool snd_tinnyfilter = false;

void Speaker_Init(void)
{
	// Put the sound hardware into a known, quiet state. This matches what
	// the homebrew template does at startup and takes a few fields to
	// settle, which is fine during init.
	bios_soundChannels(SOUND_CHANS_4CH);
	bios_soundVolume(SOUND_VOL_CH2_3, SOUND_VOL_100);
	bios_soundVolume(SOUND_VOL_CH4, SOUND_VOL_100);
	bios_initSoundTransmission();
}

void Speaker_Off(void)
{
}

void Speaker_Output(unsigned short count)
{
	(void) count;
}
