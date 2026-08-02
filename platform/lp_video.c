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
// Casio Loopy video + input backend for Sopwith.
//
// Replaces src/sdl/video.c and src/sdl/controller.c.
//
// The game draws 4-colour (CGA) pixels into an 8-bit software framebuffer
// held in main RAM; once per displayed frame we blit that buffer into the
// VDP's 8bpp bitmap layer. Drawing into RAM rather than straight into VRAM
// matters because Sopwith's renderer is XOR-based: it reads back every pixel
// it touches, and read-modify-write over the cart/VDP bus is far slower than
// against RAM.
//

#include <string.h>

#include "loopy.h"

#include "sw.h"
#include "swinit.h"
#include "swmain.h"
#include "video.h"

#include "lp_platform.h"

#ifdef LP_SHOW_FPS
#include <stdio.h>

#include "swtext.h"
#include "timer.h"
#endif

// The bitmap layer's row stride is BM_WIDTH+1; we use a 256-wide layer so the
// framebuffer maps 1:1 onto VRAM and the blit is a single linear copy.
#define LOOPY_SCR_W 256
#define LOOPY_SCR_H 224

// Sopwith renders SCR_WDTH x SCR_HGHT (256x200); centre it vertically.
#define PRESENT_Y ((LOOPY_SCR_H - SCR_HGHT) / 2)

static uint8_t framebuffer[SCR_HGHT * SCR_WDTH];

bool vid_fullscreen = false;

// --------------------------------------------------------------------------
// Palettes
//
// Ported from the SDL backend's table. Sopwith only ever uses colours 0-3,
// so each palette is four entries; values are the 8-bit RGB from the original
// table reduced to the Loopy's RGB555.
// --------------------------------------------------------------------------

#define C(r, g, b) RGB555((r) >> 3, (g) >> 3, (b) >> 3)

struct palette {
	const char *name;
	uint16_t color[4];
};

static const struct palette video_palettes[] = {
    {"CGA 1", {C(0, 0, 0), C(0, 255, 255), C(255, 0, 255), C(255, 255, 255)}},
    {"CGA 2", {C(0, 0, 0), C(0, 255, 0), C(255, 0, 0), C(255, 255, 0)}},
    {"CGA 3", {C(0, 0, 0), C(0, 255, 255), C(255, 0, 0), C(255, 255, 255)}},
    {"Mono Amber",
     {C(0, 0, 0), C(255, 170, 16), C(242, 125, 0), C(255, 226, 52)}},
    {"Mono Green",
     {C(0, 0, 0), C(12, 238, 56), C(8, 202, 48), C(49, 253, 90)}},
    {"Mono Grey",
     {C(0, 0, 0), C(222, 222, 210), C(182, 186, 182), C(255, 255, 255)}},
    {"Tosh LCD 1",
     {C(213, 226, 138), C(150, 160, 150), C(120, 120, 160), C(0, 20, 200)}},
    {"Tosh LCD 2",
     {C(0, 20, 200), C(120, 120, 160), C(150, 160, 150), C(213, 226, 138)}},
    {"Tosh LCD 3",
     {C(0x72, 0x88, 0x79), C(0x4b, 0x6e, 0x75), C(0x42, 0x5a, 0x75),
      C(0x27, 0x46, 0x6d)}},
    {"IBM LCD",
     {C(0x6b, 0x85, 0x88), C(0x56, 0x6b, 0x6e), C(0x42, 0x52, 0x54),
      C(0x2e, 0x39, 0x3b)}},
    {"Tandy LCD",
     {C(0x48, 0xad, 0x68), C(0x36, 0x8c, 0x61), C(0x24, 0x6c, 0x5a),
      C(0x13, 0x4a, 0x54)}},
    {"Gas Plasma",
     {C(0x7d, 0x1b, 0x02), C(0xd3, 0x41, 0x00), C(0xa8, 0x2e, 0x01),
      C(0xfe, 0x54, 0x00)}},
    {"Atari",
     {C(0x00, 0x00, 0x00), C(0x00, 0x77, 0xff), C(0xff, 0x00, 0x00),
      C(0xff, 0xff, 0xff)}},
    {"Muted",
     {C(0x00, 0x00, 0x00), C(0x78, 0xc3, 0xd6), C(0xc5, 0x51, 0xc5),
      C(0xc7, 0xc7, 0xc7)}},
};

#define NUM_PALETTES ((int) arrlen(video_palettes))

// --------------------------------------------------------------------------
// Input
// --------------------------------------------------------------------------

// The Loopy has no keyboard, so the keyboard bindings are unused; they are
// still referenced by the options code, so provide the array.
int keybindings[NUM_KEYS];

// Pitch is on the horizontal d-pad and the throttle on the shoulder buttons.
//
// A binding of 0 means the action has no button and can never be triggered.
// Missiles and starbursts are not offered on the Loopy at all -- see the
// conf_missiles note in swconf.c, which keeps the underlying feature switched
// off -- and there is no sound to toggle (see lp_sound.c).
int controller_bindings[NUM_KEYS] = {
    0,                  // KEY_UNKNOWN
    GAMEPAD_BTN_LEFT,   // KEY_PULLUP
    GAMEPAD_BTN_RIGHT,  // KEY_PULLDOWN
    GAMEPAD_BTN_C,      // KEY_FLIP
    GAMEPAD_BTN_B,      // KEY_BOMB
    GAMEPAD_BTN_A,      // KEY_FIRE
    GAMEPAD_BTN_D,      // KEY_HOME
    0,                  // KEY_MISSILE (unmapped)
    0,                  // KEY_STARBURST (unmapped)
    GAMEPAD_BTN_RTRIG,  // KEY_ACCEL
    GAMEPAD_BTN_LTRIG,  // KEY_DECEL
    0,                  // KEY_SOUND (unmapped)
};

static uint32_t buttons_held;
static uint32_t buttons_pressed; // edge-triggered, consumed by menu code
static int ctrlbreak;

// Poll the pad and fold the result into keysdown[]. Called once per frame
// from Vid_Update, and also from Vid_GetKey so that menus (which do not
// render through Vid_Update every iteration) still see fresh input.
static void PollInput(void)
{
	uint32_t now = READ_GAMEPAD1;
	uint32_t pressed = now & ~buttons_held;
	int i;

	buttons_pressed |= pressed;
	buttons_held = now;

	for (i = 1; i < NUM_KEYS; ++i) {
		int mask = controller_bindings[i];

		if (mask == 0) {
			continue;
		}
		if (now & mask) {
			keysdown[i] |= KEYDOWN_GAMEPAD;
		} else {
			keysdown[i] &= ~KEYDOWN_GAMEPAD;
		}
		if (pressed & mask) {
			keysdown[i] |= KEYDOWN_WAS_PRESSED;
		}
	}
}

// --------------------------------------------------------------------------
// Temporary FPS counter
//
// Counts presented frames. swdisp() ends with exactly one Vid_Update() per
// game tic, so this is the achieved tic rate.
//
// In a normal build, read it as "is the hardware keeping up", not "how fast
// can it go": Sopwith paces itself to FPS (10) tics per second, so 10.0 is the
// target and the ceiling. Anything below means a frame's work is overrunning
// its 100ms slot.
//
// `make UNCAPPED=1` removes that pacing so the figure becomes the rate the
// hardware actually sustains. Even then it is bounded at the 60Hz field rate,
// because Vid_Update() waits for vblank once per frame -- and it has to, since
// that vblank wait is also what advances the clock this counter measures
// against. So a reading of 60.0 means "at least 6x the target, vsync-bound",
// not a measured ceiling.
//
// Built only with `make SHOWFPS=1` or `make UNCAPPED=1`.
// --------------------------------------------------------------------------

#ifdef LP_SHOW_FPS

static int fps_x10;      // last computed rate, in tenths
static int fps_frames;   // frames since the last sample
static int fps_last_ms;

static void FpsCount(void)
{
	int now = Timer_GetMS();
	int elapsed = now - fps_last_ms;

	++fps_frames;

	// Sample about once a second. Using the measured interval rather than
	// assuming exactly 1000ms keeps the figure honest when the field
	// counter is coarse.
	if (elapsed >= 1000) {
		fps_x10 = fps_frames * 10000 / elapsed;
		fps_frames = 0;
		fps_last_ms = now;
	}
}

static void FpsDraw(void)
{
	char buf[16];
	int x, y;

	// Drawn from inside Vid_Update, so it lands after everything the game
	// drew this frame and cannot be overwritten. Save and restore the text
	// cursor: callers do not expect presenting a frame to move it.
	GetCursorPosition(&x, &y);

	// Row 1, because swdisp() puts notifications on row 0.
	swcolor(3);
	swposcur(0, 1);
	snprintf(buf, sizeof(buf), "%d.%d fps", fps_x10 / 10, fps_x10 % 10);
	swputs(buf);

	swposcur(x, y);
}

#endif /* LP_SHOW_FPS */

// --------------------------------------------------------------------------
// Presentation
// --------------------------------------------------------------------------

static void SetPalette(int palette)
{
	int i;

	if (palette < 0 || palette >= NUM_PALETTES) {
		palette = 0;
	}
	for (i = 0; i < 4; ++i) {
		VDP.PALETTE[i] = video_palettes[palette].color[i];
	}
}

void Vid_SetVideoPalette(int palette)
{
	SetPalette(palette);
}

const char *Vid_GetVideoPaletteName(int palette)
{
	if (palette < 0 || palette >= NUM_PALETTES) {
		return "";
	}
	return video_palettes[palette].name;
}

int Vid_GetNumVideoPalettes(void)
{
	return NUM_PALETTES;
}

void Vid_Init(void)
{
	vid_vram = framebuffer;
	vid_pitch = SCR_WDTH;
	memset(framebuffer, 0, sizeof(framebuffer));

	// Blank the display while we reprogram it.
	VDP.SCREENPRIO = 0;
	VDP.BACKDROP_A = 0;
	VDP.BACKDROP_B = 0;

	SetPalette(conf_video_palette);

	VDP.BLEND = BLEND_MATH;
	VDP.BM_SCROLLX[0] = 0;
	VDP.BM_SCROLLY[0] = 0;
	VDP.BM_SCREENX[0] = 0;
	VDP.BM_SCREENY[0] = PRESENT_Y;
	VDP.BM_WIDTH[0] = LOOPY_SCR_W - 1;
	VDP.BM_HEIGHT[0] = SCR_HGHT - 1;
	VDP.BM_CTRL = BM_MODE_8BPP_SHARED;
	VDP.BM_SUBPAL = BM_SUBPAL(0, 0, 0, 0);
	VDP.BM_COL_LATCH[0] = 0;
	VDP.SCREENPRIO = BLEND_MATH_ADD | SCREEN_A_ENABLE | PRIORITY_BM_A |
	                 PRIORITY_BG0_A | PRIORITY_OBJ0_A;
	VDP.LAYER_CTRL = LAYER_SCREEN(LAYER_SCREEN_A, LAYER_SCREEN_A,
	                              LAYER_SCREEN_A, LAYER_SCREEN_A) |
	                 LAYER_ENABLE_BM0;

	// Scan the gamepad every vblank.
	bios_vdpMode(CONTROL_MODE_GAMEPAD, VIDEO_HEIGHT_224P);
}

void Vid_Reset(void)
{
	// Nothing to do: the display mode never changes.
}

void Vid_Update(void)
{
	const uint32_t *src = (const uint32_t *) framebuffer;
	volatile uint32_t *dst =
	    (volatile uint32_t *) &VDP.BITMAP_VRAM_8BIT[0];
	int n = (int) (sizeof(framebuffer) / (4 * 8));

	bios_vsync();
	Timer_CountFrame();
	PollInput();

#ifdef LP_SHOW_FPS
	FpsCount();
	FpsDraw();
#endif

	// 8-way unrolled longword copy: the framebuffer is 51200 bytes, which
	// divides evenly by 32, so no tail loop is needed.
	while (n--) {
		dst[0] = src[0];
		dst[1] = src[1];
		dst[2] = src[2];
		dst[3] = src[3];
		dst[4] = src[4];
		dst[5] = src[5];
		dst[6] = src[6];
		dst[7] = src[7];
		dst += 8;
		src += 8;
	}
}

bool Vid_GetCtrlBreak(void)
{
	bool result = ctrlbreak > 0;

	ctrlbreak = 0;
	return result;
}

// --------------------------------------------------------------------------
// Keyboard emulation
//
// There is no keyboard. Vid_GetKey/Vid_GetChar exist so the shared menu and
// high-score code can compile and run; menus are driven through
// Vid_ControllerMenuKey instead.
// --------------------------------------------------------------------------

int Vid_GetKey(void)
{
	PollInput();
	return 0;
}

int Vid_GetChar(void)
{
	PollInput();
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

// --------------------------------------------------------------------------
// Controller menu navigation
// --------------------------------------------------------------------------

bool Vid_HaveController(void)
{
	return true;
}

const char *Vid_ControllerButtonName(enum gamekey key)
{
	switch (controller_bindings[key]) {
	case GAMEPAD_BTN_A:
		return "A";
	case GAMEPAD_BTN_B:
		return "B";
	case GAMEPAD_BTN_C:
		return "C";
	case GAMEPAD_BTN_D:
		return "D";
	case GAMEPAD_BTN_LTRIG:
		return "L";
	case GAMEPAD_BTN_RTRIG:
		return "R";
	case GAMEPAD_BTN_UP:
		return "Up";
	case GAMEPAD_BTN_DOWN:
		return "Down";
	case GAMEPAD_BTN_LEFT:
		return "Left";
	case GAMEPAD_BTN_RIGHT:
		return "Right";
	case GAMEPAD_BTN_START:
		return "Start";
	default:
		return "";
	}
}

enum menukey Vid_ControllerMenuKey(void)
{
	uint32_t pressed;

	// Menus poll this in a tight loop, so pace it to the display and pick
	// up fresh pad state each time round.
	bios_vsync();
	Timer_CountFrame();
	PollInput();

	pressed = buttons_pressed;
	buttons_pressed = 0;

	// Menu input must not carry over into the game. A and B select and go
	// back here, but are also Fire gun and Drop bomb, and the "was
	// pressed" flag set for them would otherwise survive until the first
	// game tic and fire on spawn.
	memset(keysdown, 0, sizeof(keysdown[0]) * NUM_KEYS);

	if (pressed & (GAMEPAD_BTN_A | GAMEPAD_BTN_START)) {
		return MENUKEY_START;
	}
	if (pressed & GAMEPAD_BTN_B) {
		return MENUKEY_BACK;
	}
	if (pressed & GAMEPAD_BTN_UP) {
		return MENUKEY_UP;
	}
	if (pressed & GAMEPAD_BTN_DOWN) {
		return MENUKEY_DOWN;
	}
	if (pressed & GAMEPAD_BTN_C) {
		return MENUKEY_C;
	}
	if (pressed & GAMEPAD_BTN_D) {
		return MENUKEY_D;
	}
	return MENUKEY_NONE;
}

// --------------------------------------------------------------------------
// Touch controls: not applicable, but referenced by the shared code.
// --------------------------------------------------------------------------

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

char *Vid_GetPrefPath(void)
{
	return NULL;
}
