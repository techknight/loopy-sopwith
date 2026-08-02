# Loopy Sopwith

A port of [SDL Sopwith](https://github.com/fragglet/sdl-sopwith) to the
**Casio Loopy**, the 1995 Japanese console built around a 16 MHz SH-1.

Sopwith is a side-scrolling biplane game from 1984, in which you bomb the
enemy's buildings while fighting off their aircraft. This port runs on real
hardware and under emulation.

![Title screen](docs/title.png)
![Gameplay](docs/gameplay.png)

Version 1.2, based on SDL Sopwith 2.9.0.
Ported by Derek Quenneville <techknight@techknight.com>.

## Controls

| Action | Button |
| ---------- | ------ |
| Accelerate | R |
| Decelerate | L |
| Pull up | Left |
| Pull down | Right |
| Flip plane | C |
| Fire gun | A |
| Drop bomb | B |
| Fly home | D |
| Sound on/off | Start |

In menus: Up/Down move the cursor, A or Start selects, B goes back. The
settings menu adds C to reset all settings and D to reset the high score table.

Setting a high score opens a name picker: Up/Down change the letter, A moves to
the next one and saves after the third, B steps back.

Start toggles the sound during play, as the original's `S` key did — there is
no setting for it, and it takes effect immediately. Up and Down have no
function during play, and missiles and starbursts are not available in this
build.

## Sound

Sound is new in 1.2 and should be treated as a first attempt. It works, and it
covers everything the original made a noise about — the engine, gunfire, the
bomb whistle, a falling plane, hits, explosions and the "Wild Blue Yonder"
title tune — but the voices were chosen by ear against a synth whose instrument
list is undocumented, and there is plenty of room to do better.

**It sounds considerably better on real hardware than under LoopyMSE.** The
emulator's synthesiser is a reverse-engineering of the real chip rather than a
copy of it, so timbres, envelopes and the balance between voices all differ,
and the emulator is harsher. Judge it on hardware; if you only have the
emulator, expect it to be rougher than the console is.

If you would rather not have it, press **Start** during play.

## Running

Download the ROMs from the
[Releases](../../releases) page, or build them yourself (below).

| File | Format |
| --- | --- |
| `LoopySopwith.bin` | Native big-endian. Flash carts, LoopyMSE. |
| `LoopySopwith-byteswapped.bin` | Byteswapped (16-bit words), for MAME and other tooling that expects that layout. |

Both are 108 KB with the cartridge header checksum applied.

On hardware, the recommended flash cart is the
[Floopy Drive](https://github.com/partlyhuman/loopycart). For emulation, use
[LoopyMSE](https://github.com/partlyhuman/LoopyMSE):

```
Rupi.exe LoopySopwith.bin <bios> <sound-bios>
```

The Casio Loopy BIOS is not included here and is not needed to build.

Settings and high scores are saved to the cartridge's battery-backed SRAM.

## Building

Requires a SuperH cross-compiler, plus `python3` (ROM checksum) and `dd`
(byteswapped image). The toolchain is Linux-only; on Windows, build in WSL2.

```sh
./scripts/setup-toolchain.sh    # installs the Wonderful Toolchain into ~/wonderful
./scripts/build.sh              # finds the toolchain and runs make
```

Or drive `make` directly:

```sh
make                                        # toolchain in /opt/wonderful
make WONDERFUL_TOOLCHAIN=$HOME/wonderful    # installed somewhere else
```

`make TRACE=1` additionally enables boot checkpoint tracing (see
`platform/lp_platform.h`), which writes marker values to a scratch VDP
register that emulators log — useful when there is no working display yet.

`scripts/capture.ps1` launches LoopyMSE, optionally drives it with synthesised
keypresses, and screenshots the result. Point it at your own LoopyMSE install.

## Layout

```
boot/       SH-1 startup, vector table, crt0   (from loopy-homebrew-template)
include/    Loopy hardware headers             (from loopy-homebrew-template)
tools/      Linker scripts, ROM checksum fixer (from loopy-homebrew-template)
src/        Sopwith game code, largely unmodified
platform/   The Loopy backend, replacing Sopwith's SDL layer
scripts/    Toolchain setup, build wrapper, emulator capture harness
```

## How the port works

Sopwith's platform layer is small and well isolated: the game renders 4-colour
(CGA) pixels into an 8-bit software framebuffer and calls a handful of `Vid_*`
functions. That maps onto the Loopy almost directly, so nearly all the work is
in `platform/`; `src/` is upstream code with a small number of changes.

**Video.** The game draws into a 256x200 buffer in main RAM, which `Vid_Update`
blits into the VDP's 8bpp bitmap layer once per field. The layer is configured
256 pixels wide so the buffer maps 1:1 onto VRAM and the blit is a single
linear longword copy. Drawing into RAM rather than straight into VRAM matters
because Sopwith's renderer is XOR-based — it reads back every pixel it touches,
and read-modify-write over the VDP bus is far slower than against RAM. Only
palette entries 0-3 are used; the SDL build's palette table was carried over
and converted to RGB555.

**Screen size.** Sopwith is a 320x200 game and the Loopy displays 256x224.
`SCR_WDTH` is set to 256 and the 200-line playfield kept as-is (`MAX_Y` and the
status bar layout both depend on it), centred vertically. The narrower screen
means 32 text columns instead of 40, so the title screen, menus and the
beginner's help overlay have Loopy-specific layouts.

**Timing.** Time comes from an SH7021 ITU channel, free-running and cleared on
compare match every 2 ms, with the handler counting ticks. This started out as
a simple count of video fields, which was wrong in a way that took a stopwatch
to catch: such a clock only advances when something waits for vblank, so all
the time spent drawing a frame is invisible to it. The game paced its 10 Hz tic
against that clock, so every tic cost 100 ms of waiting *plus* the render time,
and the game ran about 1.75x slower than intended — while an on-screen frame
counter, measured against the same clock, insisted everything was fine.

Channel 1 specifically: ITU0 is the BIOS's, for BGM. Channels 2-4 have their
interrupt priorities in IPRD, which LoopyMSE does not implement, so they cannot
be set up under emulation. The 2 ms period is the sound backend's requirement,
not the clock's — see below; the gamepad is still sampled at the 100 Hz it was
tuned for, on every fifth tick.

**Sound.** New in 1.2, and a first attempt — the mapping below is sound
engineering, but the *choice* of instruments is guesswork against an
undocumented voice list, and anyone with a better ear will improve on it. The
notes here are meant to make that easy.

Sopwith's audio model is a PC speaker: it asks for a square wave at an
arbitrary frequency. The Loopy's is a NEC uPD937 wavetable synth that only
speaks MIDI, over the SH-1's second serial port at 31250 baud — the BIOS
handshake wakes it up, and after that the port is ours. `platform/lp_sound.c`
converts each requested frequency into a MIDI note, with a table of the 61
notes the chip plays at true pitch rather than a division the SH-1 cannot do
cheaply.

The interesting half is below 65 Hz. The synth *folds* notes that low back up
by octaves instead of clamping them, so Sopwith's 19–42 Hz engine and hit
sounds cannot be played as notes at all — asked for a rumble, the chip returns
a tune. They are reproduced as a retriggered percussive pulse train at the same
rate instead, which is what a 20 Hz square wave on a PC speaker really is, and
where the engine's putt-putt comes from in the first place. That is also why
the ITU tick is 2 ms: at 10 ms, three of the plane's speeds quantise to the
same pulse rate and the throttle stops being audible. The tick doubles as the
MIDI byte clock, which lets the interrupt handler write one byte per tick and
never wait on TDRE — a wait that cannot work under emulation anyway.

Three of the chip's four channels are used, and they are not interchangeable.
Channel 0 is the only one that bypasses the volume sliders, so it carries the
music; channel 3 is the only one with a slider to itself, so it carries the
engine and can be turned down without taking everything else with it; gunfire
gets channel 1 of its own, because the frequency alone cannot identify it —
a falling plane passes through the machine gun's exactly once on its way down
— so `swsound.c` labels each request as it is made.

Volume is the chip's weakest point: no per-note velocity, no volume
controller, and two shared sliders whose quietest setting is about 63%. The
engine level is therefore built out of what does work. Its one reliable
ingredient is a gate — each strike can be released after a few ticks instead
of ringing until the next one, cutting into the volume envelope before it has
finished rising, which at 20 Hz saves 50 ms of decay per hit. Each level also
carries a note-on velocity and a volume controller; the emulator's synth
ignores both, but the real chip may not, and they cost four bytes to try.

The instrument list is undocumented and not General MIDI, and the emulator's
copy of it is a reverse-engineering, so the three voices and the level were
chosen by ear on hardware — which is also why the result sounds noticeably
better there than under LoopyMSE. The shortlists they were chosen from are
still in `platform/lp_sound.c` so the comparison can be redone without hunting
for the numbers again:
`make SNDDEFS='-DLPSND_TONE_VOICE=1 -DLPSND_ENGINE_LEVEL=3'`.

The title music is pumped from inside the screen redraw as well as from the
menu loop. A title-screen redraw is upwards of 100 ms on hardware — some
16,000 single-pixel calls out of uncached cart ROM — which is nearly two sound
ticks, and without those extra pumps the anthem holds a note for twice its
length and then rushes the backlog, heard as a note played too long followed by
a missing one. For the same reason the menu redraws only when its background
actually changes rather than on a 250 ms timer, which was firing about thirty
redraws for every one that painted anything different. Neither shows up under
emulation, which does not model the ROM fetch penalty.

**Persistence.** Settings and the high score table go into the cartridge's
battery-backed SRAM instead of config files. Blocks are tagged with a magic
value and a length, so a fresh cart — or a build whose tables changed size —
reads as empty rather than as garbage.

**Status bar.** The minimap is 160 pixels wide for the built-in level, which
does not fit beside the gauges on a 256-pixel screen. The map is right-aligned
against the screen edge and the gauges moved with it, and medals and ribbons
are not drawn during play — they still appear in the high score table, and the
Medals setting still controls them there.

**Dropped.** Network play (no transport), custom mission files (no filesystem
and no command line), missiles and starbursts, and the key-bindings menu. That
last one is deliberate: it waits for a keypress to assign, and with no keyboard
there would be no way out of that screen.

## Notes for anyone extending this

Three things cost real debugging time and are worth knowing about.

**The VDP struct must be `volatile`.** Without it the compiler merges two
adjacent 16-bit register stores into one 32-bit store, and the VDP decodes
register writes by access width — a merged write is a different operation
entirely. This shows up as an emulator assert, or nothing at all on hardware.

**picolibc's default `printf` is a cut-down variant** in this toolchain: it
ignores field widths and drops `%s`, so every formatted string came out one
character long, which looked like a rendering bug rather than a libc one.
`platform/lp_printf.c` supplies the printf family instead; picolibc still
provides string/memory routines and `malloc`.

**A clock derived from the frame loop lies about time.** The port originally
counted video fields, so `Timer_GetMS()` only moved when something waited for
vblank. That caused two bugs a long way apart: a busy-wait spinning on
`Timer_GetMS()` in the end-of-level countdown deadlocked outright, and the
game's own pacing ran ~1.75x slow because render time was never counted. Both
are fixed by the hardware clock, but the general lesson stands — do not measure
a system with a clock that only ticks when that system is idle. Note that an
FPS counter divided by such a clock cannot detect the problem: the error
cancels, and it always reports the expected number.

## Credits and licensing

The Casio Loopy port is by Derek Quenneville <techknight@techknight.com>,
written with substantial help from [Claude Code](https://claude.com/claude-code).
The hardware debugging, design decisions and testing on real hardware are mine.

Sopwith is by BMB Compuscience and David L. Clark (1984), and has been
maintained since 2001 by Simon Howard, Jesse Smith and contributors. The SH-1
startup code, hardware headers and linker scripts come from Kasami's
[loopy-homebrew-template](https://github.com/kasamikona/loopy-homebrew-template).

This project as a whole is under the **GNU GPL, version 2 or later**
([COPYING.md](COPYING.md)). The vendored template files are under the zlib
licence ([LICENSE-loopy-template.txt](LICENSE-loopy-template.txt)).

See [NOTICE.md](NOTICE.md) for the full provenance breakdown and the list of
modified files.
