/*
 * phase_amiga.c -- Doom 64 for AmigaOS: the frame's phases timed, a test
 * aid for the renderer's work (Doom64Phases=1).
 *
 * Marks at the start of each phase (Amiga_PhaseMark): the time since the
 * previous mark goes to the phase that mark named. The EClock (timer.device
 * ReadEClock) times them; at -quitafter the report gives each phase's mean
 * per frame and share. Phases: the game between frames (tics, input), the
 * view's setup, the BSP walk (clipper, frustum, draw lists), the world's
 * setup, walls, flats, the sprites' setup and drawing, the rest (weapon,
 * HUD, menus) and the swap (the present, the wait for the blank).
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include "doomdef.h"
#include "i_system.h"

int amiga_phases = -1;          /* -1 unread, 0 off, 1 on */

static const char *ph_name[PH_COUNT] = {
	"game", "setup", "bsp", "world", "walls", "flats", "sprite setup", "sprite draw", "post", "swap"
};
static unsigned long ph_ticks[PH_COUNT];
static unsigned long ph_last, ph_freq;
static int ph_cur = PH_GAME;
static unsigned long ph_frames;

void Amiga_PhaseMark_(int phase)
{
	unsigned long now;

	if (amiga_phases < 0) {
		amiga_phases = Amiga_EnvInt("Doom64Phases", 0) ? 1 : 0;
		if (!amiga_phases)
			return;
		ph_last = Amiga_EClock(&ph_freq);
		ph_cur = phase;
		return;
	}
	now = Amiga_EClock(NULL);
	ph_ticks[ph_cur] += now - ph_last;
	ph_last = now;
	if (phase == PH_SWAP)
		ph_frames++;
	ph_cur = phase;
}

void Amiga_PhaseReport(void)
{
	unsigned long total = 0;
	int i;

	if (amiga_phases <= 0 || ph_frames == 0 || ph_freq == 0)
		return;
	for (i = 0; i < PH_COUNT; i++)
		total += ph_ticks[i];
	I_Printf("[phase] %lu frames, %lu us a frame:\n", ph_frames,
		 (unsigned long) ((double) total / ph_freq * 1e6 / ph_frames));
	for (i = 0; i < PH_COUNT; i++)
		I_Printf("[phase]   %-12s %6lu us  %4.1f%%\n", ph_name[i],
			 (unsigned long) ((double) ph_ticks[i] / ph_freq * 1e6 / ph_frames),
			 total ? 100.0 * ph_ticks[i] / total : 0.0);
}
