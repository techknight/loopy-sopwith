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
// What it goes for: the level swept as a player sweeps it, out to the left
// and then across and out to the right, each enemy building taken as the
// plane comes to it, bombed from a run flown well above it or shot down in a
// dive, and any enemy plane that crosses its guns on the way; one on its
// tail it flies on away from rather than turning to fight. Around that: a
// lookahead that steers clear of whatever would bring the plane down, half
// loops back from the walls at the ends of the map, and its own approach to
// the runway. Short of fuel (or of rounds and bombs both) it goes home,
// rearms and goes again. docs/architecture.md has the whole of it, and what
// each part cost to learn.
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

// No bomb is let go with an enemy plane after it this near (and this much
// nearer again if it is coming the other way): the level flight after a drop
// (see the hold in Pilot) is an easy shot.
#define AP_SAFE_DROP    120
#define AP_SAFE_CLOSING 100
// Tics spent climbing away after bombing an oil tank or tanker, whose debris
// flies up about 100 pixels.
#define AP_ESCAPE_TICS 30
// Tics held level, flaps untouched, after any drop.
#define AP_BOMB_HOLD 10

// Fuel kept for the way home on top of the distance: a plane burns its speed
// each tic and covers that much ground, so a full tank (9000) is 9000
// pixels of flying, and a sweep of the level, out to the left and then the
// right, about 3700 of them plus its passes. The margin is for the passes on
// the way, and the circuit to land.
#define AP_FUEL_MARGIN 1500
// With fewer rounds than this and no bombs, it goes home to rearm.
#define AP_ROUNDS_LOW 10
// Crossing the runway from the left to the right with less than this fuel,
// within AP_TOPUP_REACH of it, it lands to top up (TopUp).
#define AP_TOPUP_FUEL  6000
#define AP_TOPUP_REACH 300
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
// The sweep (Goal): a target the plane has passed by more than this is
// behind it, and left for the way back.
#define AP_PASSED 24

// The farthest a round goes (18 pixels a tic for 10 tics), give or take.
#define AP_GUN_REACH 200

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
// A strafing run comes in AP_STRAFE_HIGH over the middle of its target (its
// dive, at 22.5 degrees, then starts about 120 pixels out; see dives[] for
// the steeper one), dives only from at least AP_STRAFE_LOW over it, turns
// away AP_STRAFE_BREAK short, climbing to AP_STRAFE_CLIMB over it, and comes
// round for another once AP_STRAFE_AGAIN off.
#define AP_STRAFE_HIGH  50
#define AP_STRAFE_LOW   24
#define AP_STRAFE_BREAK 70
#define AP_STRAFE_CLIMB 70
#define AP_STRAFE_AGAIN 200
// A building with no room over it for that (in a corner of the map) is shot
// at from below, climbing, from AP_CLIMB_FAR out to AP_CLIMB_NEAR. A break
// carries on ahead, unless the wall at the end of the map is within AP_WALL.
#define AP_CLIMB_FAR  180
#define AP_CLIMB_NEAR 130
#define AP_WALL       200
// A dive's line must pass this far over the ground (the middle of the plane:
// Avoid() wants its top AP_GROUND_CLEAR up).
#define AP_DIVE_CLEAR 20
// Heading into a wall, it turns back (TurnBack) once the ground ahead comes
// within AP_TURN_ROOM of its height inside AP_TURN_DIST: a half loop takes
// about 40 pixels each way.
#define AP_TURN_ROOM 40
#define AP_TURN_DIST 100
// Room above the plane a half loop upwards needs.
#define AP_LOOP_ROOM 44

static int menu_calls;
static int last_tic = -1;
static OBJECTS *goal; // the ground target being worked on
static int goal_since;
static OBJECTS *skip; // one given up on for now
static int sweep;     // the way the targets are being swept: -1 left, 1 right
static bool going_home;
static bool swerved; // the last Steer() changed course to miss something
// On the way home: over the runway, the ground is not something to swerve
// from.
static bool landing;
// Turning away from a strafing run, until far enough off to come round again,
// carrying on the way it was going when it broke off.
static bool breaking;
static int break_way;
// Down the line of a strafing dive.
static bool diving;
// Holding level just after a drop.
static bool holding;
// Turning back from the wall this side (-1 left, 1 right), or 0, the angle
// changing by turn_step a tic.
static int turning;
static int turn_step;
static int escape_until; // climbing away from an oil tank until this tic
static int hold_until;   // holding level after a drop until this tic

// What the pilot is doing, for the host harness's trace.
const char *lp_autoplay_mode = "";
int lp_autoplay_goal_x = -1;
const char *lp_autoplay_avoid = "";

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

// An oil tank or tanker, whose debris flies up about 100 pixels: bombed from
// well above, never shot at from close in.
static bool Explosive(const OBJECTS *ob)
{
	return ob->ob_type == TARGET && (ob->ob_orient == TARGET_OIL_TANK ||
	                                 ob->ob_orient == TARGET_TANKER_TRUCK);
}

// Can the plane go after this target as it is? Anything can be shot, but an
// oil tank is bombed, and that needs a bomb.
static bool Workable(const OBJECTS *ob, const OBJECTS *me)
{
	return EnemyTarget(ob, me) && (!Explosive(ob) || me->ob_bombs > 0);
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
// debris, birds, and rounds that are not its own. (Rounds in the air, not
// the one an enemy plane would fire now: dodging that one too, with an enemy
// on its tail, turned every run on a building into loops, and loops into a
// dogfight.)
static int Hazards(OBJECTS *me, OBJECTS **out)
{
	OBJECTS *ob;
	int n = 0;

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
	return n;
}

// What the narrowest gap Clearance() found was to, for the trace.
static const char *clear_why = "";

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
			clear_why = "ground";
			return -1000 + t;
		}
		// A plane that reaches the top of the sky stalls and drops.
		if (y >= MAX_Y - 4) {
			clear_why = "sky";
			return -500 + t;
		}
		for (k = 0; k < n; ++k) {
			OBJECTS *o = hz[k];
			int ox = o->ob_x + o->ob_dx * t, oy = o->ob_y + o->ob_dy * t;
			int ow = o->ob_symbol->w, oh = o->ob_symbol->h;
			int gx = imax(ox - (x + SYM_WDTH), x - (ox + ow));
			int gy = imax((oy - oh) - y, (y - SYM_HGHT) - oy);
			int gap = imax(gx, gy);

			// Birds turn, so their course says less about where they
			// will be: more room. (Not enemy planes: room enough to be
			// sure of them was a swerve every few tics with one on the
			// plane's tail, and the swerves undid every line-up.)
			if (o->ob_type == BIRD || o->ob_type == FLOCK) {
				gap -= AP_CLEAR_WIDE - AP_CLEAR;
			}

			if (gap < worst) {
				static const char *const names[] = {
				    [PLANE] = "plane", [BOMB] = "bomb",   [SHOT] = "shot",
				    [TARGET] = "target", [EXPLOSION] = "debris",
				    [BIRD] = "bird",   [FLOCK] = "flock", [OX] = "ox",
				};

				worst = gap;
				clear_why = o->ob_type < (int) (sizeof(names) /
				                                sizeof(names[0])) &&
				                    names[o->ob_type] != NULL
				                ? names[o->ob_type]
				                : "?";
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
	const char *why;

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
	why = clear_why;
	// Of the settings that clear it, the one nearest what the pilot wanted
	// (so a dodge costs the line-up it is flying as little as it can);
	// with none clear, the one that comes nearest to it.
	best = flaps;
	for (f = -1; f <= 1; ++f) {
		bool safe, best_safe = bestgap >= AP_CLEAR;

		if (f == flaps) {
			continue;
		}
		gap = Clearance(me, f, hz, n);
		safe = gap >= AP_CLEAR;
		if (safe && best_safe && best != flaps) {
			// Two clear: the nearer the wish, then the roomier.
			if (abs(f - flaps) < abs(best - flaps) ||
			    (abs(f - flaps) == abs(best - flaps) && gap > bestgap)) {
				bestgap = gap;
				best = f;
			}
		} else if ((safe && !best_safe) || (!safe && !best_safe &&
		                                    gap > bestgap)) {
			bestgap = gap;
			best = f;
		}
	}
	if (best != flaps) {
		lp_autoplay_avoid = why;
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

static bool Cornered(const OBJECTS *t);
static int Dive(int cx, int cy, int side);
static bool Wall(int x, int way);

// Can the plane work this target flying the way `dir` points? An oil tank is
// bombed, either way. Another is shot at in a dive from behind it (in a
// corner, climbing towards it), and a hill can block the dive from one side.
static bool Attackable(const OBJECTS *t, int dir)
{
	int cx = t->ob_x + t->ob_symbol->w / 2, cy = t->ob_y - t->ob_symbol->h / 2;

	if (Explosive(t)) {
		return true;
	}
	if (Cornered(t)) {
		return Wall(cx, dir);
	}
	return Dive(cx, cy, -dir) >= 0;
}

// The nearest target still to be worked that lies ahead of the plane the
// way it is sweeping (or that it is just passing over), and (unless `any`)
// that can be worked from that way.
static OBJECTS *Ahead(const OBJECTS *me, int dir, bool any)
{
	OBJECTS *ob, *best = NULL;
	int a, besta = 1 << 30;

	for (ob = objtop; ob != NULL; ob = ob->ob_next) {
		if (!Workable(ob, me) || ob == skip ||
		    (!any && !Attackable(ob, dir))) {
			continue;
		}
		a = (ob->ob_x + ob->ob_symbol->w / 2 - me->ob_x - SYM_WDTH / 2) *
		    dir;
		if (a >= -AP_PASSED && a < besta) {
			besta = a;
			best = ob;
		}
	}
	return best;
}

// The ground target to work on. The level is played as a player plays the
// first level: in one tank, without going home -- out to the left, downing
// every building on the way, then back across and out to the right. Never
// turning back for a building just missed, and never turning on an enemy
// plane: a building is worked as the plane comes to it, and one it gets past
// (or can only get at from the other way) is taken on the way back. So the
// plane keeps flying the way it is sweeping, away from anything on its tail,
// and turns round only at the end of the line, where there is nothing left
// ahead. A new plane starts out to the left while anything stands there.
// None, with targets still standing, means only oil tanks are left and no
// bombs.
static OBJECTS *Goal(OBJECTS *me, int tic)
{
	OBJECTS *t;

	if (goal != NULL && Standing(goal, me) && goal != skip &&
	    tic - goal_since >= AP_TARGET_TICS) {
		skip = goal;
	}
	// A building that can only be worked from the other way waits for the
	// sweep back.
	t = Ahead(me, sweep, false);
	if (t == NULL) {
		sweep = -sweep;
		t = Ahead(me, sweep, false);
	}
	if (t == NULL) {
		t = Ahead(me, sweep, true);
	}
	if (t == NULL) {
		sweep = -sweep;
		t = Ahead(me, sweep, true);
	}
	if (t == NULL && skip != NULL && Standing(skip, me) &&
	    Workable(skip, me)) {
		t = skip; // all that is left
		skip = NULL;
	}
	if (t != goal) {
		goal = t;
		goal_since = tic;
		breaking = diving = false;
	}
	lp_autoplay_goal_x = goal != NULL ? goal->ob_x : -1;
	return goal;
}

// Which way a plane on the runway sets out: left while there is anything to
// work there.
static int SetOut(const OBJECTS *me)
{
	const OBJECTS *ob;

	for (ob = objtop; ob != NULL; ob = ob->ob_next) {
		if (Workable(ob, me) && ob->ob_x < me->ob_original_ob->x) {
			return -1;
		}
	}
	return 1;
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

// Home only when it must: on the first level a player goes round in one tank,
// and a trip home costs minutes. Fuel short of the way back, or nothing left
// to shoot or drop. (The oil tanks that want bombs send it home themselves,
// in Pilot, when they are all that is left and there are none.)
static bool NeedHome(const OBJECTS *me)
{
	return me->ob_life < HomeDistance(me) + AP_FUEL_MARGIN ||
	       (me->ob_rounds < AP_ROUNDS_LOW && me->ob_bombs <= 0) ||
	       PlaneIsWounded(me->ob_state);
}

// Does the ground rise to the top of the sky within AP_WALL ahead of x, the
// way `way` points? Only at the ends of the map.
static bool Wall(int x, int way)
{
	int i, gx;

	for (i = 0; i < AP_WALL; i += 4) {
		gx = x + way * i;
		if (gx < 0 || gx >= (int) currgame->gm_max_x ||
		    (int) ground[gx] >= MAX_Y - SYM_HGHT) {
			return true;
		}
	}
	return false;
}

// A half loop, to turn back from the wall at one end of the map (wall: -1
// the left, 1 the right): upwards where there is room for one under the top
// of the sky, downwards where there is not (aim() would try one upwards
// regardless, and stall). Once begun it is flown to the end (Pilot), the
// same way round: a turn given up halfway, nose straight up or down, stalls
// or goes into the ground.
static int TurnBack(OBJECTS *me, int wall)
{
	int flaps;

	if (turning == 0) {
		bool up = me->ob_y + AP_LOOP_ROOM < MAX_Y - 4;

		// Up from heading left, the angle falls through straight up to
		// heading right; down, it climbs through straight down.
		turn_step = (wall < 0 ? 1 : -1) * (up ? -1 : 1);
		turning = wall;
	}
	flaps = Avoid(me, me->ob_orient ? -turn_step : turn_step);
	lp_autoplay_mode = "turn back";
	return flaps > 0 ? K_FLAPU : flaps < 0 ? K_FLAPD : 0;
}

// Heading into a wall, and near enough to it to need to turn now: the ground
// ahead comes within AP_TURN_ROOM of the plane's height inside AP_TURN_DIST.
static bool WallClose(const OBJECTS *me)
{
	int way = me->ob_dx < 0 ? -1 : 1;
	int x0 = way < 0 ? me->ob_x : me->ob_x + SYM_WDTH, i, x;

	if (me->ob_dx == 0 || !Wall(x0, way)) {
		return false;
	}
	for (i = 0; i < AP_TURN_DIST; i += 2) {
		x = x0 + way * i;
		if (x < 0 || x >= (int) currgame->gm_max_x ||
		    (int) ground[x] >= me->ob_y - AP_TURN_ROOM) {
			return true;
		}
	}
	return false;
}

// Done with the left and crossing the runway on the way out to the right,
// without the fuel the right will take: in to top up now, in passing,
// rather than all the way back from the far end later.
static bool TopUp(const OBJECTS *me)
{
	int dx = me->ob_x - me->ob_original_ob->x;

	return sweep > 0 && me->ob_dx > 0 && dx < 0 && dx > -AP_TOPUP_REACH &&
	       me->ob_life < AP_TOPUP_FUEL && SetOut(me) > 0;
}

// Oil tanks still standing: each wants one of the bombs kept back for it.
static int TanksLeft(const OBJECTS *me)
{
	const OBJECTS *ob;
	int n = 0;

	for (ob = objtop; ob != NULL; ob = ob->ob_next) {
		n += EnemyTarget(ob, me) && Explosive(ob);
	}
	return n;
}

// Is an enemy plane after the player's near enough to be on it while it holds
// level after a drop? One coming the other way closes at twice the speed.
static bool Threat(const OBJECTS *me)
{
	int i;

	for (i = 0; i < num_planes; ++i) {
		const OBJECTS *pl = planes[i];
		int dx = pl->ob_x - me->ob_x;
		int reach = dx * (me->ob_dx - pl->ob_dx) > 0
		                ? AP_SAFE_DROP + AP_SAFE_CLOSING
		                : AP_SAFE_DROP;

		if (Hostile(pl, me) && abs(dx) < reach &&
		    abs(pl->ob_y - me->ob_y) < reach) {
			return true;
		}
	}
	return false;
}

// One of the plane's own bombs still falling.
static bool BombAloft(const OBJECTS *me)
{
	const OBJECTS *ob;

	for (ob = objtop; ob != NULL; ob = ob->ob_next) {
		if (ob->ob_type == BOMB && ob->ob_owner == me) {
			return true;
		}
	}
	return false;
}

// The target a bomb let go now would land on. None with an enemy plane near
// (Threat): during the hold after a drop, a swerve from its rounds puts the
// plane into its own bomb. None while the last bomb is still falling: the
// two meet, or the plane flies on through the first one's blast. And none
// that is not an oil tank with only the bombs kept back for those left.
static OBJECTS *Drop(OBJECTS *me)
{
	OBJECTS *hit;

	if (BombAloft(me)) {
		return NULL;
	}
	hit = BombHits(me);
	if (hit == NULL) {
		return NULL;
	}
	// The oil tank sits by the middle enemy's own runway, and an enemy is
	// near it nearly always; a bomb is the only way to bring it down.
	if (Explosive(hit)) {
		return hit;
	}
	if (Threat(me) || me->ob_bombs <= TanksLeft(me)) {
		return NULL;
	}
	return hit;
}

// A building with its roof so near the top of the sky that there is no room
// over it to dive on it from: the two in the corners of the map.
static bool Cornered(const OBJECTS *t)
{
	return t->ob_y - t->ob_symbol->h / 2 + AP_STRAFE_HIGH > AP_CEILING;
}

// The dives a strafing run can make: 22.5 degrees below the horizon from
// AP_STRAFE_HIGH over the building's middle, starting about two and a half
// times that far out (num / den), and 45 from higher, for a building in a
// hollow, whose shallow line runs into the hill short of it.
static const struct {
	int steps;    // below the horizon, in ANGLES
	int high;     // over the building's middle where the dive starts
	int num, den; // how far out that is, for each pixel of height
	int brk;      // how far short of the building it breaks off
} dives[2] = {
    {1, AP_STRAFE_HIGH, 12, 5, AP_STRAFE_BREAK},
    // Breaking off as far out as the shallow dive does, this one would be
    // over almost as soon as it began, a round or two fired.
    {2, 80, 1, 1, 35},
};

// Which dive (dives[]) clears the ground all the way in from `side` of a
// building whose middle is (cx, cy), to where it breaks off; -1 if none.
static int Dive(int cx, int cy, int side)
{
	int k, r, x, start;

	for (k = 0; k < 2; ++k) {
		start = dives[k].high * dives[k].num / dives[k].den;
		for (r = dives[k].brk / 2; r <= start; r += 4) {
			x = cx + side * r;
			if (x < SYM_WDTH || x >= (int) currgame->gm_max_x - SYM_WDTH ||
			    cy + r * dives[k].den / dives[k].num <
			        HighGround(x - SYM_WDTH / 2, 0) + AP_DIVE_CLEAR) {
				break;
			}
		}
		if (r > start) {
			return k;
		}
	}
	return -1;
}

// A strafing run, for everything but the oil tanks: on the first level two
// rounds bring a building down, and rounds come by the hundred where bombs
// come by the five.
//
// The plane comes at the building level, AP_STRAFE_HIGH over its middle,
// and at the tic it crosses the line of a 22.5-degree dive to it (about
// two and a half times as far off as it is high) it noses down to exactly
// that and holds it, firing whenever a round would reach the building: a
// plane flying down the line to a target keeps its guns on it all the way.
// (Steering at the building instead overshoots the dive, and the rounds go
// into the ground short of it.) It turns away and up AP_STRAFE_BREAK short,
// so that a building that falls throws its debris (up to about 30 pixels)
// at empty air. Any bomb that would land on a target on the way goes too.
static int StrafeRun(OBJECTS *me, OBJECTS *t, int tic)
{
	int cx = t->ob_x + t->ob_symbol->w / 2, cy = t->ob_y - t->ob_symbol->h / 2;
	int dx = cx - (me->ob_x + SYM_WDTH / 2), d = abs(dx);
	int high = me->ob_y - SYM_HGHT / 2 - cy;
	int side = dx < 0 ? 1 : -1; // which side of it the plane is
	int way = me->ob_dx < 0 ? -1 : 1;
	bool towards = me->ob_dx * dx > 0;
	// No room to dive on it: shot at climbing, from below.
	bool level = Cornered(t);
	int keys, appr, k;
	OBJECTS *hit;

	// Which dive, from which side: the shallow one where its line is clear
	// of the ground, the steep one where a hill short of the building is in
	// the way, from the plane's own side if either will do there.
	appr = side;
	k = Dive(cx, cy, side);
	if (k < 0 && (k = Dive(cx, cy, -side)) >= 0) {
		appr = -side;
	}
	if (k < 0) {
		k = 1;
	}

	if (d < (level ? AP_CLIMB_NEAR : dives[k].brk)) {
		if (!breaking) {
			break_way = way;
		}
		breaking = true;
		diving = false;
	} else if (d > AP_STRAFE_AGAIN) {
		breaking = false;
	}
	// The way it was going when it broke off, up over the building and
	// on: turning back costs a half loop, and the next pass, or the next
	// building, is as likely ahead. (The way it was going then, not now:
	// the climb can go past straight up, and the plane would loop back.)
	// Not where the ground ahead rises to the top of the sky, the walls at
	// the ends of the map: there it turns back.
	if (breaking) {
		lp_autoplay_mode = "break";
		way = break_way;
		if (Wall(me->ob_x + SYM_WDTH / 2, way)) {
			return TurnBack(me, way);
		}
		return Steer(me, me->ob_x + way * 250,
		             imin(t->ob_y + AP_STRAFE_CLIMB, AP_CEILING), NULL) &
		       ~K_SHOT;
	}

	// The buildings in the corners where the ends of the map meet the top
	// of the sky, their roofs at its very top: no room over them to dive or
	// to bomb from. But the ground falls away from each at 45 degrees, and a
	// plane climbing at 22.5 up that slope towards one has its guns on it
	// and room under it all the way: along that line it fires from
	// AP_CLIMB_FAR out (about a round's reach) to AP_CLIMB_NEAR, where
	// there is still room above for the half loop back (the break, above).
	if (level) {
		int my = me->ob_y - SYM_HGHT / 2;
		int want = dx > 0 ? 1 : ANGLES / 2 - 1;
		int off = (me->ob_angle - want + ANGLES + ANGLES / 2) % ANGLES -
		          ANGLES / 2;

		if (!diving && towards && d <= AP_CLIMB_FAR &&
		    abs(my - (cy - d * 5 / 12)) <= 8 && abs(off) <= 1) {
			diving = true;
		}
		if (diving && !towards) {
			diving = false;
		}
		if (diving) {
			int flaps = off == 0 ? 0 : off < 0 ? 1 : -1;

			if (me->ob_orient) {
				flaps = -flaps;
			}
			flaps = Avoid(me, flaps);
			lp_autoplay_mode = "strafe";
			keys = flaps > 0 ? K_FLAPU : flaps < 0 ? K_FLAPD : 0;
			if (me->ob_rounds > 0 && InLine(me, t)) {
				keys |= K_SHOT;
			}
		} else {
			// Onto the line: at a point on it a little ahead, or out
			// beyond its start to come round.
			int r = towards && d < AP_CLIMB_FAR + 80 ? d - 40
			                                         : AP_CLIMB_FAR + 60;

			r = imax(r, AP_CLIMB_NEAR);
			lp_autoplay_mode = "line up";
			keys = Steer(me, cx + side * r, cy - r * 5 / 12, t);
		}
		return keys;
	}

	// On the line of the dive, heading in, near level: down it. (Not from
	// the top of a loop: by the time the nose is down the plane is above
	// the line, and its rounds go over the building.)
	if (!diving && towards && side == appr && high >= AP_STRAFE_LOW &&
	    abs(((me->ob_angle - (dx > 0 ? 0 : ANGLES / 2) + ANGLES + ANGLES / 2) %
	         ANGLES) -
	        ANGLES / 2) <= 1 &&
	    d * dives[k].den * 10 >= high * dives[k].num * 9 &&
	    d * dives[k].den * 10 <= high * dives[k].num * 11 + 40 * dives[k].den) {
		diving = true;
	}
	if (diving && (!towards || high < AP_STRAFE_LOW / 2 || high > d * 2)) {
		diving = false;
	}
	if (diving) {
		// Down the line to the building: of the two dives' angles, the
		// one nearer the line from here (22.5 degrees is a rise of 0.41
		// on 1, 45 of 1 on 1), so that the guns stay on it however the
		// dive began.
		int steps = high * 20 < d * 13 ? 1 : 2;
		int want = dx > 0 ? ANGLES - steps : ANGLES / 2 + steps;
		int turn = (want - me->ob_angle + ANGLES) % ANGLES;
		int flaps = turn == 0 ? 0 : turn < ANGLES / 2 ? 1 : -1;

		if (me->ob_orient) {
			flaps = -flaps;
		}
		flaps = Avoid(me, flaps);
		lp_autoplay_mode = "strafe";
		keys = flaps > 0 ? K_FLAPU : flaps < 0 ? K_FLAPD : 0;
		if (me->ob_rounds > 0 && InLine(me, t)) {
			keys |= K_SHOT;
		}
	} else {
		// In level at the height of the dive's start, from out beyond it
		// on the side it is flown from.
		int start = dives[k].high * dives[k].num / dives[k].den;

		lp_autoplay_mode = "line up";
		keys = Steer(me,
		             towards && side == appr && d < AP_STRAFE_AGAIN
		                 ? cx
		                 : cx + appr * start,
		             imin(cy + dives[k].high, AP_CEILING), t);
	}
	hit = Drop(me);
	if (hit != NULL) {
		keys = K_BOMB | (keys & (K_SHOT | K_ACCEL | K_DEACC));
		hold_until = tic + 1 + AP_BOMB_HOLD;
	}
	return keys;
}

// A bombing run, for the oil tanks: level at AP_BOMB_HEIGHT over the target,
// letting a bomb go at the tic it would land, then a climb straight on, out
// of reach of what the tank throws up.
static int BombRun(OBJECTS *me, OBJECTS *t, int tic)
{
	int h = t->ob_y + AP_BOMB_HEIGHT;
	int keys;
	OBJECTS *hit;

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
	hit = Drop(me);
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
	OBJECTS *ob;
	int i;

	if ((keys & (K_SHOT | K_BOMB)) || me->ob_rounds <= 0 || me->ob_athome) {
		return keys;
	}
	for (i = 0; i < num_planes; ++i) {
		if (Hostile(planes[i], me) && InLine(me, planes[i])) {
			return keys | K_SHOT;
		}
	}
	// And any enemy building a round would reach, whatever the plane is
	// about: lining up on one, breaking off another, turning back from a
	// wall, dodging. Not an oil tank, whose blast would reach the plane.
	for (ob = objtop; ob != NULL; ob = ob->ob_next) {
		if (EnemyTarget(ob, me) && !Explosive(ob) &&
		    abs(ob->ob_x - me->ob_x) < AP_GUN_REACH && InLine(me, ob)) {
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
		turning = 0;
		return 0;
	}

	// A turn back from a wall, flown to the end: until the plane is heading
	// away from it, within a step of level.
	if (turning != 0) {
		int a = me->ob_angle;

		if (turning < 0 ? a <= 1 || a >= ANGLES - 1
		                : a >= ANGLES / 2 - 1 && a <= ANGLES / 2 + 1) {
			turning = 0;
		} else {
			return Opportunist(me, TurnBack(me, turning));
		}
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
		sweep = SetOut(me);
		if (!Topped(me)) {
			lp_autoplay_mode = "rearm";
			return 0;
		}
	} else if (WallClose(me) && !(goal != NULL && Standing(goal, me) &&
	                              Cornered(goal) && !breaking)) {
		// (A pass on a building in the corner flies close to the wall on
		// purpose, and turns back from it itself.)
		return Opportunist(me, TurnBack(me, me->ob_dx < 0 ? -1 : 1));
	} else if (going_home || NeedHome(me) || TopUp(me)) {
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
	// with the targets.
	t = Goal(me, tic);
	if (t == NULL) {
		// Only oil tanks left, and no bombs: home for more. (With
		// nothing left at all, the level is won and this is not reached.)
		going_home = true;
		return Opportunist(me, Homeward(me));
	}

	// Bombs while there are any to spare and no enemy is near (a bomb is
	// one target, and quicker than passes with the guns; but the level
	// flight after a drop is an easy shot), the guns otherwise, instead of
	// circling or a trip home for more. Oil tanks are only ever bombed, and
	// a bomb is kept back for each; the target with no room over it is only
	// ever strafed.
	if (Explosive(t) ||
	    (me->ob_bombs > TanksLeft(me) &&
	     t->ob_y + AP_BOMB_HEIGHT / 2 <= AP_CEILING &&
	     !EnemyUp(me, AP_SAFE_DROP))) {
		return Opportunist(me, BombRun(me, t, tic));
	}
	return Opportunist(me, StrafeRun(me, t, tic));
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
		diving = false;
		turning = 0;
		sweep = -1;
	}
	last_tic = tic;

	lp_autoplay_avoid = "";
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
