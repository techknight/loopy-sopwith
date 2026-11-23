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
// The Sticker Shock splash, the port's own, shown once at power-on before
// anything of the game's: on the event's navy, its mark (four screen pixels
// to a grid pixel, the brand's whole multiples), "Sticker Shock" in pink Home
// Video centred below it and the event's address in grey Public Pixel below
// that, all centred on the screen; the version (the newest v* tag,
// tools/version.py) at the lower right, inside the safe area. The colours
// are the brand sheet's, at the Loopy's five bits a channel. The art is
// tools/lp_splash_gen.py's.
//
// It fades in, holds two seconds and fades out, by the clock, so a slow
// field cannot stretch it. The fade is the palette's: the pixels are drawn
// once and put on both pages, and from then on each field only rewrites the
// entries at their new level. Those writes go straight after bios_vsync(),
// inside the blank -- a palette write during the picture leaves snow on a
// console, which LoopyMSE does not show.
//
// The splash has entries 0-6 to itself; the game only ever draws with 0-3,
// and its palette goes back at the end. The navy goes into the backdrop as
// well as entry 0, so it fills the whole screen, the 12 lines above and
// below the 200-line frame included.
//

#include <stdint.h>
#include <string.h>

#include "loopy.h"

#include "sw.h"
#include "swmain.h"
#include "timer.h"
#include "video.h"

#include "lp_platform.h"
#include "lp_splash.h"
#include "lp_splash_art.h"
#include "lp_version.h"

#define FADE_MS 333 // in, and out
#define HOLD_MS 2000

// The frame the game draws into (vid_vram): 256 x 200, centred on the
// screen's 224 lines (PRESENT_Y in lp_video.c), so centring the block in it
// centres it on the screen.
#define FB_W     SCR_WDTH
#define FB_H     SCR_HGHT
#define SCREEN_H 224

// The entries, in the bitmap's own numbering; 0 is the backdrop's.
enum { C_WHITE = 1, C_PINK, C_YELLOW, C_FOLD, C_UNDER, C_GREY, C_COUNT };

// The brand sheet's hex, each channel's top five bits.
#define BRAND(rgb)                                                             \
	RGB555(((rgb) >> 19) & 31, ((rgb) >> 11) & 31, ((rgb) >> 3) & 31)

static const uint16_t colour[C_COUNT] = {
    BRAND(0x181F42), // navy, the backdrop
    BRAND(0xFFFFFF), // the die-cut border
    BRAND(0xFF73A5), // the sticker's face, the name
    BRAND(0xFFDB42), // the spark
    BRAND(0xC94F7F), // the fold's shadow
    BRAND(0xD8D8E6), // the peeled corner's underside
    BRAND(0xB4B4C6), // the address and the version
};

#define MARK_SCALE 4
#define MARK_PX    (LP_SPLASH_MARK_N * MARK_SCALE)
#define GAP_NAME   8 // the mark's clear space and a little more
#define GAP_URL    10
#define BLOCK_H                                                                \
	(MARK_PX + GAP_NAME + LP_SPLASH_NAME_H + GAP_URL + LP_SPLASH_URL_H)
#define TOP ((FB_H - BLOCK_H) / 2)

// The version's corner: 16 in from the right and from the bottom of the
// 224-line screen, the frame's own row 196, where a television hides at most
// a few pixels.
#define VERSION_RIGHT  (FB_W - 16)
#define VERSION_BOTTOM (FB_H + (SCREEN_H - FB_H) / 2 - 16)

static void Bits(uint8_t *fb, const uint8_t *row, int w, int x, int y,
                 uint8_t ink)
{
	uint8_t *p = fb + (unsigned) y * FB_W + (unsigned) x;
	int i;

	for (i = 0; i < w; ++i) {
		if (row[i >> 3] & (0x80u >> (i & 7))) {
			p[i] = ink;
		}
	}
}

static void Draw(uint8_t *fb)
{
	static const char kinds[] = ".WPYDU";
	int r, c, x, y;
	const char *v;

	// The mark, centred.
	x = (FB_W - MARK_PX) / 2;
	for (r = 0; r < LP_SPLASH_MARK_N; ++r) {
		for (c = 0; c < LP_SPLASH_MARK_N; ++c) {
			const char *k = strchr(kinds, lp_splash_mark[r][c]);
			uint8_t ink = k ? (uint8_t) (k - kinds) : 0u;
			int dy;

			if (!ink) {
				continue;
			}
			for (dy = 0; dy < MARK_SCALE; ++dy) {
				memset(fb + (unsigned) (TOP + r * MARK_SCALE + dy) * FB_W +
				           (unsigned) (x + c * MARK_SCALE),
				       ink, MARK_SCALE);
			}
		}
	}

	// The name and the address, each centred.
	y = TOP + MARK_PX + GAP_NAME;
	for (r = 0; r < LP_SPLASH_NAME_H; ++r) {
		Bits(fb, lp_splash_name[r], LP_SPLASH_NAME_W,
		     (FB_W - LP_SPLASH_NAME_W) / 2, y + r, C_PINK);
	}
	y += LP_SPLASH_NAME_H + GAP_URL;
	for (r = 0; r < LP_SPLASH_URL_H; ++r) {
		Bits(fb, lp_splash_url[r], LP_SPLASH_URL_W,
		     (FB_W - LP_SPLASH_URL_W) / 2, y + r, C_GREY);
	}

	// The version, its right edge at VERSION_RIGHT.
	x = VERSION_RIGHT - (int) strlen(LP_VERSION) * LP_SPLASH_VCELL;
	y = VERSION_BOTTOM - LP_SPLASH_VROWS;
	for (v = LP_VERSION; *v; ++v, x += LP_SPLASH_VCELL) {
		const char *k = strchr(LP_SPLASH_VCHARS, *v);

		if (!k) {
			continue;
		}
		for (r = 0; r < LP_SPLASH_VROWS; ++r) {
			Bits(fb, &lp_splash_vglyph[k - LP_SPLASH_VCHARS][r],
			     LP_SPLASH_VCELL, x, y + r, C_GREY);
		}
	}
}

// A colour at `level` sixteenths.
static uint16_t Dim(uint16_t c, unsigned level)
{
	unsigned r = (c >> 10) & 31u, g = (c >> 5) & 31u, b = c & 31u;

	return (uint16_t) ((((r * level) >> 4) << 10) |
	                   (((g * level) >> 4) << 5) | ((b * level) >> 4));
}

// Wait for the blank and set every entry to `level` sixteenths in it. The
// colours are worked out before the wait, so the blank only has the stores.
static void Field(unsigned level)
{
	uint16_t pal[C_COUNT];
	unsigned i;

	for (i = 0; i < C_COUNT; ++i) {
		pal[i] = Dim(colour[i], level);
	}

	bios_vsync();
	VDP.BACKDROP_A = pal[0];
	VDP.BACKDROP_B = pal[0];
	for (i = 0; i < C_COUNT; ++i) {
		VDP.PALETTE[i] = pal[i];
	}
	Timer_CountFrame();
}

void LP_Splash(void)
{
	// vid_vram is the RAM frame that Vid_Update blits; only the print
	// preview ever points it anywhere else.
	uint8_t *fb = vid_vram;
	int t0, t;

	// Black first, in the blank, so the art never shows in the game's
	// colours.
	Field(0);

	// The pixels, once. Vid_Update builds the page that is not on screen and
	// flips to it, so two of them put the picture on both pages; after that
	// only the palette changes, and there is nothing to blit.
	memset(fb, 0, FB_W * FB_H);
	Draw(fb);
	Vid_Update();
	Vid_Update();

	// Timer_GetMS rather than the hardware clock alone: if the clock ever
	// failed to start, the field count Field() keeps would still end this.
	t0 = Timer_GetMS();
	do {
		unsigned level = 16u;

		t = Timer_GetMS() - t0;
		if (t < FADE_MS) {
			level = (unsigned) (t * 16 / FADE_MS);
		} else if (t >= FADE_MS + HOLD_MS) {
			level = t >= 2 * FADE_MS + HOLD_MS
			            ? 0u
			            : (unsigned) ((2 * FADE_MS + HOLD_MS - t) *
			                          16 / FADE_MS);
		}
		Field(level);
	} while (t < 2 * FADE_MS + HOLD_MS);

	// Blank, on both pages, while the entries are still black; then the
	// game's colours go back, in the blank like the rest. Vid_Init leaves
	// the backdrop black.
	memset(fb, 0, FB_W * FB_H);
	Vid_Update();
	Vid_Update();
	bios_vsync();
	VDP.BACKDROP_A = 0;
	VDP.BACKDROP_B = 0;
	Vid_SetVideoPalette(conf_video_palette);
	Timer_CountFrame();

	// A press made while the splash was up is not meant for the title menu.
	LP_InputForget();
}
