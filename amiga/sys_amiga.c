/*
 * sys_amiga.c -- Doom 64 for AmigaOS: clock, sleep, tuning switches.
 *
 * Amiga_Ticks: milliseconds from timer.device's GetSysTime (UNIT_MICROHZ
 * opened once for the base pointer only; GetSysTime needs no I/O). It
 * stands in for SDL_GetTicks in i_system.c and p_spec.c.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include "amiga_port.h"

#include <exec/types.h>
#include <exec/io.h>
#include <devices/timer.h>
#include <dos/dos.h>
#include <dos/var.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/timer.h>

#include <string.h>

struct Device *TimerBase;
static struct timerequest timer_io;
static int timer_open;
static struct timeval time_base;
static int time_based;

static int OpenClock(void)
{
	if (timer_open)
		return 1;
	memset(&timer_io, 0, sizeof(timer_io));
	if (OpenDevice((CONST_STRPTR) TIMERNAME, UNIT_MICROHZ, (struct IORequest *) &timer_io, 0) != 0)
		return 0;
	TimerBase = timer_io.tr_node.io_Device;
	timer_open = 1;
	return 1;
}

unsigned long Amiga_Ticks(void)
{
	struct timeval now;
	unsigned long secs, micro;

	if (!OpenClock())
		return 0;
	GetSysTime(&now);
	if (!time_based) {
		time_base = now;
		time_based = 1;
	}
	secs = now.tv_secs - time_base.tv_secs;
	if (now.tv_micro >= time_base.tv_micro) {
		micro = now.tv_micro - time_base.tv_micro;
	} else {
		micro = now.tv_micro + 1000000UL - time_base.tv_micro;
		secs--;
	}
	return secs * 1000UL + micro / 1000UL;
}

/* the EClock's low longword (ReadEClock), its frequency in *freq: the
 * phase timing's clock (phase_amiga.c); differences of it wrap correctly */
unsigned long Amiga_EClock(unsigned long *freq)
{
	struct EClockVal ev;
	ULONG f;

	if (!OpenClock())
		return 0;
	f = ReadEClock(&ev);
	if (freq)
		*freq = f;
	return ev.ev_lo;
}

void Amiga_Delay(unsigned long ms)
{
	ULONG ticks;

	ticks = (ms + 19) / 20;
	if (ticks == 0)
		ticks = 1;
	Delay(ticks);
}

void Amiga_CloseClock(void)
{
	if (timer_open) {
		CloseDevice((struct IORequest *) &timer_io);
		timer_open = 0;
		TimerBase = NULL;
	}
}

int Amiga_Tune(int letter)
{
	static char tune[32];
	static int read;

	if (!read) {
		read = 1;
		if (GetVar((CONST_STRPTR) "Doom64Tune", (STRPTR) tune, sizeof(tune), 0) <= 0)
			tune[0] = 0;
		else
			printf("[amiga] Doom64Tune=%s\n", tune);
	}
	return strchr(tune, letter) != NULL;
}

/* a number from the variable `name' (test aids), else def */
int Amiga_EnvInt(const char *name, int def)
{
	char buf[16];

	if (GetVar((CONST_STRPTR) name, (STRPTR) buf, sizeof(buf), 0) <= 0)
		return def;
	printf("[amiga] %s=%s\n", name, buf);
	return atoi(buf);
}

/* memory in use since the program started (AvailMem of all types), for the
 * log: at the start, after a level's textures, after a live screen change,
 * at -quitafter. The first call is the baseline. */
void Amiga_MemLog(const char *when)
{
	static ULONG base;
	static int have;
	ULONG avail = AvailMem(MEMF_ANY);

	if (!have) {
		base = avail;
		have = 1;
	}
	printf("[mem] %s: %lu KB in use by Doom64 (fast free %lu KB, largest block %lu KB)\n", when,
	       base > avail ? (unsigned long) ((base - avail) >> 10) : 0UL,
	       (unsigned long) (AvailMem(MEMF_FAST) >> 10),
	       (unsigned long) (AvailMem(MEMF_FAST | MEMF_LARGEST) >> 10));
}
