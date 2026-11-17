/*
 * i_joy_amiga.c -- Doom 64 for AmigaOS: a joystick or CD32 pad in the
 * joystick port, through lowlevel.library (docs/concept-joystick.md).
 *
 * Replaces src/engine/i_xinput.c (SDL3 gamepads). The rules (GLTron's
 * joy_amiga.c, from GLQuake for R200; memory lowlevel-mouse-port):
 *   - port 0, the mouse port, is never read;
 *   - port 1 is read only once something was found there, then its type
 *     is locked (autosense clocks for a pad on every read); with nothing
 *     there it is looked at again every two seconds (a pad plugged in
 *     later);
 *   - at the end port 1 goes back to autosense, port 0 to the mouse.
 *
 * The engine's own gamepad path (g_actions.c: ev_gamepaddown/up and the
 * action lists GamepadActions) carries it: every direction and button is a
 * gamepad button with an action bound to it from the variables i_joyup ..
 * i_joyforward (defaults below: the stick moves and turns as the cursor
 * keys do -- with their acceleration, so a digital stick can aim --, red
 * fires, blue uses, green/yellow change the weapon, the CD32 pad's
 * shoulders strafe). The menus get the same buttons as keys
 * (I_JoystickToKey): the stick the cursor keys, red Return, blue
 * Backspace, Play Escape (in the game Play opens the menu).
 *
 * Doom64JoyFake=<tic>:<hex>[,<tic>:<hex>...] (a test aid,
 * test/auto/JoyFake): no lowlevel.library; a CD32 pad whose ReadJoyPort
 * bits are <hex> from game tic <tic> on; at the end the log says where
 * the player is.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include "doomdef.h"
#include "doomstat.h"
#include "d_event.h"
#include "d_main.h"
#include "con_cvar.h"
#include "i_system.h"
#include "i_xinput.h"
#include "g_actions.h"

#include <exec/types.h>
#include <libraries/lowlevel.h>
#include <utility/tagitem.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/lowlevel.h>

#include <stdlib.h>
#include <string.h>

struct Library *LowLevelBase;

/* the buttons as the engine's gamepad numbers them here */
enum {
	JB_UP, JB_DOWN, JB_LEFT, JB_RIGHT,
	JB_RED, JB_BLUE, JB_GREEN, JB_YELLOW, JB_REVERSE, JB_FORWARD, JB_PLAY,
	JB_COUNT
};

static void Rebind(cvar_t *cvar);

CVAR(i_joysensx, 3.0f);         /* upstream's analog sticks (unused here) */
CVAR(i_joysensy, 3.0f);
CVAR(i_joytwinstick, 0);
CVAR_CMD(i_joyup, +forward) { Rebind(cvar); }
CVAR_CMD(i_joydown, +back) { Rebind(cvar); }
CVAR_CMD(i_joyleft, +left) { Rebind(cvar); }
CVAR_CMD(i_joyright, +right) { Rebind(cvar); }
CVAR_CMD(i_joyred, +fire) { Rebind(cvar); }
CVAR_CMD(i_joyblue, +use) { Rebind(cvar); }
CVAR_CMD(i_joygreen, prevweap) { Rebind(cvar); }
CVAR_CMD(i_joyyellow, nextweap) { Rebind(cvar); }
CVAR_CMD(i_joyreverse, +strafeleft) { Rebind(cvar); }
CVAR_CMD(i_joyforward, +straferight) { Rebind(cvar); }

static cvar_t *const joy_cvar[JB_PLAY] = {
	&i_joyup, &i_joydown, &i_joyleft, &i_joyright, &i_joyred, &i_joyblue,
	&i_joygreen, &i_joyyellow, &i_joyreverse, &i_joyforward
};

static const ULONG joy_bit[JB_COUNT] = {
	JPF_JOY_UP, JPF_JOY_DOWN, JPF_JOY_LEFT, JPF_JOY_RIGHT,
	JPF_BUTTON_RED, JPF_BUTTON_BLUE, JPF_BUTTON_GREEN, JPF_BUTTON_YELLOW,
	JPF_BUTTON_REVERSE, JPF_BUTTON_FORWARD, JPF_BUTTON_PLAY
};

static int joy_found;           /* 1 joystick, 2 CD32 pad */
static int joy_bound;
static ULONG joy_last;
static int joy_retry;

/* Doom64JoyFake */
static int fake_n, fake_next;
static int fake_tic[16];
static ULONG fake_bits[16], fake_now;

static void BindAll(void)
{
	int i;

	for (i = 0; i < JB_PLAY; i++)
		G_BindGamepadButton(i, joy_cvar[i]->string);
	joy_bound = 1;
}

static void Rebind(cvar_t *cvar)
{
	(void) cvar;
	if (joy_bound)
		BindAll();
}

static void FakeParse(void)
{
	char buf[256];
	const char *p = buf;

	if (GetVar((CONST_STRPTR) "Doom64JoyFake", (STRPTR) buf, sizeof(buf), 0) <= 0)
		return;
	while (*p && fake_n < 16) {
		int t = 0;

		while (*p >= '0' && *p <= '9')
			t = t * 10 + (*p++ - '0');
		if (*p++ != ':')
			break;
		fake_tic[fake_n] = t;
		fake_bits[fake_n] = strtoul(p, (char **) &p, 16);
		fake_n++;
		if (*p == ',')
			p++;
	}
	if (fake_n > 0) {
		joy_found = 2;
		I_Printf("[joy] Doom64JoyFake: %d steps, a CD32 pad made up\n", fake_n);
	}
}

static void Detect(void)
{
	ULONG state = 0, type = JP_TYPE_NOTAVAIL;
	int i;

	/* autosense needs a few reads to settle */
	for (i = 0; i < 4; i++) {
		state = ReadJoyPort(1);
		type = state & JP_TYPE_MASK;
	}
	if (type == JP_TYPE_GAMECTLR) {
		SetJoyPortAttrs(1, SJA_Type, SJA_TYPE_GAMECTLR, TAG_DONE);
		joy_found = 2;
	} else if (type == JP_TYPE_JOYSTK) {
		SetJoyPortAttrs(1, SJA_Type, SJA_TYPE_JOYSTK, TAG_DONE);
		joy_found = 1;
	}
	if (joy_found)
		I_Printf("[joy] %s in the joystick port\n", joy_found == 2 ? "a CD32 pad" : "a joystick");
}

void I_InitJoystick(void)
{
	BindAll();
	FakeParse();
	if (fake_n > 0)
		return;
	LowLevelBase = OpenLibrary((CONST_STRPTR) "lowlevel.library", 40);
	if (LowLevelBase == NULL) {
		I_Printf("[joy] no lowlevel.library: no joystick\n");
		return;
	}
	Detect();
	if (!joy_found)
		I_Printf("[joy] nothing in the joystick port (looked at again every 2 s)\n");
	joy_last = 0;
}

void I_ShutdownJoystick(void)
{
	if (fake_n > 0 && players[consoleplayer].mo != NULL) {
		player_t *pl = &players[consoleplayer];

		I_Printf("[joy] Doom64JoyFake: the player at (%d, %d), angle %u, %d bullets, %d health\n",
			 pl->mo->x >> FRACBITS, pl->mo->y >> FRACBITS,
			 (unsigned int) (pl->mo->angle >> 24), pl->ammo[am_clip], pl->health);
	}
	if (LowLevelBase == NULL)
		return;
	SetJoyPortAttrs(1, SJA_Type, SJA_TYPE_AUTOSENSE, TAG_DONE);
	SetJoyPortAttrs(0, SJA_Type, SJA_TYPE_MOUSE, TAG_DONE);
	CloseLibrary(LowLevelBase);
	LowLevelBase = NULL;
	joy_found = 0;
}

static void Post(int down, int button)
{
	event_t ev;

	memset(&ev, 0, sizeof(ev));
	ev.type = down ? ev_gamepaddown : ev_gamepadup;
	ev.data1 = button;
	D_PostEvent(&ev);
}

/* every frame, from the input pump */
void I_ReadJoystick(void)
{
	ULONG state, changed;
	int i;

	if (fake_n > 0) {
		while (fake_next < fake_n && gametic >= fake_tic[fake_next])
			fake_now = fake_bits[fake_next++];
		state = fake_now;
	} else {
		if (LowLevelBase == NULL)
			return;
		if (!joy_found) {
			if (++joy_retry < 100)
				return;
			joy_retry = 0;
			Detect();
			if (!joy_found)
				return;
		}
		state = ReadJoyPort(1);
		if ((state & JP_TYPE_MASK) == JP_TYPE_NOTAVAIL)
			return;
		state &= ~JP_TYPE_MASK;
	}
	changed = state ^ joy_last;
	if (changed == 0)
		return;
	joy_last = state;
	for (i = 0; i < JB_COUNT; i++)
		if (changed & joy_bit[i])
			Post((state & joy_bit[i]) != 0, i);
}

const char *I_JoystickName(void)
{
	return joy_found == 2 ? "CD32 pad" : joy_found ? "joystick" : "none";
}

/* a button as the menus' key (m_menu.c), -1: none */
int I_JoystickToKey(int key)
{
	switch (key) {
	case JB_UP: return KEY_UPARROW;
	case JB_DOWN: return KEY_DOWNARROW;
	case JB_LEFT: return KEY_LEFTARROW;
	case JB_RIGHT: return KEY_RIGHTARROW;
	case JB_RED: return KEY_ENTER;
	case JB_BLUE: return KEY_BACKSPACE;
	case JB_PLAY: return KEY_ESCAPE;
	default: return -1;
	}
}

char I_JoystickEvent(const SDL_Event *Event)
{
	(void) Event;
	return 0;
}

void I_RegisterJoystickCvars(void)
{
	int i;

	CON_CvarRegister(&i_joysensx);
	CON_CvarRegister(&i_joysensy);
	CON_CvarRegister(&i_joytwinstick);
	for (i = 0; i < JB_PLAY; i++)
		CON_CvarRegister(joy_cvar[i]);
}
