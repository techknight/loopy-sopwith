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
// The host harness: the game (src/) and the autoplay pilot
// (platform/lp_autoplay.c) built natively, with every Loopy backend stubbed
// out and the clock virtual, so a level plays in a moment. It plays what the
// autoplay ROM plays and says how it went. See Makefile.host.
//
//   sopwithhost verify              the ROM's run must win its level, twice
//                                   over (the ROM plays it on a loop)
//   sopwithhost solve OUT_H         find a run that wins the level, losing a
//                                   plane only where nothing else will do,
//                                   and write it (lp_autoplay_run.h)
//   sopwithhost sweep [runs [seed]] the pilot alone against other runs, each
//                                   from its own explosion seed and takeoff
//   -v                              every target, crash and landing, by tic
//   -l                              the log the cartridge writes to its
//                                   serial port, to compare with LoopyMSE's
//   -r FILE                         the run in FILE (a solver's output, or
//                                   obj/solve_best.h) for the one built in
//   -m TICS                         solve: the run must win inside TICS
//                                   (default SOLVE_TICS, 25 minutes)
//   -t N[:M]                        every tic's plane and buttons, to tic N
//
// Exits 0 when every run won (solve: when it found one).
//

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include "pcsound.h"
#include "sw.h"
#include "swinit.h"
#include "swmain.h"
#include "timer.h"
#include "video.h"

#include "lp_autoplay.h"
#include "lp_print.h"
#include "lp_save.h"
#include "lp_sound.h"

// The game frees nothing on its way out, by design; the leak report would
// only bury the sanitisers' real findings.
const char *__asan_default_options(void);
const char *__asan_default_options(void)
{
	return "detect_leaks=0";
}

// A level that has not ended by now (an hour of play) is stuck.
#define MAX_TICS 36000

static int now_ms;
static bool verbose;
static bool compact; // -l: the cartridge's serial log (lp_autoplay.c, Log)
// -t N[:M]: every tic's plane and buttons, up to tic N (from tic M).
static int trace_from, trace_to;
static int runs_left, runs_total, wins;
static unsigned int seed;
// verify and solve: the ROM's own seed every time round.
static bool fixed_seed;
static int first_tics = -1, first_score;

// What the run in progress has done so far.
static bool playing;
static int last_left, last_crashes, worst_tics;
static bool last_home;
static int last_state;
static bool enemy_down[MAX_PLANES];
static int kills, total_kills;

// Planes lost, over all runs, by what was nearest when it happened.
static const char *types[] = {
    "ground", "plane", "bomb", "shot", "target", "explosion", "smoke",
    "flock", "bird", "ox", "missile", "starburst", "balloon", "powerup"};
static int deaths[POWERUP + 1];

// The same, by what the pilot was doing.
#define MAX_MODES 16
static const char *modes[MAX_MODES];
static int mode_deaths[MAX_MODES][POWERUP + 1];

static void Tally(int cause, const char *mode)
{
	int m;

	for (m = 0; m < MAX_MODES && modes[m] != NULL; ++m) {
		if (!strcmp(modes[m], mode)) {
			break;
		}
	}
	if (m == MAX_MODES) {
		return;
	}
	modes[m] = mode;
	++mode_deaths[m][cause];
}

// ---------------------------------------------------------------------------
// The solver
//
// The pilot alone loses the level: a plane every few minutes. But the game is
// deterministic, so the run only has to be found once. The solver plays the
// pilot with checkpoints -- a fork() every SOLVE_STEP tics, the child playing
// on while the parent waits, so a checkpoint is the whole game, exactly --
// and a plane lost is a dead end: its checkpoint tries the stretch again with
// the pilot's flaps nudged at random for SOLVE_SPAN tics (on the runway, an
// earlier takeoff), and after SOLVE_TRIES failures gives up in turn, so one
// before it tries again (now and then one further back: see Checkpoint). A
// loss is let through only after SOLVE_LOSS_AFTER failures, SOLVE_LOSSES in
// all. The first run to win the level writes its nudges out as the run.
// ---------------------------------------------------------------------------

#define SOLVE_STEP   30
#define SOLVE_SPAN   30
#define SOLVE_TRIES  10
#define SOLVE_BUDGET 400000 // checkpoints tried in all, before giving up
// A run is a dead end too if it goes this long without bringing a target
// down (it survives, but has stopped getting anywhere), or past this many
// tics in all: 25 minutes of play is long enough for one level.
#define SOLVE_STALL  2400
#define SOLVE_TICS   15000
// Planes the run may lose: the game still counts the level won with fewer
// than four lost. A loss is a dead end while trying again can avoid it; only
// after SOLVE_LOSS_AFTER failed tries at a checkpoint does the next try let
// it happen (and the ones after that try again without).
#define SOLVE_LOSSES     3
#define SOLVE_LOSS_AFTER 8
// An early takeoff (to be away before an enemy comes strafing the runway) is
// tried only with this much fuel aboard: one with less soon has to come back,
// and a run that keeps going home is not how the level is played.
#define SOLVE_TAKEOFF_FUEL 6000
// Exit statuses in the search: 0 found, 3 out of budget or broken, and
// SOLVE_FAIL + n a dead end that n checkpoints back should try again.
#define SOLVE_FAIL 10

static bool solving;
static const char *solve_out;
static int solve_tics = SOLVE_TICS; // -m: the run must win inside this
static int solve_landings = 1000;   // -L: ... landing no more than this
static int solve_stall = SOLVE_STALL; // -S: ... nor going this long without
                                      // bringing a target down
static int solve_losses = SOLVE_LOSSES; // -X: ... nor losing more planes
static int landings;
static bool was_home = true;
static int noise_from, noise_until;
static uint32_t noise;
static int last_checkpoint = -1;
static bool accept_loss; // this stretch may lose a plane
static bool losing;      // ... and is losing one

// The nudges made on the way to here: tic and packed buttons.
#define MAX_NUDGES 20000
static uint16_t nudge_tic[MAX_NUDGES];
static uint8_t nudge_keys[MAX_NUDGES];
static int nudges;

// Shared by every process of the search: tries so far, furthest tic and
// fewest targets left reached.
static int *shared;

static uint32_t Rand(void)
{
	noise ^= noise << 13;
	noise ^= noise >> 17;
	noise ^= noise << 5;
	return noise;
}

// Each tic's buttons: inside a stretch being tried again, the flaps nudged
// at random now and then (not while holding level after a drop: a pitch
// change then meets the bomb), and on the runway, now and then, a takeoff
// before the pilot would have gone (to be away before an enemy comes
// strafing; see SOLVE_TAKEOFF_FUEL).
static int SolveHook(int tic, int keys)
{
	OBJECTS *me = consoleplayer;
	int was = keys;

	if (tic >= noise_from && tic < noise_until && me->ob_athome &&
	    me->ob_state == FLYING && me->ob_life >= SOLVE_TAKEOFF_FUEL &&
	    Rand() % 8 == 0) {
		keys |= K_ACCEL;
	} else if (tic >= noise_from && tic < noise_until && !me->ob_athome &&
	           strcmp(lp_autoplay_mode, "hold") != 0 && Rand() % 3 == 0) {
		keys &= ~(K_FLAPU | K_FLAPD | K_FLIP);
		switch (Rand() % 3) {
		case 0:
			keys |= K_FLAPU;
			break;
		case 1:
			keys |= K_FLAPD;
			break;
		default:
			break;
		}
	}
	if (keys != was && nudges < MAX_NUDGES) {
		nudge_tic[nudges] = (uint16_t) tic;
		nudge_keys[nudges] = (uint8_t) LP_AutoplayPack(keys);
		++nudges;
	}
	return keys;
}

// At a checkpoint: play on in a child; if it fails, again with nudges; once,
// after SOLVE_LOSS_AFTER failures, letting a plane be lost; and after
// SOLVE_TRIES, fail too.
static void Checkpoint(int tic)
{
	int t, status;

	for (t = 0; t < SOLVE_TRIES; ++t) {
		pid_t pid;

		if (__atomic_add_fetch(&shared[0], 1, __ATOMIC_SEQ_CST) >
		    SOLVE_BUDGET) {
			_exit(3);
		}
		if (shared[0] % 2000 == 0) {
			fprintf(stderr, "  %d tries; furthest tic %d, fewest targets "
			                "left %d\n",
			        shared[0], shared[1], shared[2]);
		}
		fflush(stdout);
		pid = fork();
		if (pid < 0) {
			perror("fork");
			_exit(3);
		}
		if (pid == 0) {
			accept_loss = t == SOLVE_LOSS_AFTER;
			if (t > 0 && t != SOLVE_LOSS_AFTER) {
				noise_from = tic;
				noise_until = tic + SOLVE_SPAN;
				noise = 0x9E3779B9u ^ ((uint32_t) tic * 2654435761u) ^
				        ((uint32_t) t * 40503u);
				if (noise == 0) {
					noise = 1;
				}
			}
			return;
		}
		if (waitpid(pid, &status, 0) < 0 || !WIFEXITED(status)) {
			_exit(3);
		}
		status = WEXITSTATUS(status);
		if (status == 0 || status == 3) {
			_exit(status);
		}
		// A child giving up further back than here: pass it on.
		if (status > SOLVE_FAIL + 1) {
			_exit(status - 1);
		}
	}
	// Out of tries: usually the checkpoint before this one tries again,
	// but now and then one further back. Strictly one at a time, a bad
	// choice made a few checkpoints ago would take the product of their
	// tries to undo.
	_exit(SOLVE_FAIL + 1 +
	      ((uint32_t) shared[0] * 2654435761u >> 28 == 0
	           ? (int) ((uint32_t) shared[0] % 12)
	           : 0));
}

static void WriteRun(const char *path, const char *what)
{
	FILE *f = fopen(path, "w");
	int i;

	if (f == NULL) {
		perror(path);
		_exit(3);
	}
	fprintf(f, "// GENERATED by sopwithhost solve (host/host.c); do not "
	           "edit.\n");
	fprintf(f, "// The autoplay run (platform/lp_autoplay.c): the tics where "
	           "its buttons\n// differ from the pilot's, and what they are "
	           "(LP_AutoplayPack). %s\n// in %d tics, from explosion seed %u, "
	           "with %d plane%s lost.\n\n",
	        what, countmove, lp_autoplay_seed, consoleplayer->ob_crashcnt,
	        consoleplayer->ob_crashcnt == 1 ? "" : "s");
	fprintf(f, "#include <stdint.h>\n\n");
	fprintf(f, "static const uint16_t lp_autoplay_run[][2] = {\n");
	for (i = 0; i < nudges; ++i) {
		fprintf(f, "\t{ %u, 0x%02X },\n", nudge_tic[i], nudge_keys[i]);
	}
	fprintf(f, "\t{ 0xFFFF, 0 },\n};\n");
	fclose(f);
}

// Each tic of a run being solved: a plane lost is a dead end, a level won
// is the answer.
static void SolveWatch(OBJECTS *me, int left)
{
	static int left_before = -1, progress_tic;

	if (me->ob_endsts == WINNER) {
		WriteRun(solve_out, "It wins the level");
		printf("solved: won in %d tics, %d planes lost, with %d nudges, "
		       "written to %s\n",
		       countmove, me->ob_crashcnt, nudges, solve_out);
		fflush(stdout);
		_exit(0);
	}
	if (left != left_before) {
		left_before = left;
		progress_tic = countmove;
	}
	// A plane back on the runway that is not the next one after a loss has
	// landed: -L allows only so many.
	if (me->ob_athome && !was_home && !losing && ++landings > solve_landings) {
		_exit(SOLVE_FAIL + 1);
	}
	was_home = me->ob_athome;
	if (me->ob_state == FALLING || me->ob_state == CRASHED) {
		if (!losing) {
			if (!accept_loss || me->ob_crashcnt >= solve_losses) {
				_exit(SOLVE_FAIL + 1);
			}
			losing = true;
		}
	} else if (losing && me->ob_athome) {
		losing = false; // the next plane is on the runway
	}
	if (me->ob_endsts == LOSER || countmove > solve_tics ||
	    countmove - progress_tic > solve_stall) {
		_exit(SOLVE_FAIL + 1);
	}
	if (countmove > shared[1]) {
		shared[1] = countmove;
	}
	// The furthest any run has got, kept for a look at where the search is
	// stuck: sopwithhost -r obj/solve_best.h -v verify.
	if (left < shared[2]) {
		shared[2] = left;
		WriteRun("obj/solve_best.h", "The furthest so far");
	}
}

// -r FILE: a run read from a file written by the solver (the run itself, or
// obj/solve_best.h), in place of the one built in.
static int ReplayHook(int tic, int keys)
{
	static int cursor;

	if (cursor > 0 && nudge_tic[cursor - 1] >= tic) {
		cursor = 0;
	}
	while (cursor < nudges && nudge_tic[cursor] < tic) {
		++cursor;
	}
	if (cursor < nudges && nudge_tic[cursor] == tic) {
		return LP_AutoplayUnpack(nudge_keys[cursor]);
	}
	return keys;
}

static void LoadRun(const char *path)
{
	FILE *f = fopen(path, "r");
	char line[128];
	unsigned t, k;

	if (f == NULL) {
		perror(path);
		exit(2);
	}
	while (fgets(line, sizeof(line), f) != NULL) {
		if (sscanf(line, " { %u, 0x%x }", &t, &k) == 2 && t != 0xFFFF &&
		    nudges < MAX_NUDGES) {
			nudge_tic[nudges] = (uint16_t) t;
			nudge_keys[nudges] = (uint8_t) k;
			++nudges;
		}
	}
	fclose(f);
	lp_autoplay_use_run = false;
	lp_autoplay_hook = ReplayHook;
}

// ---------------------------------------------------------------------------
// The run
// ---------------------------------------------------------------------------

static int TargetsLeft(void)
{
	int f, n = 0;

	for (f = FACTION_PLAYER1; f < NUM_FACTIONS; ++f) {
		if (consoleplayer == NULL || f != (int) consoleplayer->ob_faction) {
			n += numtarg[f];
		}
	}
	return n;
}

// Called once a tic, after the pilot: note what changed.
static void Watch(void)
{
	OBJECTS *me = consoleplayer;
	int left;

	if (playmode != PLAYMODE_COMPUTER || me == NULL) {
		return;
	}
	if (latest_player_time[player] == 0) {
		playing = true;
		last_left = TargetsLeft();
		last_crashes = 0;
		last_home = true;
	}
	if (!playing) {
		return;
	}

	// Enemy planes going down (to anything).
	{
		int i;

		for (i = 0; i < num_planes && i < MAX_PLANES; ++i) {
			OBJECTS *pl = planes[i];
			bool down = pl->ob_state == FALLING || pl->ob_state == CRASHED;

			if (pl != me && down && !enemy_down[i]) {
				++kills;
			}
			enemy_down[i] = down;
		}
	}

	left = TargetsLeft();
	if (trace_to > 0 && countmove >= trace_from && countmove < trace_to) {
		static const char *names[NUM_KEYS] = {
		    "", "U", "D", "F", "B", "S", "H", "", "", "+", "-", ""};
		char k[16] = "";
		int i;

		for (i = 0; i < NUM_KEYS; ++i) {
			if (keysdown[i]) {
				strcat(k, names[i]);
			}
		}
		OBJECTS *en = NULL;
		int d, bestd = 1 << 30;

		for (i = 0; i < num_planes; ++i) {
			d = abs(planes[i]->ob_x - me->ob_x);
			if (planes[i] != me && planes[i]->ob_state < FINISHED &&
			    d < bestd) {
				bestd = d;
				en = planes[i];
			}
		}
		printf("    %5d x %4d y %3d gnd %3d ang %2d spd %d acc %d or %d "
		       "st %d home %d keys %-5s %-11s goal %4d avoid %-6s",
		       countmove, me->ob_x, me->ob_y, (int) ground[me->ob_x + 8],
		       me->ob_angle, me->ob_speed, me->ob_accel, me->ob_orient,
		       me->ob_state, me->ob_athome, k, lp_autoplay_mode,
		       lp_autoplay_goal_x,
		       lp_autoplay_avoid[0] ? lp_autoplay_avoid : "-");
		if (en != NULL) {
			printf(" | enemy x %4d y %3d ang %2d or %d st %d%s", en->ob_x,
			       en->ob_y, en->ob_angle, en->ob_orient, en->ob_state,
			       en->ob_firing ? " FIRE" : "");
		}
		printf("\n");
	}
	if (verbose && left != last_left) {
		printf("  tic %5d  target down, %d left (rounds %d, bombs %d)\n",
		       countmove, left, me->ob_rounds, me->ob_bombs);
	}
	// What the cartridge prints on its serial port (lp_autoplay.c, Log).
	if (compact && left != last_left) {
		printf("T%d %d\n", countmove, left);
	}
	if (compact && me->ob_endsts == PLAYING &&
	    me->ob_crashcnt != last_crashes) {
		printf("L%d\n", countmove);
	}
	last_left = left;

	// The moment the plane goes down, what was near it: the nearest thing
	// that kills (not its own explosion's fragments), or the ground.
	if (me->ob_endsts == PLAYING &&
	    (me->ob_state == FALLING || me->ob_state == CRASHED) &&
	    last_state != FALLING && last_state != CRASHED) {
		OBJECTS *ob, *culprit = NULL;
		int d, bestd = 1 << 30, cause;

		for (ob = objtop; ob != NULL; ob = ob->ob_next) {
			if (ob == me || ob->ob_type > POWERUP ||
			    ob->ob_type == SMOKE ||
			    (ob->ob_type == EXPLOSION && ob->ob_owner == me)) {
				continue;
			}
			d = abs(ob->ob_x - me->ob_x) + abs(ob->ob_y - me->ob_y);
			if (d < 40 && d < bestd) {
				bestd = d;
				culprit = ob;
			}
		}
		cause = me->ob_state == CRASHED || culprit == NULL
		            ? GROUND
		            : (int) culprit->ob_type;
		++deaths[cause];
		Tally(cause, lp_autoplay_mode);
		if (verbose) {
			printf("  tic %5d  DOWN (%s) at x %d y %d alt %d ang %d "
			       "or %d spd %d fuel %d, %s: %s%s\n",
			       countmove,
			       me->ob_state == FALLING ? "hit" : "crashed",
			       me->ob_x, me->ob_y,
			       me->ob_y - (int) ground[me->ob_x + 8],
			       me->ob_angle, me->ob_orient, me->ob_speed,
			       me->ob_life, lp_autoplay_mode,
			       types[cause],
			       culprit != NULL && culprit->ob_type == BOMB &&
			               culprit->ob_owner == me
			           ? " (its own)"
			           : "");
			if (culprit != NULL && culprit->ob_type == EXPLOSION &&
			    culprit->ob_owner != NULL) {
				printf("             from a %s (orient %d) at %+d,%+d, "
				       "fragment moving %+d,%+d\n",
				       types[culprit->ob_owner->ob_type],
				       culprit->ob_owner->ob_orient,
				       culprit->ob_owner->ob_x - me->ob_x,
				       culprit->ob_owner->ob_y - me->ob_y,
				       culprit->ob_dx, culprit->ob_dy);
			}
		}
	}
	last_state = me->ob_state;

	if (me->ob_endsts == PLAYING && me->ob_crashcnt != last_crashes) {
		if (verbose) {
			printf("  tic %5d  plane lost at x %d (%d lost)\n",
			       countmove, me->ob_x, me->ob_crashcnt);
		}
		last_crashes = me->ob_crashcnt;
	}
	if (verbose && me->ob_athome != last_home && me->ob_endsts == PLAYING) {
		printf("  tic %5d  %s (fuel %d, rounds %d, bombs %d)\n", countmove,
		       me->ob_athome ? "on the runway" : "takes off",
		       me->ob_life, me->ob_rounds, me->ob_bombs);
	}
	last_home = me->ob_athome;

	if (solving) {
		SolveWatch(me, left);
	}

	if (countmove > MAX_TICS) {
		printf("seed %5u  STUCK after %d tics, %d targets left\n", seed,
		       countmove, left);
		exit(1);
	}
}

static void NextRun(void)
{
	--runs_left;
	if (runs_left < 0) {
		int t;

		printf("%d of %d runs won; the longest took %d tics; "
		       "%d enemy planes down\n",
		       wins, runs_total, worst_tics, total_kills);
		printf("planes lost, by what was nearest:");
		for (t = 0; t <= POWERUP; ++t) {
			if (deaths[t]) {
				printf(" %s %d", types[t], deaths[t]);
			}
		}
		printf("\n");
		if (verbose) {
			int m;

			for (m = 0; m < MAX_MODES && modes[m] != NULL; ++m) {
				printf("  while %-11s", modes[m]);
				for (t = 0; t <= POWERUP; ++t) {
					if (mode_deaths[m][t]) {
						printf(" %s %d", types[t],
						       mode_deaths[m][t]);
					}
				}
				printf("\n");
			}
		}
		exit(wins == runs_total ? 0 : 1);
	}
	lp_autoplay_seed = seed;
	// The ROM's run takes off at once; the others at once to 19 tics late,
	// which sends each into a different first fight.
	lp_autoplay_delay = fixed_seed ? 0 : (int) (seed % 20);
	if (verbose) {
		printf("seed %5u, takeoff delayed %d tics\n", seed,
		       lp_autoplay_delay);
	}
}

// Called on every pass of a menu loop: back on the title after a run, report
// it and set up the next.
static void RunOver(void)
{
	OBJECTS *me = consoleplayer;
	bool won;

	if (!playing || playmode != PLAYMODE_UNSET || me == NULL) {
		return;
	}
	playing = false;

	won = me->ob_endsts == WINNER;
	// The ROM's run must also be the same each time round.
	if (fixed_seed && first_tics >= 0 &&
	    (countmove != first_tics || me->ob_score.score != first_score)) {
		printf("seed %5u  played differently the second time: %d tics, "
		       "score %d (first: %d tics, score %d)\n",
		       seed, countmove, me->ob_score.score, first_tics,
		       first_score);
		won = false;
	}
	first_tics = countmove;
	first_score = me->ob_score.score;
	wins += won;
	if (countmove > worst_tics) {
		worst_tics = countmove;
	}
	printf("seed %5u  %s in %5d tics (%d:%02d), %d planes lost, "
	       "%d shot down, %d targets left, score %d\n",
	       seed, won ? "WON " : "lost", countmove, countmove / 600,
	       countmove / 10 % 60, last_crashes, kills, last_left,
	       me->ob_score.score);
	total_kills += kills;
	kills = 0;
	if (!fixed_seed) {
		++seed;
	}
	NextRun();
}

// ---------------------------------------------------------------------------
// Video, input and timer, stood in for
// ---------------------------------------------------------------------------

int keybindings[NUM_KEYS];
int controller_bindings[NUM_KEYS];
bool vid_fullscreen = false;

static uint8_t framebuffer[SCR_WDTH * SCR_HGHT];

void Vid_Init(void)
{
	vid_vram = framebuffer;
	vid_pitch = SCR_WDTH;
}

void Vid_Reset(void)
{
}

void Vid_Update(void)
{
}

bool Vid_GetCtrlBreak(void)
{
	return false;
}

void Vid_SetVideoPalette(int palette)
{
	(void) palette;
}

const char *Vid_GetVideoPaletteName(int palette)
{
	(void) palette;
	return "";
}

int Vid_GetNumVideoPalettes(void)
{
	return 1;
}

// As on the console: the pilot decides each tic's buttons here. Solving, a
// checkpoint every SOLVE_STEP tics of a level, before the tic's buttons.
int Vid_GetKey(void)
{
	int tic = latest_player_time[player];

	if (solving && playing && playmode == PLAYMODE_COMPUTER &&
	    tic % SOLVE_STEP == 0 && tic != last_checkpoint) {
		last_checkpoint = tic;
		Checkpoint(tic);
	}
	LP_AutoplayTic();
	Watch();
	return 0;
}

int Vid_GetChar(void)
{
	return 0;
}

const char *Vid_KeyName(int key)
{
	(void) key;
	return "";
}

void Vid_StartTextInput(void)
{
}

void Vid_StopTextInput(void)
{
}

char *Vid_GetPrefPath(void)
{
	return NULL;
}

void Vid_DrawTouchControls(void)
{
}

const struct touch_button *Vid_GetTouchButton(int x, int y)
{
	(void) x;
	(void) y;
	return NULL;
}

void Vid_TouchButtonPress(const struct touch_button *b, bool pressed)
{
	(void) b;
	(void) pressed;
}

void Vid_ShowTouchGameControls(void)
{
}

void Vid_ShowTouchKeys(const char *keys)
{
	(void) keys;
}

bool Vid_HaveController(void)
{
	return true;
}

const char *Vid_ControllerButtonName(enum gamekey key)
{
	(void) key;
	return "";
}

// One field passes for each pass of a menu loop, as on the console.
enum menukey Vid_ControllerMenuKey(void)
{
	now_ms += 17;
	memset(keysdown, 0, sizeof(keysdown[0]) * NUM_KEYS);
	RunOver();
	return LP_AutoplayMenuKey();
}

void Timer_Init(void)
{
}

int Timer_GetMS(void)
{
	return now_ms;
}

void Timer_Sleep(int ms)
{
	now_ms += ms > 0 ? ms : 1;
}

// ---------------------------------------------------------------------------
// Sound, save RAM and the printer: none
// ---------------------------------------------------------------------------

bool snd_tinnyfilter = false;

void ErrorExit(char *s, ...)
{
	fprintf(stderr, "ErrorExit: %s\n", s);
	exit(3);
}

void Speaker_Init(void)
{
}

void Speaker_Off(void)
{
}

void Speaker_Output(unsigned short count)
{
	(void) count;
}

void Speaker_SetClass(int cls)
{
	(void) cls;
}

bool LP_SaveRead(uint32_t offset, void *dst, uint16_t len)
{
	(void) offset;
	(void) dst;
	(void) len;
	return false;
}

void LP_SaveWrite(uint32_t offset, const void *src, uint16_t len)
{
	(void) offset;
	(void) src;
	(void) len;
}

int LP_PrintSealType(void)
{
	return -1;
}

int LP_PrintSticker(const uint8_t *slots)
{
	(void) slots;
	return -1;
}

// ---------------------------------------------------------------------------

static void Usage(void)
{
	fprintf(stderr, "usage: sopwithhost [-v] [-t tics] verify\n"
	                "       sopwithhost [-v] [-m tics] [-L landings] "
	                "[-S stall] [-X losses] solve OUT_H\n"
	                "       sopwithhost [-v] [-t tics] sweep [runs [seed]]\n");
	exit(2);
}

int main(int argc, char *argv[])
{
	char *args[] = {"sopwithhost", NULL};
	int i = 1;

	for (; i < argc && argv[i][0] == '-'; ++i) {
		if (!strcmp(argv[i], "-v")) {
			verbose = true;
		} else if (!strcmp(argv[i], "-l")) {
			compact = true;
		} else if (!strcmp(argv[i], "-r") && i + 1 < argc) {
			LoadRun(argv[++i]);
		} else if (!strcmp(argv[i], "-m") && i + 1 < argc) {
			solve_tics = atoi(argv[++i]);
		} else if (!strcmp(argv[i], "-L") && i + 1 < argc) {
			solve_landings = atoi(argv[++i]);
		} else if (!strcmp(argv[i], "-S") && i + 1 < argc) {
			solve_stall = atoi(argv[++i]);
		} else if (!strcmp(argv[i], "-X") && i + 1 < argc) {
			solve_losses = atoi(argv[++i]);
		} else if (!strcmp(argv[i], "-t") && i + 1 < argc) {
			char *colon = strchr(argv[++i], ':');

			trace_to = atoi(argv[i]);
			trace_from = colon != NULL ? atoi(colon + 1) : 0;
		} else {
			Usage();
		}
	}
	if (i >= argc) {
		Usage();
	}
	if (!strcmp(argv[i], "verify")) {
		// Twice: the ROM plays the run on a loop, title to title, and
		// the second time round must be the first again.
		runs_total = 2;
		fixed_seed = true;
		seed = LP_AUTOPLAY_SEED;
	} else if (!strcmp(argv[i], "solve") && i + 1 < argc) {
		solving = true;
		solve_out = argv[i + 1];
		runs_total = 1;
		fixed_seed = true;
		seed = LP_AUTOPLAY_SEED;
		lp_autoplay_use_run = false;
		lp_autoplay_hook = SolveHook;
		shared = mmap(NULL, 3 * sizeof(int), PROT_READ | PROT_WRITE,
		              MAP_SHARED | MAP_ANONYMOUS, -1, 0);
		if (shared == MAP_FAILED) {
			perror("mmap");
			return 3;
		}
		shared[0] = shared[1] = 0;
		shared[2] = 1 << 30;
	} else if (!strcmp(argv[i], "sweep")) {
		runs_total = i + 1 < argc ? atoi(argv[i + 1]) : 50;
		seed = i + 2 < argc ? (unsigned int) atoi(argv[i + 2]) : 1;
		// The pilot alone.
		lp_autoplay_use_run = false;
	} else {
		Usage();
	}
	if (runs_total < 1) {
		Usage();
	}
	runs_left = runs_total;
	NextRun();

	return swmain(1, args);
}
