/*
 * i_input_amiga.c -- Doom 64 for AmigaOS: keyboard and mouse.
 *
 * Replaces src/engine/i_sdlinput.c (SDL3). Input comes from the IDCMP of
 * the GL context's window (i_video_amiga.c attaches it).
 *
 * Keys: the engine's key codes are ASCII for the main block (lower case)
 * and KEY_* (doomdef.h) for the rest. The main block goes through the
 * user's keymap (MapRawKey, no qualifiers), so a German keyboard's z/y
 * arrive as printed; cursor, function, keypad and modifier keys through a
 * table of raw key codes. Auto-repeat is dropped (upstream ignores SDL's
 * repeats). The Amiga keys stay unmapped: Amiga + Alt is a mouse button
 * on Amiga keyboards (memory amiga-alt-is-mouse-button). Help = F12.
 * The mouse wheel arrives as raw keys 0x7A/0x7B (NewMouse).
 *
 * Mouse: while the game grabs it (I_UpdateGrab: a level, no menu, no
 * demo) the window reports deltas (IDCMP_DELTAMOVE); otherwise the
 * pointer's position in the window feeds mouse_x/mouse_y for the menu
 * mouse. On a screen of its own the pointer never shows; in a window
 * except in play (PointerWanted).
 *
 * Ctrl-C to the program and the window's close gadget quit through
 * I_Quit, which saves the configuration and closes the GL screen
 * (a Break must never leave the screen orphaned: memory
 * glquake-harness-traps).
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include "doomdef.h"
#include "doomstat.h"
#include "m_misc.h"
#include "i_system.h"
#include "i_video.h"
#include "i_sdlinput.h"
#include "i_xinput.h"
#include "d_main.h"
#include "con_cvar.h"
#include "d_ticcmd.h"
#include "d_event.h"

#include "SDL_opengl.h"

#include <exec/types.h>
#include <devices/inputevent.h>
#include <intuition/intuition.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/keymap.h>

#include <math.h>
#include <string.h>

/* i_sdlinput.c's cvars and globals */
CVAR(v_msensitivityx, 5);
CVAR(v_msensitivityy, 5);
CVAR(v_macceleration, 0);
CVAR(v_mlook, 0);
CVAR(v_mlookinvert, 0);
CVAR(v_yaxismove, 0);
CVAR(v_xaxismove, 0);
CVAR_EXTERNAL(m_menumouse);

float mouse_accelfactor;
int UseJoystick;
boolean DigiJoy;
int DualMouse;
boolean MouseMode;
boolean window_mouse = true;

struct Library *KeymapBase;

void Amiga_VideoBeforeSwap(void);
void Amiga_VideoSwap(void);

static struct Window *win;
static int grabbed;
static int ptr_shown = -1;      /* the window's pointer: 1 Intuition's, 0 none, -1 not set yet */
static int buttons;            /* 1 left, 2 middle, 4 right (upstream's order) */
static int last_buttons;
static long acc_dx, acc_dy;     /* deltas since the last tic */
static unsigned int wheel_up_tic, wheel_down_tic;

#define BASE_IDCMP (IDCMP_RAWKEY | IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | \
                    IDCMP_CLOSEWINDOW | IDCMP_ACTIVEWINDOW | IDCMP_INACTIVEWINDOW)

/* ------------------------------------------------------------------ */
/* keys */

#define K_NONE 0
#define K_MAP  1                /* through the keymap */

static const unsigned short raw_to_key[0x80] = {
	/* 0x00 */ K_MAP, K_MAP, K_MAP, K_MAP, K_MAP, K_MAP, K_MAP, K_MAP,
	/* 0x08 */ K_MAP, K_MAP, K_MAP, K_MAP, K_MAP, K_MAP, K_NONE, KEY_KEYPAD0,
	/* 0x10 */ K_MAP, K_MAP, K_MAP, K_MAP, K_MAP, K_MAP, K_MAP, K_MAP,
	/* 0x18 */ K_MAP, K_MAP, K_MAP, K_MAP, K_NONE, KEY_KEYPAD1, KEY_KEYPAD2, KEY_KEYPAD3,
	/* 0x20 */ K_MAP, K_MAP, K_MAP, K_MAP, K_MAP, K_MAP, K_MAP, K_MAP,
	/* 0x28 */ K_MAP, K_MAP, K_MAP, K_MAP, K_NONE, KEY_KEYPAD4, KEY_KEYPAD5, KEY_KEYPAD6,
	/* 0x30 */ K_MAP, K_MAP, K_MAP, K_MAP, K_MAP, K_MAP, K_MAP, K_MAP,
	/* 0x38 */ K_MAP, K_MAP, K_MAP, K_NONE, KEY_KEYPADPERIOD, KEY_KEYPAD7, KEY_KEYPAD8, KEY_KEYPAD9,
	/* 0x40 */ KEY_SPACEBAR, KEY_BACKSPACE, KEY_TAB, KEY_KEYPADENTER,
	           KEY_ENTER, KEY_ESCAPE, KEY_DEL, KEY_INSERT,
	/* 0x48 */ KEY_PAGEUP, KEY_PAGEDOWN, KEY_KEYPADMINUS, KEY_F11,
	           KEY_UPARROW, KEY_DOWNARROW, KEY_RIGHTARROW, KEY_LEFTARROW,
	/* 0x50 */ KEY_F1, KEY_F2, KEY_F3, KEY_F4, KEY_F5, KEY_F6, KEY_F7, KEY_F8,
	/* 0x58 */ KEY_F9, KEY_F10, K_NONE, K_NONE, KEY_KEYPADDIVIDE, KEY_KEYPADMULTIPLY,
	           KEY_KEYPADPLUS, KEY_F12,
	/* 0x60 */ KEY_RSHIFT, KEY_RSHIFT, K_NONE, KEY_RCTRL,
	           KEY_RALT, KEY_RALT, K_NONE, K_NONE,
	/* 0x68 */ K_NONE, K_NONE, K_NONE, K_NONE, K_NONE, K_NONE, KEY_PAUSE, KEY_F12,
	/* 0x70 */ KEY_HOME, KEY_END, K_NONE, K_NONE, K_NONE, K_NONE, K_NONE, K_NONE,
	/* 0x78 */ K_NONE, K_NONE, K_NONE, K_NONE, K_NONE, K_NONE, K_NONE, K_NONE
};

#define RAW_WHEEL_UP   0x7A
#define RAW_WHEEL_DOWN 0x7B

static int TranslateKey(UWORD raw)
{
	struct InputEvent ie;
	UBYTE buf[4];
	LONG n;
	int k;

	if (raw >= 0x80)
		return 0;
	k = raw_to_key[raw];
	if (k != K_MAP)
		return k;
	if (KeymapBase == NULL)
		return 0;
	memset(&ie, 0, sizeof(ie));
	ie.ie_Class = IECLASS_RAWKEY;
	ie.ie_Code = raw;
	ie.ie_Qualifier = 0;
	n = MapRawKey(&ie, (STRPTR) buf, sizeof(buf), NULL);
	if (n != 1)
		return 0;
	if (buf[0] >= 'A' && buf[0] <= 'Z')
		return buf[0] - 'A' + 'a';
	return buf[0];
}

static void PostKey(int type, int key)
{
	event_t ev;

	if (key == 0)
		return;
	memset(&ev, 0, sizeof(ev));
	ev.type = type;
	ev.data1 = key;
	D_PostEvent(&ev);
}

static void PostButtons(int type)
{
	event_t ev;

	memset(&ev, 0, sizeof(ev));
	ev.type = type;
	ev.data1 = buttons;
	D_PostEvent(&ev);
}

/* ------------------------------------------------------------------ */
/* the window */

static void SetIdcmp(void)
{
	if (win != NULL)
		ModifyIDCMP(win, BASE_IDCMP | (grabbed ? IDCMP_DELTAMOVE : 0));
}

/* On a screen of its own never a pointer: not while the game loads, on
 * the title, in the intro, in play or in the menus (the user, 2026-11-28:
 * "mouse pointer is still showing during load and in intro", then "the
 * mouse does not work in menus at all, hide the damn pointer"). In a
 * window on the Workbench it shows except in play, as before (the mouse
 * also leaves the window there). The own present (PiStorm) pans only
 * while it is hidden. */
static int PointerWanted(void)
{
	if (grabbed)
		return 0;
	return Amiga_VideoInWindow();
}

static void SetPointerShown(int show)
{
	if (win == NULL || show == ptr_shown)
		return;
	ptr_shown = show;
	Amiga_VideoPointer(!show);
}

void Amiga_InputAttach(struct Window *w)
{
	if (KeymapBase == NULL)
		KeymapBase = OpenLibrary((CONST_STRPTR) "keymap.library", 37);
	win = w;
	grabbed = 0;
	SetIdcmp();
	ReportMouse(TRUE, win);
	/* the right button is the game's, not Intuition's menus */
	Forbid();
	win->Flags |= WFLG_RMBTRAP;
	Permit();
	window_focused = true;
	/* a new window shows Intuition's pointer: hidden at once, before the
	 * loading screen's first frame */
	ptr_shown = -1;
	SetPointerShown(PointerWanted());
}

void Amiga_InputDetach(void)
{
	if (win == NULL)
		return;
	if (ptr_shown == 0)
		Amiga_VideoPointer(0);
	ptr_shown = -1;
	grabbed = 0;
	ModifyIDCMP(win, 0);
	win = NULL;
}

void Amiga_InputShutdown(void)
{
	Amiga_InputDetach();
	if (KeymapBase != NULL) {
		CloseLibrary(KeymapBase);
		KeymapBase = NULL;
	}
}

/* events that reached the game's window, printed at -quitafter: tells a
 * test run that keys and the mouse arrive (the PiStorm's own present has
 * its own window, amiga/panflip_amiga.c) */
static unsigned long in_keys, in_buttons, in_moves;

static void HandleMessage(struct IntuiMessage *im)
{
	UWORD code = im->Code;

	if (im->Class == IDCMP_RAWKEY && !(code & IECODE_UP_PREFIX) && !(im->Qualifier & IEQUALIFIER_REPEAT))
		in_keys++;
	else if (im->Class == IDCMP_MOUSEBUTTONS)
		in_buttons++;
	else if (im->Class == IDCMP_MOUSEMOVE)
		in_moves++;
	switch (im->Class) {
	case IDCMP_RAWKEY:
		if ((code & ~IECODE_UP_PREFIX) == RAW_WHEEL_UP) {
			if (!(code & IECODE_UP_PREFIX)) {
				PostKey(ev_keydown, KEY_MWHEELUP);
				wheel_up_tic = gametic ? gametic : 1;
			}
			break;
		}
		if ((code & ~IECODE_UP_PREFIX) == RAW_WHEEL_DOWN) {
			if (!(code & IECODE_UP_PREFIX)) {
				PostKey(ev_keydown, KEY_MWHEELDOWN);
				wheel_down_tic = gametic ? gametic : 1;
			}
			break;
		}
		if (im->Qualifier & IEQUALIFIER_REPEAT)
			break;
		if (code & IECODE_UP_PREFIX)
			PostKey(ev_keyup, TranslateKey(code & ~IECODE_UP_PREFIX));
		else
			PostKey(ev_keydown, TranslateKey(code));
		break;

	case IDCMP_MOUSEBUTTONS:
		switch (code) {
		case SELECTDOWN: buttons |= 1; PostButtons(ev_mousedown); break;
		case SELECTUP: buttons &= ~1; PostButtons(ev_mouseup); break;
		case MIDDLEDOWN: buttons |= 2; PostButtons(ev_mousedown); break;
		case MIDDLEUP: buttons &= ~2; PostButtons(ev_mouseup); break;
		case MENUDOWN: buttons |= 4; PostButtons(ev_mousedown); break;
		case MENUUP: buttons &= ~4; PostButtons(ev_mouseup); break;
		default: break;
		}
		break;

	case IDCMP_MOUSEMOVE:
		if (grabbed) {
			acc_dx += im->MouseX;
			acc_dy += im->MouseY;
		} else {
			mouse_x = (float) (im->MouseX - win->BorderLeft);
			mouse_y = (float) (im->MouseY - win->BorderTop);
		}
		break;

	case IDCMP_ACTIVEWINDOW:
		window_focused = true;
		break;

	case IDCMP_INACTIVEWINDOW:
		window_focused = false;
		break;

	case IDCMP_CLOSEWINDOW:
		I_Quit();
		break;

	default:
		break;
	}
}

static void Pump(void)
{
	struct IntuiMessage *im;
	struct IntuiMessage copy;

	if (win == NULL)
		return;
	while ((im = (struct IntuiMessage *) GetMsg(win->UserPort)) != NULL) {
		copy = *im;
		ReplyMsg((struct Message *) im);
		HandleMessage(&copy);
	}
}

static void ReadMouse(void)
{
	event_t ev;

	if (acc_dx != 0 || acc_dy != 0 || buttons || buttons != last_buttons) {
		memset(&ev, 0, sizeof(ev));
		ev.type = ev_mouse;
		ev.data1 = buttons;
		/* upstream scales SDL's relative pixels by 32 */
		ev.data2 = (int) (acc_dx * 32);
		ev.data3 = (int) (-acc_dy * 32);
		D_PostEvent(&ev);
	}
	acc_dx = acc_dy = 0;
	last_buttons = buttons;
}

/* ------------------------------------------------------------------ */
/* i_sdlinput.h */

/* test aid: -quitafter N quits cleanly after N game tics (with -warp,
 * a level runs untouched for that long; the remaster's demo lumps are in
 * the N64 format, which EX+'s -playdemo does not read) */
static int quit_after = -1;
static unsigned long frames_shown;     /* I_FinishUpdate calls */
static unsigned long level_frames, level_ms;    /* at the first level frame */

void I_StartTic(void)
{
	unsigned int tic = gametic;

	if (quit_after < 0) {
		int p = M_CheckParm("-quitafter");

		quit_after = (p && p < myargc - 1) ? datoi(myargv[p + 1]) : 0;
	}
	if (quit_after > 0 && gametic >= quit_after) {
		unsigned long now = Amiga_Ticks(), n = frames_shown - level_frames, ms = now - level_ms;

		I_Printf("[input] -quitafter %d: quitting at gametic %d, %lu ms\n", quit_after, gametic, now);
		if (ms > 0)
			I_Printf("[input] %lu frames in %lu ms since the level started: %lu.%lu fps\n", n, ms,
				 n * 1000UL / ms, (n * 10000UL / ms) % 10UL);
		I_Printf("[input] events: %lu keys down, %lu mouse buttons, %lu mouse moves\n", in_keys,
			 in_buttons, in_moves);
		Amiga_ProfStop();
		Amiga_DglReport(frames_shown);
		Amiga_WorldStatReport();
		Amiga_PhaseReport();
		Amiga_ZoneReport();
		Amiga_FlatsReport();
		Amiga_SightReport();
		Amiga_LeafReport();
		Amiga_EnvReport();
		Amiga_PNGReport();
		Amiga_LightReport();
		Amiga_MemLog("at -quitafter");
		I_Quit();
	}

	if (SetSignal(0, SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C) {
		I_Printf("[input] Ctrl-C: quitting\n");
		I_Quit();
	}
	Pump();
	if (wheel_up_tic && wheel_up_tic + 1 < tic) {
		PostKey(ev_keyup, KEY_MWHEELUP);
		wheel_up_tic = 0;
	}
	if (wheel_down_tic && wheel_down_tic + 1 < tic) {
		PostKey(ev_keyup, KEY_MWHEELDOWN);
		wheel_down_tic = 0;
	}
	I_MouseAccelChange();
	I_ReadJoystick();
	ReadMouse();
}

/* test aid: -autopilot walks a fixed course by game tic, so a profiled or
 * timed run sees motion (turning, walking, a door used, shots that wake the
 * monsters) and every run the same course: the commands depend only on the
 * tic they are built for (maketic), never on the frame rate. An 8 s cycle:
 * an arc to the left, straight on with Use and fire, back in an arc to the
 * right, a slow strafing turn. */
void Amiga_Autopilot(ticcmd_t *cmd)
{
	static int on = -1;
	int t;

	if (on < 0)
		on = M_CheckParm("-autopilot") != 0;
	if (!on || gamestate != GS_LEVEL)
		return;
	t = maketic % 240;
	if (t < 60) {
		cmd->forwardmove = 25;
		cmd->angleturn = 546;           /* half a turn in 2 s */
	} else if (t < 120) {
		cmd->forwardmove = 25;
		if ((t % 15) == 0)
			cmd->buttons |= BT_USE;
		if ((t % 20) == 10)
			cmd->buttons |= BT_ATTACK;
	} else if (t < 180) {
		cmd->forwardmove = -25;
		cmd->angleturn = -546;
	} else {
		cmd->sidemove = 24;
		cmd->angleturn = 273;
	}
}

void I_FinishUpdate(void)
{
	frames_shown++;
	if (level_ms == 0 && gamestate == GS_LEVEL && gametic > 0) {
		level_frames = frames_shown;
		level_ms = Amiga_Ticks();
		Amiga_ProfStart();      /* Doom64Profile: the level's frames only */
	}
	if ((frames_shown % 30) == 1)
		Amiga_Trace("[trace] frame %lu, gametic %d, %lu ms\n", frames_shown, gametic, Amiga_Ticks());
	I_UpdateGrab();
	Amiga_VideoBeforeSwap();
	Amiga_PhaseMark(PH_SWAP);
	Amiga_VideoSwap();
	Amiga_PhaseMark(PH_GAME);
	BusyDisk = false;
}

int I_ShutdownWait(void)
{
	struct IntuiMessage *im;
	int quit = 0;

	if (win == NULL)
		return 1;
	while ((im = (struct IntuiMessage *) GetMsg(win->UserPort)) != NULL) {
		if ((im->Class == IDCMP_RAWKEY && im->Code == 0x45) || im->Class == IDCMP_CLOSEWINDOW)
			quit = 1;
		ReplyMsg((struct Message *) im);
	}
	if (SetSignal(0, SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C)
		quit = 1;
	if (quit) {
		I_ShutdownVideo();
		return 1;
	}
	return 0;
}

void I_CenterMouse(void)
{
	acc_dx = acc_dy = 0;
}

void I_MouseAccelChange(void)
{
	mouse_accelfactor = v_macceleration.value / 200.0f + 1.0f;
}

float I_MouseAccel(float val)
{
	if (!v_macceleration.value)
		return val;
	if (val < 0)
		return -I_MouseAccel(-val);
	return (float) (pow((double) val, (double) mouse_accelfactor));
}

boolean I_UpdateGrab(void)
{
	int grab;

	grab = !menuactive && (gamestate == GS_LEVEL) && !demoplayback;
	if (win == NULL)
		return false;
	if (grab && !grabbed) {
		grabbed = 1;
		SetIdcmp();
		acc_dx = acc_dy = 0;
	} else if (!grab && grabbed) {
		grabbed = 0;
		SetIdcmp();
	}
	SetPointerShown(PointerWanted());       /* no pointer while playing */
	return grabbed ? true : false;
}

void ISDL_RegisterKeyCvars(void)
{
	CON_CvarRegister(&v_msensitivityx);
	CON_CvarRegister(&v_msensitivityy);
	CON_CvarRegister(&v_macceleration);
	CON_CvarRegister(&v_mlook);
	CON_CvarRegister(&v_mlookinvert);
	CON_CvarRegister(&v_yaxismove);
	CON_CvarRegister(&v_xaxismove);
}
