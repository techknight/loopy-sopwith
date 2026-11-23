# Loopy Sopwith

[![Part of Sticker Shock](docs/badge-event.svg)](https://loopystickershock.com/)

A port of [SDL Sopwith](https://github.com/fragglet/sdl-sopwith) to the
**Casio Loopy**, the 1995 Japanese console built around a 16 MHz SH-1.

Sopwith is a side-scrolling biplane game from 1984, in which you bomb the
enemy's buildings while fighting off their aircraft. This port runs on real
hardware and under emulation.

![The title screen](docs/title.png) ![Gameplay](docs/gameplay.png)

Ported by Derek Quenneville <techknight@techknight.com>, from SDL Sopwith
2.9.0.

## New features

The game is SDL Sopwith's. What the port adds:

- **The Sticker Shock screen.** At power-on, the screen fades in to the
  Sticker Shock event's mark, name and address, with the version (the
  newest `vX.Y` tag) at the lower right, holds two seconds and fades out.
  `SPLASH=0` builds without it.

  <img src="docs/splash.png" width="280" alt="The Sticker Shock screen: the event's mark, name and address on navy">

- **Sticker printing.** The Loopy's built-in seal printer can print a high
  score. Press **R** on the title menu (the boxed printer icon on the title
  screen is the reminder), pick a pilot from the TOP PILOTS table with
  Up/Down and A, and a preview of the sticker appears: the pilot's initials
  and score, their medals and ribbons at full size, and the player's plane
  flying over the title screen's own terrain toward the ox. A prints it, B
  backs out.

  Printing takes several seconds, and the console is fully occupied for the
  duration — the screen holds the sticker and the music pauses, resuming
  when the print is done. Standard **XS-11** seal cassettes are supported
  (the four-up XS-14 reports itself as the same type and prints the same
  image as four small stickers). The XS-31 VHS-spine cassette is refused, as
  are a missing cassette, a jam, and an overheated print head, each with its
  own message; nothing is retried without another press of A. Under LoopyMSE
  the print comes out as a `print_*.png` next to the ROM instead of on paper.

  ![A printed high-score sticker on the console](docs/sticker.png)

- **The sound is the Loopy's.** Its only sound hardware is a MIDI-driven
  wavetable synth, so the PC speaker's tones are scored for it: the engine,
  gunfire, the bomb whistle, a falling plane, hits, explosions and the "Wild
  Blue Yonder" title tune. The voices were chosen by ear on hardware, and it
  sounds considerably better there than under LoopyMSE, whose synth is a
  reverse-engineering of the chip. Start turns it off and on during play.
- **Settings and high scores are kept** in the cartridge's battery-backed
  save memory.
- **An autoplay ROM.** `scripts/build.sh AUTOPLAY=1` builds
  `LoopySopwith-autoplay.bin`, a cartridge that plays by itself from
  power-on, for filming on the console: the splash and title, "player vs.
  computer" picked on the menu, and the first level won — all seventeen
  enemy targets down, in three minutes, with no plane lost and one landing
  to refuel — then back to the title and round again. Nothing on the controller
  port is read, and the cartridge's save memory is neither read nor
  written. See **Testing** for how the run is made.

## What you need

- Linux, macOS or WSL2 with GNU make, python3, rsync and dd, and a native C
  compiler for the host harness. On Windows, clone and build from a WSL2
  shell.
- The [Wonderful Toolchain](https://wonderful.asie.pl/)'s `sh-elf-gcc`;
  `scripts/setup-toolchain.sh` installs it. The build finds it in
  `/opt/wonderful` or `~/wonderful`, or wherever `WONDERFUL_TOOLCHAIN` says.

Nothing from a Loopy cartridge or BIOS is needed to build.

## Building

    scripts/build.sh

produces

- `LoopySopwith.bin`: native byte order, for LoopyMSE and the Floopy Drive
- `LoopySopwith-little-endian.bin`: little endian, for MAME
- `obj/LoopySopwith.elf`: the same with DWARF, for debugging

and files the same ROM under `release/`, named by the
[No-Intro](https://wiki.no-intro.org/index.php?title=Naming_Convention)
convention with the version from the newest `v*` tag:
`Sopwith (Canada) (v1.4) (Aftermarket) (Unl).bin`, with the little-endian
copy of the same name in `release/LittleEndian-for-MAME/`. A build given any
argument is a test build and leaves `release/` alone. The version comes from
git, or, in a copy downloaded as a zip from GitHub, from
`tools/version_archive.txt`, which GitHub fills in; a release is a tag, with
nothing to edit.

Arguments go on to make. The switches, any of which rebuilds everything
when it changes (they are stamped into `obj/.flags`):

| Switch | What it builds |
|---|---|
| `SPLASH=0` | no Sticker Shock screen |
| `AUTOPLAY=1` | the autoplay ROM, `LoopySopwith-autoplay.bin` (`platform/lp_autoplay.c`) |
| `PROFILE=1` | frame times drawn on screen (`platform/lp_profile.c`); the numbers only mean anything on a console |
| `TRACE=1` | boot checkpoints on a VDP scratch register, which LoopyMSE logs (`platform/lp_platform.h`) |
| `LP_BLIT_CPU=1` | the frame copied by the CPU instead of the DMA controller, to rule the DMAC out |
| `SNDDEFS='-DLPSND_TONE_VOICE=1 ...'` | other synth voices (`platform/lp_sound.c`) |

A tree on a Windows drive (`/mnt/...`) is built from a copy in
`~/.cache/loopy-sopwith-build`, because compiling on the Windows drive is
slow; the ROMs are copied back.

## Playing

Write the ROM from `release/` (or `LoopySopwith.bin`) to a
[Floopy Drive](https://github.com/partlyhuman/loopycart), or open it in
[LoopyMSE](https://github.com/LoopyMSE/LoopyMSE) (`scripts/run-emu.sh
LoopySopwith.bin`; LoopyMSE and the Loopy BIOS images it needs are not part
of this repository). MAME takes the copy in
`release/LittleEndian-for-MAME/`.

| Loopy | What it does |
|---|---|
| R / L | accelerate / decelerate |
| Left / Right | pull up / pull down |
| C | flip the plane |
| A | fire |
| B | drop a bomb |
| D | fly home |
| Start | sound off and on |

In menus: Up/Down move the cursor, A or Start selects, B goes back. The
settings menu adds C to reset all settings and D to reset the high score
table. On the title menu, R opens sticker printing.

Setting a high score opens a name picker: Up/Down change the letter, A moves
to the next one and saves after the third, B steps back.

Up and Down do nothing during play, and missiles and starbursts are not in
this build.

## The rules of this port

- **`src/` is upstream's.** The game is SDL Sopwith 2.9.0, changed only
  where the Loopy needs it, and every changed file says so in its header
  (NOTICE.md lists them). Everything the Loopy needs that the game did not
  have is in `platform/`.
- **The console is the judge, not the emulator.** LoopyMSE does not charge
  for fetching code from the cartridge, performs a DMA copy instantly, and
  plays a reverse-engineered synth; a palette write mid-picture leaves snow
  on a console and none in the emulator. Timings, sound and anything that
  touches the display mid-frame are settled on hardware.
- **Time is the hardware clock's.** The game is paced by an ITU channel
  ticking every 2 ms, never by counting video fields: a clock that only
  moves when something waits for the display does not see the time spent
  drawing (`docs/architecture.md`).
- **The game is deterministic, and the autoplay leans on it.** The same
  buttons on the same tics play the same game on the host, in LoopyMSE and
  on a console, which is what lets a run found on the host be played by the
  cartridge.

`docs/architecture.md` is the long version: video, page flipping, the DMA
blit, the splash, timing, sound, persistence and the status bar, and what
cost debugging time.

## Testing

    scripts/check.sh                # all of it, and both ROMs built
    make -f Makefile.host check     # the autoplay run still wins, twice over

`scripts/check.sh` is what must pass before a commit.

The host harness (`host/host.c`, `Makefile.host`) builds the game and the
autoplay pilot natively, under the address and undefined-behaviour
sanitisers, with the Loopy's backends stubbed out and a virtual clock, so a
level plays in a fraction of a second.

The autoplay's pilot (`platform/lp_autoplay.c`) flies with the game's own
computer-pilot routine, the one that flies the enemy planes and the
player's "fly home": each tic it runs on a copy of the player's plane, and
what it decides becomes the buttons a player would press. On top of that it
sweeps the level as a player does, out to the left and then across and out
to the right, taking each building as it comes to it, shooting them down
in dives and bombing by working a bomb's fall forward; it flies on away
from an enemy on its tail rather than turning to fight it, steers clear of
anything that would bring the plane down, and flies the runway approach
itself. Alone, it still loses the level: the enemy planes come back as
often as they are shot down.
So the run is found on the host: `sopwithhost solve` plays the pilot with
checkpoints, and where a plane would be lost goes back a few seconds and
tries the stretch again with the flaps nudged at random (or, on the runway,
an earlier takeoff), until the level is won. A loss is allowed only where no
nudge avoids it, three at most, as the game allows. The nudges are the run,
`platform/lp_autoplay_run.h`, which the cartridge plays on top of the same
pilot. `sopwithhost verify` (in `make -f Makefile.host check`) replays it
and fails if a change to the game or the pilot has made it stop winning;
solve it again then:

    make -f Makefile.host solve

That solves under the limits the run there now was found under, which keep
it looking like the level played well: inside five minutes (`-m 3000`, in
tics), landing once at most (`-L 1`), never 500 tics without bringing a
target down (`-S 500`), and no plane lost (`-X 0`). `SOLVE_LIMITS=...`
changes them.

The cartridge writes the tic of each target destroyed to its debug serial
port, which LoopyMSE logs under `-v`; `python3 tools/serial_log.py
cap_out.txt` prints it, to compare with `./sopwithhost -l verify`.

`scripts/capture.ps1` takes screenshots of LoopyMSE: it posts its keys to
the emulator's window and saves the emulator's own F10 pictures, so it
needs neither the window in front nor the focus.

## Layout

    boot/       SH-1 startup and vector table (loopy-homebrew-template)
    include/    Loopy hardware and BIOS headers (loopy-homebrew-template)
    platform/   the Loopy backend: video, input, clock, sound, saves,
                printing, splash, autoplay
    src/        Sopwith, largely unmodified
    host/       the host harness and the autoplay solver
    tools/      linker scripts, ROM checksum, version, splash art, serial log
    scripts/    build, checks, toolchain, emulator launch and capture
    release/    release builds, No-Intro named (made by the build, not committed)
    docs/       how the port works, and the README's pictures

## Licence

The Casio Loopy port is by Derek Quenneville <techknight@techknight.com>,
written with substantial help from [Claude Code](https://claude.com/claude-code).
The hardware debugging, design decisions and testing on real hardware are
mine.

Sopwith is by BMB Compuscience and David L. Clark (1984), and has been
maintained since 2001 by Simon Howard, Jesse Smith and contributors. The SH-1
startup code, hardware headers and linker scripts come from Kasami's
[loopy-homebrew-template](https://github.com/kasamikona/loopy-homebrew-template).
The splash's lettering is GGBotNet's Home Video and Public Pixel fonts
(CC0 1.0).

This project as a whole is under the **GNU GPL, version 2 or later**
([COPYING.md](COPYING.md)). The vendored template files are under the zlib
licence ([LICENSE-loopy-template.txt](LICENSE-loopy-template.txt)). See
[NOTICE.md](NOTICE.md) for the full provenance breakdown and the list of
modified files.
