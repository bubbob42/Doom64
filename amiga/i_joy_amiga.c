/*
 * i_joy_amiga.c -- Doom 64 for AmigaOS: joystick (not yet).
 *
 * Replaces src/engine/i_xinput.c (SDL3 gamepads). 0.1 has no joystick;
 * the plan is lowlevel.library on port 1 only, port 0 left a mouse and set
 * back to SJA_TYPE_MOUSE at exit (memory lowlevel-mouse-port; GLTron's
 * joy_amiga.c is the model).
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include "doomdef.h"
#include "con_cvar.h"
#include "i_xinput.h"

CVAR(i_joysensx, 3.0f);
CVAR(i_joysensy, 3.0f);
CVAR(i_joytwinstick, 0);

void I_InitJoystick(void)
{
}

void I_ShutdownJoystick(void)
{
}

void I_ReadJoystick(void)
{
}

const char *I_JoystickName(void)
{
	return "none";
}

int I_JoystickToKey(int key)
{
	return key;
}

char I_JoystickEvent(const SDL_Event *Event)
{
	(void) Event;
	return 0;
}

void I_RegisterJoystickCvars(void)
{
	CON_CvarRegister(&i_joysensx);
	CON_CvarRegister(&i_joysensy);
	CON_CvarRegister(&i_joytwinstick);
}
