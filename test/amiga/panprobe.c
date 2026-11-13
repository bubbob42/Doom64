/*
 * panprobe.c -- Doom 64 for AmigaOS test aid: is panning a tall screen
 * locked to the display's refresh here, and what does it cost?
 *
 * ChangeScreenBuffer on the PiStorm (VideoCore.card 1.5) spins the CPU for
 * two refreshes a switch (test/amiga/flipprobe.c: 34 ms, the counter task
 * got nothing). RadeonGL 0.12's other triple buffering pans one screen
 * three times as tall instead (RasInfo RyOffset + ScrollVPort). This
 * measures, on a 640 x 960 screen showing 640 x 480:
 *
 *   - ScrollVPort, 120 pans between the two halves: how long each call
 *     takes, and their spacing (a refresh period if it waits for a blank);
 *   - how much CPU a counter task at priority -1 still gets meanwhile;
 *   - BltBitMap of a 640 x 480 frame from a bitmap of its own (a friend of
 *     the screen's) into the hidden half, 30 times: what the copy a
 *     render-elsewhere-then-pan scheme needs would cost.
 *
 * Usage: PanProbe [depth] [pans]  (the screen flickers between two dark
 * greys for about two seconds)
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include <exec/types.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <devices/timer.h>
#include <graphics/modeid.h>
#include <graphics/gfx.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <cybergraphx/cybergraphics.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/timer.h>
#include <proto/cybergraphics.h>

#include <stdlib.h>

struct Device *TimerBase;
struct Library *CyberGfxBase;

#define MAXP 400

static volatile ULONG counter;
static volatile LONG stop_flag;

static void CounterEntry(void)
{
	while (stop_flag == 0)
		counter++;
	stop_flag = 2;
}

static double Now(void)
{
	struct EClockVal ev;

	ReadEClock(&ev);
	return (double) ev.ev_hi * 4294967296.0 + (double) ev.ev_lo;
}

static void Stats(const char *what, double *d, int n)
{
	double sum = 0.0, mn = 1e30, mx = 0.0;
	int i;

	for (i = 0; i < n; i++) {
		sum += d[i];
		if (d[i] < mn) mn = d[i];
		if (d[i] > mx) mx = d[i];
	}
	PutStr((CONST_STRPTR) what);
	Printf(": mean %ld.%02ld ms, min %ld.%02ld, max %ld.%02ld\n",
	       (LONG) (sum / n), (LONG) (sum * 100.0 / n) % 100,
	       (LONG) mn, (LONG) (mn * 100.0) % 100, (LONG) mx, (LONG) (mx * 100.0) % 100);
}

int main(int argc, char **argv)
{
	struct timerequest tr;
	struct Screen *scr = NULL;
	struct BitMap *off = NULL;
	struct Process *child = NULL;
	struct RastPort rp;
	struct Rectangle clip;
	struct ViewPort *vp;
	static double t_call[MAXP], t_ret[MAXP], d_call[MAXP], d_space[MAXP], d_blit[30];
	double freq, ms, t0, t1;
	ULONG modeid, c0, c1, idle_rate, pan_rate;
	int depth = 24, np = 120, i, rc = 0;
	struct EClockVal ev;

	if (argc > 1)
		depth = atoi(argv[1]);
	if (argc > 2)
		np = atoi(argv[2]);
	if (np < 8 || np > MAXP)
		np = 120;

	if (OpenDevice((CONST_STRPTR) TIMERNAME, UNIT_ECLOCK, (struct IORequest *) &tr, 0) != 0) {
		Printf("PanProbe: timer.device did not open\n");
		return 20;
	}
	TimerBase = tr.tr_node.io_Device;
	freq = (double) ReadEClock(&ev);
	ms = freq / 1000.0;
	CyberGfxBase = OpenLibrary((CONST_STRPTR) "cybergraphics.library", 40);

	modeid = BestModeID(BIDTAG_NominalWidth, 640, BIDTAG_NominalHeight, 480,
			    BIDTAG_Depth, depth, TAG_DONE);
	if (modeid == INVALID_ID) {
		Printf("PanProbe: no 640 x 480 mode of depth %ld\n", (LONG) depth);
		rc = 20;
		goto out;
	}
	clip.MinX = 0;
	clip.MinY = 0;
	clip.MaxX = 639;
	clip.MaxY = 479;
	scr = OpenScreenTags(NULL, SA_DisplayID, modeid, SA_Width, 640, SA_Height, 960,
			     SA_DClip, (ULONG) &clip, SA_AutoScroll, FALSE,
			     SA_Depth, depth, SA_Quiet, TRUE, SA_ShowTitle, FALSE,
			     SA_Type, CUSTOMSCREEN, SA_Title, (ULONG) "PanProbe", TAG_DONE);
	if (scr == NULL) {
		Printf("PanProbe: the 640 x 960 screen did not open\n");
		rc = 20;
		goto out;
	}
	vp = &scr->ViewPort;
	Printf("mode $%08lx, depth %ld, screen %ld x %ld, bitmap rows %ld\n", modeid, (LONG) depth,
	       (LONG) scr->Width, (LONG) scr->Height, (LONG) scr->RastPort.BitMap->Rows);

	InitRastPort(&rp);
	rp.BitMap = scr->RastPort.BitMap;
	if (CyberGfxBase != NULL && depth > 8) {
		FillPixelArray(&rp, 0, 0, 640, 480, 0x202020);
		FillPixelArray(&rp, 0, 480, 640, 480, 0x303030);
	}

	child = CreateNewProcTags(NP_Entry, (ULONG) CounterEntry, NP_Name, (ULONG) "PanProbe counter",
				  NP_Priority, -1, NP_StackSize, 4096, TAG_DONE);
	if (child == NULL) {
		Printf("PanProbe: the counter task did not start\n");
		rc = 20;
		goto out;
	}
	Delay(10);
	c0 = counter;
	t0 = Now();
	Delay(25);
	t1 = Now();
	c1 = counter;
	idle_rate = (ULONG) ((double) (c1 - c0) / ((t1 - t0) / freq));

	c0 = counter;
	t0 = Now();
	for (i = 0; i < np; i++) {
		vp->RasInfo->RxOffset = 0;
		vp->RasInfo->RyOffset = (WORD) ((i & 1) ? 0 : 480);
		t_call[i] = Now();
		ScrollVPort(vp);
		t_ret[i] = Now();
	}
	t1 = Now();
	c1 = counter;
	pan_rate = (ULONG) ((double) (c1 - c0) / ((t1 - t0) / freq));
	for (i = 0; i < np; i++)
		d_call[i] = (t_ret[i] - t_call[i]) / ms;
	for (i = 1; i < np; i++)
		d_space[i - 1] = (t_ret[i] - t_ret[i - 1]) / ms;
	Printf("%ld pans in %ld ms\n", (LONG) np, (LONG) ((t1 - t0) / ms));
	Stats("ScrollVPort call", d_call + 4, np - 4);
	Stats("spacing of the returns", d_space + 4, np - 5);
	Printf("counter at priority -1: %lu/s with the CPU free, %lu/s while panning (%ld%%)\n",
	       idle_rate, pan_rate, idle_rate ? (LONG) ((double) pan_rate * 100.0 / idle_rate) : -1L);

	/* the copy: 640 x 480 from a friend bitmap into the hidden half */
	vp->RasInfo->RyOffset = 0;
	ScrollVPort(vp);
	off = AllocBitMap(640, 480, GetBitMapAttr(scr->RastPort.BitMap, BMA_DEPTH),
			  BMF_MINPLANES | BMF_DISPLAYABLE, scr->RastPort.BitMap);
	if (off == NULL) {
		Printf("PanProbe: no friend bitmap for the copy\n");
	} else {
		InitRastPort(&rp);
		rp.BitMap = off;
		if (CyberGfxBase != NULL && depth > 8)
			FillPixelArray(&rp, 0, 0, 640, 480, 0x282828);
		for (i = 0; i < 30; i++) {
			t0 = Now();
			BltBitMap(off, 0, 0, scr->RastPort.BitMap, 0, 480, 640, 480, 0xC0, 0xFF, NULL);
			WaitBlit();
			t1 = Now();
			d_blit[i] = (t1 - t0) / ms;
		}
		Stats("BltBitMap 640 x 480 into the hidden half", d_blit + 2, 28);
	}

out:
	if (child != NULL) {
		stop_flag = 1;
		for (i = 0; i < 100 && stop_flag != 2; i++)
			Delay(1);
		Delay(2);
	}
	if (off != NULL)
		FreeBitMap(off);
	if (scr != NULL)
		CloseScreen(scr);
	if (CyberGfxBase != NULL)
		CloseLibrary(CyberGfxBase);
	CloseDevice((struct IORequest *) &tr);
	return rc;
}
