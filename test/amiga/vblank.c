/*
 * vblank.c -- Doom 64 for AmigaOS test aid: what does WaitTOF wait for on
 * this machine, and does it sleep or spin?
 *
 * PiStorm3D 30 refuses vertical sync and multi-buffering on VideoCore.card
 * below 2.0 (its comment: rtg.library then serves WaitTOF/WaitBOVP through
 * the card's WaitVerticalSync, which spins the line counter over the
 * PiStorm bridge). Doom 64 could wait for the blank itself before the
 * render goes out; this measures whether that blank is the RTG display's
 * (its refresh) or the chipset's (50/60 Hz), and how much of the CPU a
 * task at priority -1 still gets while the main task waits:
 *
 *   1. a counter task at priority -1, the main task in Delay(50): its rate
 *      with the CPU free;
 *   2. the main task in 60 x WaitTOF: the period (E clock) and the
 *      counter's rate, as a share of 1. (100% = WaitTOF sleeps, ~0% = it
 *      spins).
 *
 * Also prints VideoCore.card's version as PiStorm3D reads it (the library
 * list), and the frontmost screen's size.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include <exec/types.h>
#include <exec/execbase.h>
#include <exec/tasks.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <devices/timer.h>
#include <intuition/intuitionbase.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/timer.h>

struct Device *TimerBase;

static volatile ULONG counter;
static volatile LONG stop_flag;

static void CounterEntry(void)
{
	while (stop_flag == 0)
		counter++;
	stop_flag = 2;
}

static double Now(double *freq)
{
	struct EClockVal ev;
	ULONG f;

	f = ReadEClock(&ev);
	*freq = (double) f;
	return (double) ev.ev_hi * 4294967296.0 + (double) ev.ev_lo;
}

int main(void)
{
	struct timerequest tr;
	struct Process *child;
	struct Library *card;
	struct IntuitionBase *ib;
	double freq, t0, t1;
	ULONG c0, c1, idle_rate, wait_rate;
	LONG cardver = -1, cardrev = 0;
	int i, rc = 0;

	if (OpenDevice((CONST_STRPTR) TIMERNAME, UNIT_ECLOCK, (struct IORequest *) &tr, 0) != 0) {
		Printf("vblank: timer.device did not open\n");
		return 20;
	}
	TimerBase = tr.tr_node.io_Device;

	Forbid();
	card = (struct Library *) FindName(&SysBase->LibList, (CONST_STRPTR) "VideoCore.card");
	if (card != NULL) {
		cardver = card->lib_Version;
		cardrev = card->lib_Revision;
	}
	Permit();
	if (cardver >= 0)
		Printf("VideoCore.card in the library list: %ld.%ld\n", cardver, cardrev);
	else
		Printf("VideoCore.card: not in the library list\n");

	ib = (struct IntuitionBase *) OpenLibrary((CONST_STRPTR) "intuition.library", 39);
	if (ib != NULL) {
		if (ib->FirstScreen != NULL)
			Printf("front screen: %ld x %ld\n", (LONG) ib->FirstScreen->Width,
			       (LONG) ib->FirstScreen->Height);
		CloseLibrary((struct Library *) ib);
	}

	child = CreateNewProcTags(NP_Entry, (ULONG) CounterEntry, NP_Name, (ULONG) "vblank counter",
				  NP_Priority, -1, NP_StackSize, 4096, TAG_DONE);
	if (child == NULL) {
		Printf("vblank: the counter task did not start\n");
		CloseDevice((struct IORequest *) &tr);
		return 20;
	}

	/* 1: the CPU free (main task asleep for 1 s) */
	Delay(10);
	c0 = counter;
	t0 = Now(&freq);
	Delay(50);
	t1 = Now(&freq);
	c1 = counter;
	idle_rate = (ULONG) ((double) (c1 - c0) / ((t1 - t0) / freq));

	/* 2: 60 x WaitTOF */
	WaitTOF();
	c0 = counter;
	t0 = Now(&freq);
	for (i = 0; i < 60; i++)
		WaitTOF();
	t1 = Now(&freq);
	c1 = counter;
	wait_rate = (ULONG) ((double) (c1 - c0) / ((t1 - t0) / freq));

	Printf("WaitTOF: 60 waits in %ld ms, period %ld.%02ld ms (%ld.%01ld Hz)\n",
	       (LONG) ((t1 - t0) * 1000.0 / freq),
	       (LONG) ((t1 - t0) * 1000.0 / freq / 60.0),
	       (LONG) ((t1 - t0) * 100000.0 / freq / 60.0) % 100,
	       (LONG) (60.0 * freq / (t1 - t0)),
	       (LONG) (600.0 * freq / (t1 - t0)) % 10);
	Printf("counter at priority -1: %lu/s with the CPU free, %lu/s during WaitTOF (%ld%%)\n",
	       idle_rate, wait_rate, idle_rate ? (LONG) ((double) wait_rate * 100.0 / idle_rate) : -1L);

	stop_flag = 1;
	for (i = 0; i < 100 && stop_flag != 2; i++)
		Delay(1);
	if (stop_flag != 2) {
		Printf("vblank: the counter task did not stop\n");
		rc = 10;
	}
	Delay(2);       /* let it leave its entry */
	CloseDevice((struct IORequest *) &tr);
	return rc;
}
