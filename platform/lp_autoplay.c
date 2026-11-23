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
// The autoplay ROM (AUTOPLAY=1; see the Makefile): the cartridge plays the
// first level of "player vs. computer" by itself from power-on, for filming
// on the console, then goes back to the title and round again. No pad is
// read. The title menu takes its presses through its own input code, and
// the game takes the pilot's through Vid_GetGameKeys(), the same way it
// takes the pad's.
//
// The pilot flies with the game's own computer-pilot routine: aim() in
// swauto.c, which flies the enemy planes and the player's own "fly home".
// Each tic it runs on a copy of the player's plane, and whatever it decides
// -- flaps, throttle, which way up, whether to fire -- goes back as the
// buttons a player would press. So the plane obeys the same physics and
// rules as anyone holding the pad; the pilot only knows where everything is.
//
// What it goes for: an enemy plane that is after it, else the nearest enemy
// target still standing, bombed from a run flown well above it. Around that:
// a lookahead that steers clear of whatever would bring the plane down, and
// its own approach to the runway. Short of fuel, rounds or bombs it goes
// home, rearms and goes again. docs/architecture.md has the whole of it,
// and what each part cost to learn.
//
// Alone, the pilot still loses the level. The run the cartridge plays is
// the pilot with a few nudges (lp_autoplay_run.h, below), found on the host
// (host/, make -f Makefile.host solve). Every level starts from the same
// explosion seed and the pilot decides from the game's state alone, once a
// tic, so the run is the same every time: on a console, in LoopyMSE, and on
// the host, which checks it still wins (make -f Makefile.host check).
//

#ifdef LP_AUTOPLAY

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sw.h"
#include "swauto.h"
#include "swinit.h"
#include "swmain.h"
#include "swobject.h"
#include "swsymbol.h"
#include "video.h"

#include "lp_autoplay.h"
#ifndef LP_HOST
#include "lp_platform.h"
#endif

unsigned int lp_autoplay_seed = LP_AUTOPLAY_SEED;
int lp_autoplay_delay = 0;

// The title: passes of the menu loop (one a field) before the cursor moves
// to "player vs. computer", and from there to the press.
#define AP_TITLE_WAIT 240
#define AP_MENU_STEP  90

// No bomb is let go with an enemy plane after it this near: the level
// flight after a drop (see the hold in Pilot) is an easy shot.
#define AP_SAFE_DROP 120
// Tics spent climbing away after bombing an oil tank or tanker, whose debris
// flies up about 100 pixels.
#define AP_ESCAPE_TICS 30
// Tics held level, flaps untouched, after any drop.
#define AP_BOMB_HOLD 10

// Fuel kept for the way home on top of the distance (a plane burns its speed
// each tic, and covers about that much ground, and the way home is seldom
// straight).
#define AP_FUEL_MARGIN 2500
// Rounds below which it goes home to rearm: enough left over to fire at
// what crosses its guns on the way.
#define AP_ROUNDS_LOW 40
// On the runway (fuel comes back at 90 a tic, rounds at 2, a bomb every 20
// tics): what it waits for before going up again. (When the run goes up
// sooner, to be away before an enemy comes strafing, that is one of the
// solver's nudges.)
#define AP_READY_FUEL   8000
#define AP_READY_ROUNDS 150
#define AP_READY_BOMBS  3
// Tics on one target before trying the others first: one the runs cannot
// reach would otherwise hold the pilot forever.
#define AP_TARGET_TICS 600

// Standing objects a bomb is checked against: those this near across.
#define AP_BOMB_REACH 200
#define AP_BOMB_MAX   24
// Height above a target that a bombing run is flown at. A building's debris
// flies up to about 30 pixels and an oil tank's to about 100, and anything
// it touches is shot down, so a run at rooftop height loses planes; a bomb
// dropped from here lands two or three seconds later, by which time the
// plane is well past. Kept clear of the ceiling, where a plane stalls.
#define AP_BOMB_HEIGHT 70
#define AP_CEILING     (MAX_Y - 30)

// Collision avoidance: hazards this near are looked at, AP_LOOK tics ahead,
// and a course that passes within AP_CLEAR pixels of one is changed.
#define AP_HAZARD_REACH 120
#define AP_HAZARD_MAX   32
#define AP_LOOK         6
#define AP_CLEAR        6
#define AP_CLEAR_WIDE   10
// ... and one that takes it lower than this over any ground under its wings.
#define AP_GROUND_CLEAR 24
// How far either side Altitude() looks for higher ground.
#define AP_TERRAIN_REACH 64
// Within this of its runway, a plane on its way home may come down to it.
#define AP_RUNWAY 64
// The way in to land (Homeward): a final approach from this far to the
// right of the runway, from AP_PATTERN_HEIGHT over it down to
// AP_FINAL_HEIGHT, with Home pressed from AP_TOUCH out.
#define AP_FINAL          110
#define AP_PATTERN        250 // nearer than this, the approach is flown here
#define AP_PATTERN_HEIGHT 40
#define AP_FINAL_HEIGHT   8
#define AP_TOUCH          28
// A strafing run turns away this far short of its target, and comes round
// for another once this far off.
#define AP_STRAFE_BREAK 70
#define AP_STRAFE_AGAIN 200

static int menu_calls;
static int last_tic = -1;
static OBJECTS *goal; // the ground target being worked on
static int goal_since;
static OBJECTS *skip; // one given up on for now
static bool going_home;
static bool swerved; // the last Steer() changed course to miss something
// On the way home: over the runway, the ground is not something to swerve
// from.
static bool landing;
// Turning away from a strafing run, until far enough off to come round again.
static bool breaking;
// Holding level just after a drop.
static bool holding;
static int escape_until; // climbing away from an oil tank until this tic
static int hold_until;   // holding level after a drop until this tic

// What the pilot is doing, for the host harness's trace.
const char *lp_autoplay_mode = "";

static bool Airborne(const OBJECTS *ob)
{
	return ob->ob_state == FLYING || ob->ob_state == WOUNDED ||
	       ob->ob_state == STALLED || ob->ob_state == WOUNDSTALL;
}

static bool EnemyTarget(const OBJECTS *ob, const OBJECTS *me)
{
	return ob->ob_type == TARGET && ob->ob_state == STANDING &&
	       ob->ob_faction != me->ob_faction;
}

// The highest ground within `reach` pixels either side of a plane at x.
static int HighGround(int x, int reach)
{
	int lo = imax(0, x - reach);
	int hi = imin((int) currgame->gm_max_x - 1, x + SYM_WDTH + reach);
	int h = 0;

	for (x = lo; x <= hi; ++x) {
		h = imax(h, (int) ground[x]);
	}
	return h;
}

// Height over the ground, counting the ground the plane is about to reach:
// the hills rise steeply enough that height over the ground just below says
// little.
static int Altitude(const OBJECTS *ob)
{
	return ob->ob_y - HighGround(ob->ob_x, AP_TERRAIN_REACH);
}

// The game's buttons for a set of K_* bits.
static void Press(int keys)
{
	static const struct {
		int bit;
		enum gamekey key;
	} map[] = {
	    {K_FLAPU, KEY_PULLUP}, {K_FLAPD, KEY_PULLDOWN}, {K_FLIP, KEY_FLIP},
	    {K_BOMB, KEY_BOMB},    {K_SHOT, KEY_FIRE},      {K_HOME, KEY_HOME},
	    {K_ACCEL, KEY_ACCEL},  {K_DEACC, KEY_DECEL},
	};
	unsigned i;

	memset(keysdown, 0, sizeof(keysdown[0]) * NUM_KEYS);
	for (i = 0; i < sizeof(map) / sizeof(map[0]); ++i) {
		if (keys & map[i].bit) {
			keysdown[map[i].key] = KEYDOWN_GAMEPAD;
		}
	}
}

// Would a round fired now pass through ob? aim() fires only when a round
// would land inside its target on some tic, and against a plane coming the
// other way a round closes by more than a plane's width each tic, so it can
// step clean over and aim() holds its fire. This asks whether the path
// crosses the target at all: fired on every such tic, the rounds arrive at
// different points in that step, and some of them land. Its start is
// initshot()'s; the target is moved as shoot() in swauto.c moves it.
static bool InLine(OBJECTS *me, OBJECTS *ob)
{
	OBJECTS b, t;
	int i, s, x, y, px, py, tx, ty, nspeed, nangle;

	if (me->ob_rounds <= 0) {
		return false;
	}

	memset(&b, 0, sizeof(b));
	nspeed = me->ob_speed + BULSPEED + gamenum;
	setdxdy(&b, nspeed * COS(me->ob_angle), nspeed * SIN(me->ob_angle));
	b.ob_x = me->ob_x + me->ob_symbol->w / 2;
	b.ob_y = me->ob_y - me->ob_symbol->h / 2;
	b.ob_lx = me->ob_lx;
	b.ob_ly = me->ob_ly;

	copyobj(&t, ob);
	nangle = t.ob_angle;

	for (i = 0; i < BULLIFE; ++i) {
		px = b.ob_x;
		py = b.ob_y;
		movexy(&b, &x, &y);
		if (t.ob_type == PLANE && Airborne(&t) && t.ob_flaps) {
			nangle += t.ob_orient ? -t.ob_flaps : t.ob_flaps;
			nangle = (nangle + ANGLES) % ANGLES;
			setdxdy(&t, t.ob_speed * COS(nangle),
			        t.ob_speed * SIN(nangle));
		}
		movexy(&t, &tx, &ty);
		// The stretch the round covered this tic, a quarter at a time,
		// against the target's box.
		for (s = 1; s <= 4; ++s) {
			int sx = px + (x - px) * s / 4, sy = py + (y - py) * s / 4;

			if (sx >= tx && sx < tx + SYM_WDTH && sy <= ty &&
			    sy > ty - SYM_HGHT) {
				return true;
			}
		}
		if (y <= (int) ground[x]) {
			return false;
		}
	}
	return false;
}

// Everything near enough to collide with in the next few tics that would
// bring the plane down: other planes, falling ones included, explosion
// debris, birds, and rounds that are not its own.
static int Hazards(OBJECTS *me, OBJECTS **out)
{
	static OBJECTS rounds[MAX_PLANES];
	OBJECTS *ob;
	int n = 0, i;

	for (ob = objtop; ob != NULL && n < AP_HAZARD_MAX; ob = ob->ob_next) {
		if (ob == me || ob->ob_state >= FINISHED || ob->ob_symbol == NULL ||
		    abs(ob->ob_x - me->ob_x) > AP_HAZARD_REACH ||
		    abs(ob->ob_y - me->ob_y) > AP_HAZARD_REACH) {
			continue;
		}
		switch (ob->ob_type) {
		case PLANE:
			if (ob->ob_athome || ob->ob_state == CRASHED) {
				continue;
			}
			break;
		case SHOT:
			if (ob->ob_owner == me) {
				continue;
			}
			break;
		case EXPLOSION:
		case BIRD:
		case FLOCK:
		// Bombs: nothing stops a plane flying into its own after
		// letting it go. (Not while holding level just after a drop:
		// that bomb is still inside the plane's box.)
		case BOMB:
			if (holding) {
				continue;
			}
			break;
		case TARGET:
		case OX:
			if (ob->ob_state != STANDING) {
				continue;
			}
			break;
		default:
			continue;
		}
		out[n++] = ob;
	}

	// And the round each enemy plane nearby would fire now: the computer
	// fires when it judges a round will hit the plane on its present
	// course, so a course that this round misses is one it cannot hit.
	for (i = 0; i < num_planes && n < AP_HAZARD_MAX; ++i) {
		OBJECTS *pl = planes[i], *b = &rounds[i];
		int nspeed;

		if (pl == me || pl->ob_faction == me->ob_faction ||
		    pl->ob_athome || !Airborne(pl) || !pl->ob_speed ||
		    abs(pl->ob_x - me->ob_x) > AP_HAZARD_REACH ||
		    abs(pl->ob_y - me->ob_y) > AP_HAZARD_REACH) {
			continue;
		}
		memset(b, 0, sizeof(*b));
		nspeed = pl->ob_speed + BULSPEED + gamenum;
		setdxdy(b, nspeed * COS(pl->ob_angle), nspeed * SIN(pl->ob_angle));
		b->ob_x = pl->ob_x + pl->ob_symbol->w / 2;
		b->ob_y = pl->ob_y - pl->ob_symbol->h / 2;
		b->ob_symbol = &symbol_pixel;
		out[n++] = b;
	}
	return n;
}

// The narrowest gap, in pixels, between the plane and any hazard over the
// next AP_LOOK tics if it holds `flaps` throughout, the hazards carried on
// their present course; very negative if it would fly into the ground.
static int Clearance(OBJECTS *me, int flaps, OBJECTS **hz, int n)
{
	OBJECTS p;
	int t, k, x, y, nangle, worst = 1 << 20;

	copyobj(&p, me);
	nangle = p.ob_angle;
	for (t = 1; t <= AP_LOOK; ++t) {
		if (p.ob_speed) {
			nangle += p.ob_orient ? -flaps : flaps;
			nangle = (nangle + ANGLES) % ANGLES;
			setdxdy(&p, p.ob_speed * COS(nangle),
			        p.ob_speed * SIN(nangle));
		}
		movexy(&p, &x, &y);
		if (y - HighGround(x, 0) < AP_GROUND_CLEAR &&
		    !(landing && abs(x - me->ob_original_ob->x) < AP_RUNWAY)) {
			return -1000 + t;
		}
		// A plane that reaches the top of the sky stalls and drops.
		if (y >= MAX_Y - 4) {
			return -500 + t;
		}
		for (k = 0; k < n; ++k) {
			OBJECTS *o = hz[k];
			int ox = o->ob_x + o->ob_dx * t, oy = o->ob_y + o->ob_dy * t;
			int ow = o->ob_symbol->w, oh = o->ob_symbol->h;
			int gx = imax(ox - (x + SYM_WDTH), x - (ox + ow));
			int gy = imax((oy - oh) - y, (y - SYM_HGHT) - oy);
			int gap = imax(gx, gy);

			// Planes and birds turn, so their course says less about
			// where they will be: more room.
			if (o->ob_type == PLANE || o->ob_type == BIRD ||
			    o->ob_type == FLOCK) {
				gap -= AP_CLEAR_WIDE - AP_CLEAR;
			}

			if (gap < worst) {
				worst = gap;
			}
		}
	}
	return worst;
}

// The flap setting to fly instead of `flaps` if that one would bring the
// plane near a hazard: whichever keeps it furthest clear.
static int Avoid(OBJECTS *me, int flaps)
{
	OBJECTS *hz[AP_HAZARD_MAX];
	int n, f, best, bestgap, gap;

	if (me->ob_athome || !me->ob_speed) {
		return flaps;
	}
	n = Hazards(me, hz);
	if (n == 0) {
		return flaps;
	}
	bestgap = Clearance(me, flaps, hz, n);
	if (bestgap >= AP_CLEAR) {
		return flaps;
	}
	best = flaps;
	for (f = -1; f <= 1; ++f) {
		if (f == flaps) {
			continue;
		}
		gap = Clearance(me, f, hz, n);
		if (gap > bestgap) {
			bestgap = gap;
			best = f;
		}
	}
	return best;
}

// Fly toward (ax, ay), firing at obt if a shot now would hit it: aim() on a
// copy of the plane, read back as buttons.
static int Steer(OBJECTS *me, int ax, int ay, OBJECTS *obt)
{
	OBJECTS cp;
	int keys = 0;

	copyobj(&cp, me);
	// No ob_target: aim() keeps computer planes in formation with their
	// wingmen through it, and the player has none.
	cp.ob_target = NULL;
	cp.ob_home = false;
	cp.ob_firing = NULL;
	cp.ob_mfiring = NULL;
	cp.ob_flaps = 0;
	aim(&cp, ax, ay, obt, false);
	keys = Avoid(me, cp.ob_flaps);
	swerved = keys != cp.ob_flaps;
	cp.ob_flaps = keys;
	keys = 0;

	if (cp.ob_flaps > 0) {
		keys |= K_FLAPU;
	} else if (cp.ob_flaps < 0) {
		keys |= K_FLAPD;
	}
	// With "Harry keys" the game swaps the flaps while flipped.
	if (conf_harrykeys && me->ob_orient && (keys & (K_FLAPU | K_FLAPD))) {
		keys ^= K_FLAPU | K_FLAPD;
	}
	if (cp.ob_accel > me->ob_accel) {
		keys |= K_ACCEL;
	} else if (cp.ob_accel < me->ob_accel) {
		keys |= K_DEACC;
	}
	// aim() turns a computer plane the right way up for nothing; the player
	// has to flip. Not on a tic with flaps: the flip comes first, and turns
	// them the other way.
	if (cp.ob_orient != me->ob_orient && !me->ob_athome &&
	    cp.ob_flaps == 0) {
		keys |= K_FLIP;
	}
	if (me->ob_rounds > 0 && !me->ob_athome &&
	    (cp.ob_firing != NULL || (obt != NULL && InLine(me, obt)))) {
		keys |= K_SHOT;
	}
	return keys;
}

// Is this enemy plane after the player's? A computer plane attacks only a
// player inside its own territory (nearpln() in swmove.c); outside it, it
// cruises, and is a danger only to fly into.
static bool Hostile(const OBJECTS *pl, const OBJECTS *me)
{
	return pl != me && pl->ob_faction != me->ob_faction && !pl->ob_athome &&
	       Airborne(pl) &&
	       in_range(pl->ob_original_ob->territory_l, me->ob_x,
	                pl->ob_original_ob->territory_r);
}

static bool Standing(const OBJECTS *ob, const OBJECTS *me)
{
	const OBJECTS *o;

	for (o = objtop; o != NULL; o = o->ob_next) {
		if (o == ob) {
			return EnemyTarget(o, me);
		}
	}
	return false;
}

// The ground target to work on: the one in hand while it stands and has not
// taken too long, else the nearest other.
static OBJECTS *Goal(OBJECTS *me, int tic)
{
	OBJECTS *ob, *best = NULL, *fallback = NULL;
	int d, bestd = 1 << 30;

	if (goal != NULL && Standing(goal, me)) {
		if (tic - goal_since < AP_TARGET_TICS) {
			return goal;
		}
		skip = goal;
	}
	for (ob = objtop; ob != NULL; ob = ob->ob_next) {
		if (!EnemyTarget(ob, me)) {
			continue;
		}
		if (ob == skip) {
			fallback = ob;
			continue;
		}
		d = abs(ob->ob_x - me->ob_x);
		if (d < bestd) {
			bestd = d;
			best = ob;
		}
	}
	if (best == NULL) {
		best = fallback;
	}
	if (best != goal) {
		goal = best;
		goal_since = tic;
	}
	return goal;
}

// The enemy target a bomb let go now would land on, if any. Its start is
// initbomb()'s and its fall movebomb()'s, worked forward on a copy against
// everything standing nearby; a bomb that would land on one of the player's
// own buildings or an ox is not dropped.
static OBJECTS *BombHits(OBJECTS *me)
{
	OBJECTS b, *ob, *near[AP_BOMB_MAX];
	int n = 0, i, k, angle, x, y;

	// Only in level flight, right way up. A bomb starts inside the plane's
	// box with the plane's own speed and falls away below it from there;
	// let go in a dive, a climb or upside down it can meet the plane.
	if (me->ob_bombs <= 0 || me->ob_bdelay || me->ob_athome ||
	    me->ob_angle != (me->ob_orient ? ANGLES / 2 : 0)) {
		return NULL;
	}
	for (ob = objtop; ob != NULL && n < AP_BOMB_MAX; ob = ob->ob_next) {
		if ((ob->ob_type == TARGET || ob->ob_type == OX) &&
		    ob->ob_state == STANDING &&
		    abs(ob->ob_x - me->ob_x) < AP_BOMB_REACH) {
			near[n++] = ob;
		}
	}
	if (n == 0) {
		return NULL;
	}

	memset(&b, 0, sizeof(b));
	b.ob_dx = me->ob_dx;
	b.ob_dy = me->ob_dy;
	angle = me->ob_orient ? (me->ob_angle + ANGLES / 4) % ANGLES
	                      : (me->ob_angle + 3 * ANGLES / 4) % ANGLES;
	b.ob_x = me->ob_x + ((COS(angle) * 10) >> 8) + 4;
	b.ob_y = me->ob_y + ((SIN(angle) * 10) >> 8) - 4;
	b.ob_life = BOMBLIFE;

	for (i = 0; i < 100; ++i) {
		// adjustfall()
		if (--b.ob_life <= 0) {
			if (b.ob_dy < 0) {
				if (b.ob_dx < 0) {
					++b.ob_dx;
				} else if (b.ob_dx > 0) {
					--b.ob_dx;
				}
			}
			if (b.ob_dy > -10) {
				--b.ob_dy;
			}
			b.ob_life = BOMBLIFE;
		}
		movexy(&b, &x, &y);
		if (y < 0 || x < 0 || x >= (int) currgame->gm_max_x) {
			return NULL;
		}
		for (k = 0; k < n; ++k) {
			ob = near[k];
			// Inside the building's box, a pixel in from each side.
			if (x + 2 >= ob->ob_x + 1 &&
			    x <= ob->ob_x + ob->ob_symbol->w - 2 &&
			    y >= ob->ob_y - ob->ob_symbol->h + 1 &&
			    y - 2 <= ob->ob_y) {
				return EnemyTarget(ob, me) ? ob : NULL;
			}
		}
		if (y <= (int) ground[x]) {
			return NULL;
		}
	}
	return NULL;
}

static bool Explosive(const OBJECTS *ob)
{
	return ob->ob_type == TARGET && (ob->ob_orient == TARGET_OIL_TANK ||
	                                 ob->ob_orient == TARGET_TANKER_TRUCK);
}

// Ready to go up again. Not a full load: the runway is in the middle enemy's
// territory, and a plane sitting on it for the ten seconds a full tank takes
// is one it can strafe at leisure.
static bool Topped(const OBJECTS *me)
{
	return me->ob_life >= AP_READY_FUEL && me->ob_rounds >= AP_READY_ROUNDS &&
	       me->ob_bombs >= AP_READY_BOMBS;
}

// Is an enemy plane after the player's in the air within `reach` across?
static bool EnemyUp(const OBJECTS *me, int reach)
{
	int i;

	for (i = 0; i < num_planes; ++i) {
		const OBJECTS *pl = planes[i];

		if (Hostile(pl, me) && abs(pl->ob_x - me->ob_x) < reach) {
			return true;
		}
	}
	return false;
}

static int HomeDistance(const OBJECTS *me)
{
	return abs(me->ob_x - me->ob_original_ob->x);
}

static bool NeedHome(const OBJECTS *me)
{
	return me->ob_life < HomeDistance(me) + AP_FUEL_MARGIN ||
	       me->ob_rounds < AP_ROUNDS_LOW || me->ob_bombs <= 0 ||
	       PlaneIsWounded(me->ob_state);
}

// A target with its roof nearly at the top of the sky (the one on the slope
// at the left edge of the map) has no room over it for a bombing run. It
// gets a strafing run instead: level at its own height, guns and bombs, and
// a turn away well short of it.
static int StrafeRun(OBJECTS *me, OBJECTS *t, int tic)
{
	int keys, d = abs(me->ob_x - t->ob_x);
	OBJECTS *hit;

	if (d < AP_STRAFE_BREAK) {
		breaking = true;
	} else if (d > AP_STRAFE_AGAIN) {
		breaking = false;
	}
	if (breaking) {
		lp_autoplay_mode = "break";
		return Steer(me, t->ob_x + (me->ob_x > t->ob_x ? 250 : -250),
		             t->ob_y - 30, NULL) &
		       ~K_SHOT;
	}
	lp_autoplay_mode = "strafe";
	keys = Steer(me, t->ob_x + t->ob_symbol->w / 2,
	             t->ob_y - t->ob_symbol->h / 2, t);
	hit = EnemyUp(me, AP_SAFE_DROP) ? NULL : BombHits(me);
	if (hit != NULL) {
		keys = K_BOMB | (keys & (K_SHOT | K_ACCEL | K_DEACC));
		hold_until = tic + 1 + AP_BOMB_HOLD;
	}
	return keys;
}

// A bombing run: level at AP_BOMB_HEIGHT over the target, letting a bomb go
// at the tic it would land. After one that will set off an oil tank, a climb
// straight on, out of reach of what it throws up.
static int BombRun(OBJECTS *me, OBJECTS *t, int tic)
{
	int h = t->ob_y + AP_BOMB_HEIGHT;
	int keys;
	OBJECTS *hit;

	if (t->ob_y + AP_BOMB_HEIGHT / 2 > AP_CEILING) {
		return StrafeRun(me, t, tic);
	}
	if (tic < escape_until) {
		lp_autoplay_mode = "escape";
		return Steer(me, me->ob_x + (me->ob_dx < 0 ? -200 : 200),
		             AP_CEILING, NULL);
	}
	lp_autoplay_mode = "bomb";
	if (h > AP_CEILING) {
		h = AP_CEILING;
	}
	keys = Steer(me, t->ob_x + t->ob_symbol->w / 2, h, NULL);
	hit = EnemyUp(me, AP_SAFE_DROP) ? NULL : BombHits(me);
	if (hit != NULL) {
		// No flaps on the drop's tic either (see the hold in Pilot).
		keys = K_BOMB | (keys & (K_ACCEL | K_DEACC));
		hold_until = tic + 1 + AP_BOMB_HOLD;
		if (Explosive(hit)) {
			escape_until = tic + AP_ESCAPE_TICS;
		}
	}
	return keys;
}

// Bringing the plane home. The game's Home flies a plane back, but from
// wherever it happens to be it can come down at the runway too steep and
// fast to land: the game lands a plane only at the start of a tic, when it
// is inside a box round the runway, and one diving through that box between
// two tics hits the ground first. So the way back is flown here: to a point
// above and to the right of the runway (the side clear of the player's own
// buildings, beyond the ox), then a final approach heading left, level a few
// pixels over runway height, and Home pressed only for the last few tics.
static int Homeward(OBJECTS *me)
{
	int hx = me->ob_original_ob->x, hy = me->ob_orig_y;
	int dx = me->ob_x - hx, keys;

	// Heading left anywhere short of the point the approach starts from
	// (and the circle a plane flies round it) is on final.
	if (dx > 0 && dx < AP_FINAL + 60 && me->ob_dx < 0) {
		if (dx < AP_TOUCH) {
			lp_autoplay_mode = "land";
			return K_HOME;
		}
		lp_autoplay_mode = "final";
		landing = true;
		keys = Steer(me, hx, hy + AP_FINAL_HEIGHT, NULL);
		landing = false;
		return keys & ~K_SHOT;
	}
	// Far out, the game's Home flies the long way back best, unless
	// something is in the way.
	if (abs(dx) > AP_PATTERN) {
		keys = Steer(me, hx, hy + AP_PATTERN_HEIGHT, NULL);
		lp_autoplay_mode = swerved ? "home-swerve" : "home";
		return swerved ? keys & ~K_SHOT : K_HOME;
	}
	lp_autoplay_mode = "pattern";
	keys = Steer(me, hx + AP_FINAL + 30, hy + AP_PATTERN_HEIGHT, NULL);
	return keys & ~K_SHOT;
}

// Whatever else it is doing, a round for any enemy plane after it that a
// round now would reach (not on a bomb's tic: the bomb goes alone).
static int Opportunist(OBJECTS *me, int keys)
{
	int i;

	if ((keys & (K_SHOT | K_BOMB)) || me->ob_rounds <= 0 || me->ob_athome) {
		return keys;
	}
	for (i = 0; i < num_planes; ++i) {
		if (Hostile(planes[i], me) && InLine(me, planes[i])) {
			return keys | K_SHOT;
		}
	}
	return keys;
}

static int Pilot(OBJECTS *me, int tic)
{
	OBJECTS *t;

	if (me->ob_endsts != PLAYING || tic < lp_autoplay_delay) {
		return 0;
	}
	if (!Airborne(me)) {
		// Falling, crashed, or waiting for the next plane.
		going_home = false;
		return 0;
	}

	// A bomb leaves inside the bottom of the plane's own box, moving with
	// it, and rides there for several tics before it falls clear. Any
	// change of pitch in those tics draws the plane in another attitude,
	// whose pixels can meet the bomb's, and the two collide. So for those
	// tics: straight on, no flaps, whatever else is going on -- unless
	// flying straight would hit something outright (the ground, a
	// building, another plane), which earns a swerve.
	if (!me->ob_athome && tic < hold_until) {
		int f;

		lp_autoplay_mode = "hold";
		holding = true;
		f = Avoid(me, 0);
		holding = false;
		return f > 0 ? K_FLAPU : f < 0 ? K_FLAPD : 0;
	}

	if (me->ob_athome) {
		going_home = false;
		if (!Topped(me)) {
			lp_autoplay_mode = "rearm";
			return 0;
		}
	} else if (going_home || NeedHome(me)) {
		// Straight home, firing only at what crosses its guns: an enemy
		// flies as fast as it does, so one fought on the way would
		// still be there after every pass, and the way home would
		// never end.
		going_home = true;
		return Opportunist(me, Homeward(me));
	}

	// No dogfights: the enemy planes come back as often as they are shot
	// down, and a pilot that turned to fight them did little else. It
	// dodges them (Avoid), fires at whatever crosses its guns, and gets on
	// with the bombing.
	t = Goal(me, tic);
	if (t == NULL) {
		return 0;
	}
	return Opportunist(me, BombRun(me, t, tic));
}

// ---------------------------------------------------------------------------
// The run's own course: where it is not the pilot's
//
// Left to itself the pilot does not win the level: the enemy planes come
// back as often as they are shot down, and a plane is lost every few
// minutes. But the game is deterministic -- the same buttons on the same
// tics play the same game -- so it only has to win once. The host's solver
// (host/host.c, sopwithhost solve) flies the pilot with rewinds: where a
// plane would be lost, it goes back a few seconds and tries the stretch
// again with the pilot's flaps nudged at random, until the level is won
// without a loss. Those nudges are the run: lp_autoplay_run.h, the tics where
// its buttons differ from the pilot's, which this applies on top of it.
// ---------------------------------------------------------------------------

#include "lp_autoplay_run.h"

bool lp_autoplay_use_run = true;
int (*lp_autoplay_hook)(int tic, int keys);

// The buttons in a byte, as the run stores them.
static const int packed_bits[8] = {K_FLAPU, K_FLAPD, K_FLIP,  K_SHOT,
                                   K_BOMB,  K_HOME,  K_ACCEL, K_DEACC};

int LP_AutoplayPack(int keys)
{
	int i, b = 0;

	for (i = 0; i < 8; ++i) {
		if (keys & packed_bits[i]) {
			b |= 1 << i;
		}
	}
	return b;
}

int LP_AutoplayUnpack(int b)
{
	int i, keys = 0;

	for (i = 0; i < 8; ++i) {
		if (b & (1 << i)) {
			keys |= packed_bits[i];
		}
	}
	return keys;
}

// The run's buttons for this tic, if it sets them.
static int Course(int tic, int keys)
{
	static unsigned cursor;
	const unsigned n = sizeof(lp_autoplay_run) / sizeof(lp_autoplay_run[0]);

	if (!lp_autoplay_use_run) {
		return keys;
	}
	// Tics only go forward within a level; back to the start for a new one.
	if (cursor > 0 && (cursor >= n || lp_autoplay_run[cursor - 1][0] >= tic)) {
		cursor = 0;
	}
	while (cursor < n && lp_autoplay_run[cursor][0] < tic) {
		++cursor;
	}
	if (cursor < n && lp_autoplay_run[cursor][0] == tic) {
		return LP_AutoplayUnpack(lp_autoplay_run[cursor][1]);
	}
	return keys;
}

// The cartridge says on its debug serial port (which LoopyMSE logs under -v)
// at which tic each enemy target falls and each plane is lost, so that the
// run in LoopyMSE or on a console can be checked against the host's: "T"
// tic and targets left, "L" tic. Short, as the port's 9600 baud holds the
// game for a millisecond a character.
static void Log(OBJECTS *me, int tic)
{
#ifndef LP_HOST
	static int left = -1, crashes;
	OBJECTS *ob;
	int n = 0;
	char buf[24];

	for (ob = objtop; ob != NULL; ob = ob->ob_next) {
		n += EnemyTarget(ob, me);
	}
	if (tic == 0) {
		left = n;
		crashes = 0;
	}
	if (n != left) {
		snprintf(buf, sizeof(buf), "T%d %d\n", tic, n);
		LP_DebugPrint(buf);
		left = n;
	}
	if (me->ob_crashcnt != crashes && me->ob_endsts == PLAYING) {
		snprintf(buf, sizeof(buf), "L%d\n", tic);
		LP_DebugPrint(buf);
		crashes = me->ob_crashcnt;
	}
#else
	(void) me;
	(void) tic;
#endif
}

void LP_AutoplayTic(void)
{
	OBJECTS *me = consoleplayer;
	int tic, keys;

	Press(0);
	if (playmode != PLAYMODE_COMPUTER || me == NULL) {
		return;
	}
	menu_calls = 0;

	// latest_player_time is the tic this command is for. Tic 0 is a new
	// level: the same seed, and nothing carried over from the last one.
	tic = latest_player_time[player];
	if (tic == 0 || tic < last_tic) {
		explseed = lp_autoplay_seed;
		goal = skip = NULL;
		goal_since = 0;
		escape_until = 0;
		hold_until = 0;
		going_home = false;
		breaking = false;
	}
	last_tic = tic;

	keys = Course(tic, Pilot(me, tic));
	if (lp_autoplay_hook != NULL) {
		keys = lp_autoplay_hook(tic, keys);
	}
	Press(keys);
	Log(me, tic);
}

enum menukey LP_AutoplayMenuKey(void)
{
	int n = menu_calls++ % (AP_TITLE_WAIT + AP_MENU_STEP);

	// The title is the only menu an autoplay run meets, and "player vs.
	// computer" is its second item.
	if (playmode != PLAYMODE_UNSET) {
		return MENUKEY_NONE;
	}
	if (n == AP_TITLE_WAIT - 1) {
		return MENUKEY_DOWN;
	}
	if (n == AP_TITLE_WAIT + AP_MENU_STEP - 1) {
		return MENUKEY_START;
	}
	return MENUKEY_NONE;
}

#endif // LP_AUTOPLAY
