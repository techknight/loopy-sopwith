# How the port works

Sopwith's platform layer is small and well isolated: the game renders 4-colour
(CGA) pixels into an 8-bit software framebuffer and calls a handful of `Vid_*`
functions. That maps onto the Loopy almost directly, so nearly all the work is
in `platform/`; `src/` is upstream code with a small number of changes.

**Video.** The game draws into a 256x200 buffer in main RAM, which `Vid_Update`
blits into the VDP's 8bpp bitmap layer once per field. The layer is configured
256 pixels wide so the buffer maps 1:1 onto VRAM and the blit is a single
linear copy. Drawing into RAM rather than straight into VRAM matters because
Sopwith's renderer is XOR-based — it reads back every pixel it touches, and
read-modify-write over the VDP bus is far slower than against RAM. It also
means the per-frame `Vid_ClearBuf` stays a plain `memset`, which is most of why
drawing directly into VRAM would not actually save anything: the clear alone is
the same 51,200 bytes the blit moves. Only palette entries 0-3 are used; the
SDL build's palette table was carried over and converted to RGB555.

**Page flipping.** The bitmap layer has no base-address register — `BM_SCROLLX`
and `BM_SCROLLY` are the only way to move the scanout origin, so a page flip is
a scroll write rather than a pointer swap. `BM_MODE_8BPP_SHARED` presents VRAM
as a 256x512 canvas, which is the entire 128 KB, so scrolling down by 256 rows
selects between two 256x256 pages at byte 0 and byte 0x10000. Both were always
there; nothing about the pixel format had to change to use them, and in
particular 4bpp — the obvious way to make two pages fit — is not needed and
would only add a nibble read-modify-write to every pixel the renderer touches.

This is what makes the presentation tear-free. Before it, `Vid_Update` waited
for vblank and *then* started the copy, which cannot possibly finish inside the
~39-line blanking window — so it ran through active display, overwriting the
exact memory the VDP was scanning out. Now the copy targets the page that is
not on screen, and only the flip happens at vblank: one 16-bit store to
`BM_SCROLLY[0]`. It has to be inside the blanking window, because the VDP
re-reads that register every scanline and nothing latches it; a write that
lands mid-frame is a raster split, not a flip.

Double buffering normally forces dirty-rectangle tracking, since the page
coming back round is two frames stale. Not here — every `Vid_Update` blits the
whole RAM buffer, so whichever page it targets is completely overwritten. That
holds for the callers that draw incrementally (menus, text, high scores) too:
they accumulate into the persistent RAM buffer and then blit all of it.

**The blit.** The SH7021's on-chip DMAC moves the frame, at roughly 7.5 MB/s
against about 2 MB/s for a CPU copy. The configuration is the one LoopyDOOM
verified on hardware — 16-bit transfers to match the VDP's data bus, burst
mode, auto-request — with one difference that matters. DOOM issues a burst per
row because its rows are narrower than the VRAM stride; here the layout is 1:1
and the whole frame *could* go as one 25,600-word burst, which would be a
mistake. Burst mode holds the bus until the count expires, so the CPU is
stalled and interrupts cannot land, and one whole-frame burst is around 6.8 ms
— three missed ticks of the 500 Hz ITU1 handler that is the MIDI byte clock and
the gamepad sampler both. It is split into eight-row bursts (~0.27 ms) instead,
comfortably inside one tick. `LP_BLIT_CPU=1` restores the CPU copy if the DMAC
ever needs to be ruled out.

**The splash.** The Sticker Shock screen (`platform/lp_splash.c`) is drawn
once into the framebuffer and put on both pages; the fade is the palette's,
rewritten each field straight after `bios_vsync()`, inside the blank, because a
palette write during the picture leaves snow on a console (LoopyMSE shows
none). Its navy goes into the backdrop as well as entry 0, so it fills the
lines above and below the 200-line frame. It is timed by `Timer_GetMS()`, which
falls back to the field count, so a hardware clock that failed to start could
not hold it on screen. Presses made while it is up are forgotten before the
title menu sees them.

**Per-pixel drawing.** `Vid_PlotPixel` and `Vid_XorPixel` are `static inline` in
`src/video.h` rather than functions in `video.c`. They are the innermost thing
the game does, there is no LTO in the build to recover a cross-TU call, and the
callers run out of uncached cart ROM. Two callers were not pixel plotting at all
but rectangle fills written a pixel at a time — `clrprmpt()` at 11,264 calls and
`colorscreen()` at 46,336, the latter once per *frame* while an ox is splatted.
Both now go through `Vid_Box`, which is a `memset` per row.

**Profiling.** `PROFILE=1` puts a frame-time breakdown on screen: draw, vblank
wait, blit, and the last title-screen redraw. Resolution is one 2 ms ITU tick,
so spans are accumulated over 64 frames and divided at the end; reading `TCNT`
for the sub-tick remainder would be finer but LoopyMSE asserts on any 16-bit
`TCNT` read (writes are emulated). Note that the blit figure reads as 0.0 ms
under emulation — LoopyMSE performs a DMA transfer instantaneously inside the
register write — and that the emulator does not model the cart ROM fetch
penalty either. Both numbers only mean something on hardware.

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
interrupt priorities in IPRD, which older LoopyMSE builds did not implement
(current ones do), so channel 1 was the only choice that worked everywhere and
is proven on hardware. The 2 ms period is the sound backend's requirement,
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
`scripts/build.sh SNDDEFS='-DLPSND_TONE_VOICE=1 -DLPSND_ENGINE_LEVEL=3'`.

The title music is pumped from inside the screen redraw as well as from the
menu loop. A title-screen redraw used to be upwards of 100 ms on hardware —
some 16,000 single-pixel calls out of uncached cart ROM — which is nearly two
sound ticks, and without those extra pumps the anthem holds a note for twice
its length and then rushes the backlog, heard as a note played too long
followed by a missing one. Inlining the plot and turning `clrprmpt()` into a
`memset` took two thirds of those calls out (see **Per-pixel drawing** above),
so the pumps inside the fills themselves are gone; the ones around the rest of
the redraw stay, and `PROFILE=1` reports the redraw time as `T` so the margin
can be checked rather than assumed. For the same reason the menu redraws only
when its background actually changes rather than on a 250 ms timer, which was
firing about thirty redraws for every one that painted anything different.
Neither shows up under emulation, which does not model the ROM fetch penalty.

**Persistence.** Settings and the high score table go into the cartridge's
battery-backed SRAM instead of config files. Blocks are tagged with a magic
value and a length, so a fresh cart — or a build whose tables changed size —
reads as empty rather than as garbage.

**Status bar.** The minimap is 158 pixels wide for the built-in level, which
does not fit beside the gauges at their original position on a 256-pixel
screen. The map is right-aligned against the screen edge and the gauges moved
with it, which leaves the bar as: score at x 0-47, medals at 49-74, ribbons at
50-73, gauges at 78-93, map at 98-255.

Medals and ribbons were dropped from the in-game bar for a while on the
grounds that the gauges needed the space. They did not — that was an arithmetic
error, and the two were never in contact. They are drawn during play again,
with three pixels between the last medal and the first gauge. Worth knowing if
the layout is ever touched again: the medal extent is the worst case over every
award order, and `dispmedals()` has to stay after `dispscore()`, whose `Vid_Box`
clears x 0-79 across the whole bar every frame. The Medals setting still
controls the high score table as well.

**Dropped.** Network play (no transport), custom mission files (no filesystem
and no command line), missiles and starbursts, and the key-bindings menu. That
last one is deliberate: it waits for a keypress to assign, and with no keyboard
there would be no way out of that screen.

## The autoplay ROM

`AUTOPLAY=1` builds a cartridge that plays the first level of "player vs.
computer" by itself. Its buttons come from `platform/lp_autoplay.c` at the
point where the pad would have been read for a tic (`Vid_GetKey`, called once
per tic command), and its menu presses through the menu's own input code, so
nothing about the game is bypassed.

**The pilot** flies with `aim()` from `src/swauto.c`, the routine that flies
the computer's planes and the player's own Home. It runs on a copy of the
player's plane each tic, and the copy's flaps, throttle, orientation and
firing are read back as buttons; the computer gets its flips for nothing, so
the pilot presses C for them, never on a tic with flaps (the flip comes
first and turns them round). Around it:

- *The sweep.* The level is flown as a player flies the first level: out
  to the left, downing every building on the way, then back across and out
  to the right. The pilot works the nearest building ahead of it the way
  it is sweeping, never turning back for one it has just missed: that one
  is taken on the way back. A building whose dive is blocked by a hill on
  the near side also waits for the way back, when the plane comes at it
  from the other side. So the plane keeps flying one way, and turns round
  only at the end of the line, where there is nothing left ahead.
- *Bombs or guns.* On the first level two rounds bring a building down,
  and rounds come by the hundred where bombs come by the five, so a
  building is bombed while there are bombs to spare and no enemy is near,
  and shot down otherwise, rather than flown home for more. One bomb is
  kept back for the oil tank, which is only ever bombed: with the game's
  big oil-tank explosions its debris reaches about 100 pixels (a
  building's about 30), and touching it is fatal. Its drop does not wait
  for the middle enemy to be away, as the others do; that enemy's runway
  is beside the tank, and it nearly never is.
- *Bombing* works the bomb's fall forward with `initbomb()`'s start and
  `movebomb()`'s fall, and lets go on the tic it would land on an enemy
  building, from a run 70 pixels over it. A bomb starts inside the bottom
  of the plane's own box at the plane's speed, and nothing stops a plane
  hitting its own bomb: any change of pitch in the next few tics draws the
  plane in another attitude whose pixels meet the bomb's. So bombs go only
  in level flight, and the plane holds that, flaps untouched, for ten tics
  after; one bomb at a time (a second can meet the first on its way down);
  and not with an enemy plane near, or coming the other way, since a swerve
  from its rounds during the hold puts the plane into its own bomb.
- *Strafing* comes at the building level, 50 pixels over its middle, and
  noses down when it crosses the line of a 22.5-degree dive to it, from
  near-level flight only: from the top of a loop the nose comes down with
  the plane above the line, and the rounds go over. Down the dive it holds
  whichever of 22.5 and 45 degrees is nearer the line to the building,
  firing whenever a round would reach it, so the guns stay on it all the
  way. A building in a hollow, whose shallow line runs into a hill short of
  it, is dived on at 45 degrees from higher. The plane breaks off 70 pixels
  short from the shallow dive and 35 from the steep one (which starts only
  80 out: broken off at 70 it fired a round or two), up and on the way it
  was going when it broke off (not the way it is going: the climb can pass
  straight up and loop it back). Whatever else it is doing, the guns fire
  at any enemy building a round would reach, the oil tank apart.
- *The ends of the map* are walls up to the top of the sky. Heading into
  one, the plane turns back with a half loop, upwards where there is room
  under the top of the sky and downwards where there is not, and flies the
  loop to the end; aim() alone would pull up into the top of the sky and
  stall. The two buildings in the corners have their roofs at the top of
  the sky, so there is no diving on them or bombing them; but the ground
  falls away from each at 45 degrees, and a plane climbing at 22.5 up that
  slope towards one has its guns on it and room under it all the way.
- *Avoidance* looks six tics ahead on each of the three flap settings, at
  the ground under the wings and the top of the sky, other planes (falling
  ones too), debris, birds, bombs, buildings and rounds in the air, and of
  the settings that clear them takes the one nearest what the pilot wanted,
  so that a dodge costs the line-up as little as it can. Earlier versions
  also dodged the round each nearby enemy would fire now, and kept a wide
  margin round enemy planes; with an enemy on the plane's tail that meant a
  swerve every few tics, and the swerves added up to loops that looked like
  a dogfight. Dodging an enemy's fire is easy; the line-up is what matters.
- *Enemy planes.* One attacks only a player inside its own territory, and
  the middle one's takes in the player's runway. It comes back as often as
  it is shot down, so the pilot does not turn to fight: it keeps on with
  the sweep, which is flying away from whatever is on its tail, and fires
  whenever a round's path would cross an enemy after it at all (a round
  closes on an oncoming plane by more than a plane's width a tic, so asking
  whether one lands inside it, as the computer does, often says no when a
  burst would hit). Early versions did fight, and spent two thirds of their
  time circling the same enemy: two planes both chasing the point just
  behind the other go round for ever.
- *Fuel.* A plane burns its speed each tic and covers that much ground: a
  tank is 9,000 pixels of flying, some two minutes. The pilot goes home only
  when what is left would barely get it there, or with nothing left to
  shoot or drop; and when it crosses its runway from the left side, done,
  on its way out to the right without the fuel the right will take, it
  lands to top up then, in passing, rather than coming all the way back
  from the far end later.
- *Landing.* The game lands a plane only at the start of a tic, inside a
  box round the runway, so one diving through the box between two tics
  crashes first. The pilot flies the approach itself, from the right, level
  a few pixels over runway height, and presses Home for the last few tics.

**The run.** Alone, the pilot still loses the level: the enemy planes come
back as often as they are shot down. But the game is deterministic — it
decides everything from the tic's buttons and its own state, and every level
starts from the same explosion seed — so the run only has to be found once.
`sopwithhost solve` plays the pilot on the host with a checkpoint every three
seconds of play, taken by `fork()`, so a checkpoint is the whole game,
exactly. A plane lost is a dead end, and so is four minutes without a target
brought down: its checkpoint tries the stretch again with the flaps nudged at
random (on the runway, an earlier takeoff), and after enough failures gives
up in turn, so one before it tries again — usually the one just before, now
and then one further back, or undoing a bad choice made a few checkpoints
earlier would take the product of their tries. A loss is let through only
when a checkpoint has failed without it, and at most three, as the game
allows. The first run to win is written out as its nudges,
`platform/lp_autoplay_run.h`, which the cartridge plays on top of the same
pilot.

A run that wins is not enough: the cartridge is for filming, and a run
that keeps going home, circles for a minute at a time, or loses planes
does not look like the level played well. So the solver takes limits
(`SOLVE_LIMITS` in `Makefile.host`): its length (`-m`), how many times it
may land (`-L`), how long it may go without bringing a target down (`-S`),
and how many planes it may lose (`-X`); and it tries an early takeoff only
with most of a tank aboard, since one with less soon has to come back. The
run there now was found under `-m 3000 -L 1 -S 500 -X 0` in some 8,000
tries: 86 nudges over 1,739 tics, three minutes of play, no plane lost and
one landing, when the first tank has run dry, with 12 enemy planes shot
down on the way. Earlier pilots needed far more: bombing alone and going
home for bombs, fourteen minutes; with the guns too but picking the
nearest building, ten, much of it circling with an enemy on its tail;
sweeping but dodging every enemy's would-be round, four, landing three
times. Were the cartridge ever to drift from the host's run, it would
still be the pilot flying, not blind buttons.

One thing about the pilot follows from this: it is better bold than
careful. Fighting every enemy plane in sight kept it alive longer and got
nothing done, so it does not fight at all, keeps on with its sweep, and
fires at whatever crosses its guns; keeping it alive through that is the
solver's job.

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
