# Notices and attribution

Loopy Sopwith is a port of **SDL Sopwith** to the Casio Loopy, built on the
**loopy-homebrew-template**. It is a derivative work of both, and combines code
under two licences.

The port itself is by **Derek Quenneville \<techknight@techknight.com\>**.

The work as a whole is distributed under the **GNU General Public License,
version 2 or later** — see [COPYING.md](COPYING.md). The zlib licence is
GPL-compatible and permissive, so the combination is fine, but the notices
below must be preserved.

## Provenance

| Path | Origin | Licence |
| --- | --- | --- |
| `src/` | [fragglet/sdl-sopwith](https://github.com/fragglet/sdl-sopwith), version 2.9.0 | GPLv2+ |
| `boot/`, `include/`, `tools/*.ld`, `tools/fixrom.py`, `platform/serial.c` | [kasamikona/loopy-homebrew-template](https://github.com/kasamikona/loopy-homebrew-template) | zlib |
| `platform/lp_print.c`, `platform/lp_print.h` | Written for this port; follows the hardware-proven BIOS print sequence from [LoopyDOOM](https://github.com/ThroatyMumbo/LoopyDOOM) (ThroatyMumbo) | GPLv2+ |
| the splash's lettering in `platform/lp_splash_art.h` | [Home Video](https://ggbot.itch.io/home-video-font) and [Public Pixel](https://ggbot.itch.io/public-pixel-font) by GGBotNet | CC0 1.0 |
| the Sticker Shock mark (`platform/lp_splash_art.h`) and badge (`docs/badge-event.svg`) | the Sticker Shock event (loopystickershock.com), the author's own | the author's own |
| `platform/` (everything else), `host/`, `scripts/`, the other tools in `tools/` | Written for this port by Derek Quenneville | GPLv2+ |

## The Loopy port

Copyright (C) 2026 Derek Quenneville \<techknight@techknight.com\>

The files under `platform/` (other than `serial.c`) were written for this port
and are licensed under the GNU General Public License, version 2 or later, to
match the work they are combined with.

`platform/lp_print.c` and `platform/lp_print.h` follow the BIOS print sequence
that LoopyDOOM (ThroatyMumbo, GPLv2+) proved on hardware.

## Sopwith

Copyright (C) 1984, 1985, 1987 BMB Compuscience
Copyright (C) 1984-2000 David L. Clark
Copyright (C) 2001-2024 Simon Howard, Jesse Smith and contributors

Licensed under the GNU General Public License, version 2 or later. The full
text is in [COPYING.md](COPYING.md).

Files under `src/` that were changed for this port carry a notice to that
effect in their header, as GPLv2 section 2(a) requires. Nineteen files are
modified; everything else under `src/` is unchanged from upstream 2.9.0.

## loopy-homebrew-template

Copyright (c) 2023 Kasami

Licensed under the zlib licence. The full text is in
[LICENSE-loopy-template.txt](LICENSE-loopy-template.txt).

Two vendored files are altered from the original and are marked as such in
their headers, as clause 2 of the zlib licence requires:

- `include/loopy/vdp.h` — the VDP object is declared `volatile`.
- `platform/serial.c` — `serial_write()` uses a bounded wait for TDRE.

The remaining vendored files (`boot/`, the rest of `include/`, and the linker
scripts and `fixrom.py` in `tools/`) are unmodified.

The template's author asks that his tools not be used to create controversial
or offensive content. He is explicit that this is *not* a further licensing
restriction but a request; it is repeated here because it is worth honouring.

## Emulator and hardware

Neither the Casio Loopy BIOS nor any commercial Loopy software is included in
this repository, and none is required to build it. Testing was done with
[LoopyMSE](https://github.com/LoopyMSE/LoopyMSE) by kasami (through a fork),
which is a separate project and is not distributed here.
