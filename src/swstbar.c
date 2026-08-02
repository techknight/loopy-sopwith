//
// Copyright(C) 1984-2000 David L. Clark
// Copyright(C) 2001-2005 Simon Howard
//
// You can redistribute and/or modify this program under the terms of the
// GNU General Public License version 2 as published by the Free Software
// Foundation, or any later version. This program is distributed WITHOUT
// ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
// FITNESS FOR A PARTICULAR PURPOSE.
//
// Modified 2026-08 for the Casio Loopy port (loopy-sopwith):
// the map is clamped so it cannot overrun a narrow screen and the gauges move
// with it.
//
//
// Status bar code
//

#include "video.h"

#include "swinit.h"
#include "swmain.h"
#include "swtext.h"

// Left edge of the map within the status bar.
//
// The map is (gm_max_x / WRLD_RSX) + 1 pixels wide, which does not fit at
// SCR_CENTR on a narrow screen. Vid_PlotPixel() does no bounds checking, so an
// overhanging map does not clip: it wraps into the next row's left edge, and
// for the bottom row it writes past the end of the framebuffer entirely.
// Clamping here right-aligns the map against the screen edge instead.
//
// SCR_CENTR itself must stay as it is -- swgrpha.c uses it for the world
// scroll position, so changing it would move the whole playfield.
static int MapLeftEdge(void)
{
	return imin(SCR_CENTR,
	            SCR_WDTH - 1 - (currgame->gm_max_x / WRLD_RSX));
}

// The gauges have always sat just left of the map, so they are positioned
// relative to it and move with it when it has to shift.
#define GAUGE_INSET 25

// Medals and ribbons are drawn at fixed coordinates inherited from the
// original 320-pixel layout, and they still fit here. Worked through, because
// this was once removed on the assumption that they did not:
//
//   score digits  x 0-47    (the position shift in dispscore() for large
//                            scores exists precisely to protect what follows)
//   medals        x 49-74   rows 0-11
//   ribbons       x 50-73   rows 13-16
//   gauges        x 78-93   rows 0-9    (MapLeftEdge() - GAUGE_INSET + sep)
//   map           x 98-255  rows 0-15
//
// So three clear pixels between the last medal and the first gauge. Tight, but
// the numbers on both sides are fixed. The medal figure is the worst case over
// every award order: the cursor starts at 50 and advances {10,8,8} with draw
// offsets {0,-1,-1}, and GiveMedal() dedupes, so the three ids are always
// distinct. Ribbons never reach as far.
//
// The gauge figure follows from MapLeftEdge() being 98, which follows from
// gm_max_x = 3000 for the built-in level. A narrower level would push the
// gauges left into the medals, but LoadCustomLevel() is a stub on the Loopy so
// currgame is always &original_level. conf_missiles would tighten the gauges
// to sep=3 and start them at x 76, leaving one pixel -- still clear -- and it
// is switched off for good here anyway; see the note in swconf.c.

static void dispribbonrow(int *ribbonid, int ribbons_nr, int y)
{
	int i;
	int offset = 50 + ((3 - ribbons_nr) * 4);

	for (i = 0; i < ribbons_nr; i++) {
		int ribbon_id = ribbonid[i];

		Vid_DispSymbol(offset, y, &symbol_ribbon[ribbon_id].sym[0],
		               FACTION_PLAYER1);
		offset += 8;
	}
}

static void dispmedals(OBJECTS *ob)
{
	static const int medal_widths[3] = {10, 8, 8};
	static const int medal_offsets[3] = {0, -1, -1};
	int medal_offset = 50;
	int i;

	for (i = 0; i < ob->ob_score.medals_nr; i++) {
		int medal_id = ob->ob_score.medals[i];

		Vid_DispSymbol(medal_offset + medal_offsets[medal_id], 11,
		               &symbol_medal[medal_id].sym[0], FACTION_PLAYER1);
		medal_offset += medal_widths[medal_id];
	}

	if (ob->ob_score.ribbons_nr <= 3) {
		dispribbonrow(ob->ob_score.ribbons, ob->ob_score.ribbons_nr,
		              15);
	} else {
		dispribbonrow(ob->ob_score.ribbons, 3, 16);
		dispribbonrow(ob->ob_score.ribbons + 3,
		              ob->ob_score.ribbons_nr - 3, 14);
	}
}

static void dispscore(OBJECTS *ob)
{
	char buf[10];
	int x;

	Vid_Box(0, 16, 48 + 32, 16, 0);

	// We adjust position for large scores to not overwrite the medals.
	if (!in_range(-9999, ob->ob_score.score, 99999)) {
		// Wow?
		x = 0;
	} else if (!in_range(-999, ob->ob_score.score, 9999)) {
		x = 1;
	} else {
		x = 2;
	}
	swposcur(x, 24);
	swcolor(ob->ob_clr);
	snprintf(buf, sizeof(buf), "%d", ob->ob_score.score);
	swputs(buf);
}

static void dispgge(int x, int cury, int maxy, int clr)
{
	int y;

	cury = clamp_max(9, cury * 10 / maxy - 1);
	for (y = 0; y <= cury; ++y) {
		Vid_PlotPixel(x, y, clr);
	}
	for (; y <= 9; ++y) {
		Vid_PlotPixel(x, y, 0);
	}
}

static void dispgauges(OBJECTS *ob)
{
	int x = MapLeftEdge() - GAUGE_INSET;
	int sep = conf_missiles ? 3 : 5;

	// crashes/lives
	dispgge(x += sep, maxcrash - ob->ob_crashcnt, maxcrash, 1);

	// fuel
	dispgge(x += sep, ob->ob_life >> 4, MAXFUEL >> 4, 1);

	// bombs
	dispgge(x += sep, ob->ob_bombs, MAXBOMBS, 2);

	// bullets
	dispgge(x += sep, ob->ob_rounds, MAXROUNDS, 3);

	if (conf_missiles) {

		// missiles
		dispgge(x += sep, ob->ob_missiles, MAXMISSILES, 1);

		// starburst (flares)
		dispgge(x += sep, ob->ob_bursts, MAXBURSTS, 2);
	}
}

static void dispmapobjects(void)
{
	int mapx, mapy, x, y, groundy;
	OBJECTS *ob;

	for (ob = objtop; ob; ob = ob->ob_next) {
		if (!ob->ob_onmap || ob->ob_x < 0 ||
		    ob->ob_x >= currgame->gm_max_x) {
			continue;
		}

		mapx = ob->ob_x + (ob->ob_symbol->w / 2);

		// We usually draw the dot at the map location of the
		// center of the sprite. However, if the object is
		// sitting on the ground (eg. target) we want to make
		// sure it is never floating above the ground.
		groundy = ground[ob->ob_x];
		if (ob->ob_y - ob->ob_symbol->h <= groundy) {
			// on ground
			mapy = ob->ob_y - ob->ob_symbol->h + 8;
		} else {
			mapy = ob->ob_y - (ob->ob_symbol->h / 2);
		}
		x = MapLeftEdge() + mapx / WRLD_RSX;
		y = mapy / WRLD_RSY;

		if (y < SCR_MNSH - 1) {
			Vid_PlotPixel(x, y, Vid_FuselageColor(ob->ob_clr));
		}
	}
}

static void dispmap(void)
{
	int x, y, dx, maxh, sx;

	dx = 0;
	sx = MapLeftEdge();

	maxh = 0;
	y = 0;

	// draw ground
	for (x = 0; x < currgame->gm_max_x; ++x) {
		maxh = imax(maxh, ground[x]);

		++dx;

		if (dx == WRLD_RSX) {
			maxh /= WRLD_RSY;
			if (maxh == y) {
				Vid_PlotPixel(sx, maxh, 7);
			} else if (maxh > y) {
				for (++y; y <= maxh; ++y) {
					Vid_PlotPixel(sx, y, 7);
				}
			} else {
				for (--y; y >= maxh; --y) {
					Vid_PlotPixel(sx, y, 7);
				}
			}
			y = maxh;
			Vid_PlotPixel(sx, 0, 11);
			++sx;
			dx = maxh = 0;
		}
	}

	// map border
	maxh = MAX_Y / WRLD_RSY;
	for (y = 0; y <= maxh; ++y) {
		Vid_PlotPixel(MapLeftEdge(), y, 11);
		Vid_PlotPixel(sx, y, 11);
	}

	dispmapobjects();

	// border of status bar
	for (x = 0; x < SCR_WDTH; ++x) {
		Vid_PlotPixel(x, SCR_MNSH + 2, 7);
	}
}

void dispstatusbar(void)
{
	dispmap();
	dispscore(consoleplayer);
	dispgauges(consoleplayer);

	// Must come after dispscore(): its Vid_Box clears x 0-79 across the
	// whole bar, which includes the medal and ribbon area.
	if (conf_medals) {
		dispmedals(consoleplayer);
	}
}
