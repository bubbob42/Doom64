/*
 * flipprobe.c -- Doom 64 for AmigaOS test aid: does ChangeScreenBuffer
 * wait for the display's blank on this machine?
 *
 * PiStorm3D 30 keeps a single buffer (drawn straight into the screen on
 * display, no sync) on VideoCore.card below 2.0, and 1.5 is the newest
 * there is (2026-11). WaitTOF on the PiStorm follows the chipset's 50 Hz,
 * not the HDMI output (test/amiga/vblank.c), so it cannot sync a frame.
 * Doom 64 could render into a bitmap of its own (mglCreateContextFromBitMap)
 * and flip screen buffers itself -- if ChangeScreenBuffer is locked to the
 * output's refresh. This measures it:
 *
 *   a 640 x 480 screen of the given depth (default 24), two screen buffers
 *   (Intuition's own: SB_SCREEN_BITMAP + one more, filled with two close
 *   greys), 120 switches following the NDK protocol (each buffer's
 *   SafeMessage and DispMessage taken back before it is used again);
 *   per switch: how long the call took, when its DispMessage came (the
 *   spacing of those is the display rate if the switch waits for the
 *   blank), when the SafeMessage came; and how much CPU a counter task at
 *   priority -1 still got (does the wait sleep or spin?).
 *
 * Usage: FlipProbe [depth] [switches]   (the screen flickers between two
 * dark greys for about two seconds)
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include <exec/types.h>
#include <exec/ports.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <devices/timer.h>
#include <graphics/modeid.h>
#include <graphics/displayinfo.h>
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

#define MAXSW 400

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

/* wait for one message on the port, timed out after ~1 s (returns 0) */
static int TakeMsg(struct MsgPort *port)
{
	int i;

	for (i = 0; i < 1000; i++) {
		if (GetMsg(port) != NULL)
			return 1;
		if (i < 50)
			WaitPort(port);     /* the normal case: sleeps */
		else
			Delay(1);
	}
	return 0;
}

int main(int argc, char **argv)
{
	struct timerequest tr;
	struct Screen *scr = NULL;
	struct ScreenBuffer *sb[2] = { NULL, NULL };
	struct MsgPort *safeport = NULL, *dispport = NULL;
	struct Process *child = NULL;
	struct RastPort rp;
	static double t_call[MAXSW], t_ret[MAXSW], t_disp[MAXSW], t_safe[MAXSW];
	double freq, ms, t0, t1, sum, mn, mx;
	ULONG modeid, c0, c1, idle_rate, flip_rate;
	int depth = 24, nsw = 120, i, k, refused = 0, lost = 0, rc = 0;
	int safe_out[2] = { 0, 0 }, disp_out[2] = { 0, 0 };
	struct EClockVal ev;

	if (argc > 1)
		depth = atoi(argv[1]);
	if (argc > 2)
		nsw = atoi(argv[2]);
	if (nsw < 4 || nsw > MAXSW)
		nsw = 120;

	if (OpenDevice((CONST_STRPTR) TIMERNAME, UNIT_ECLOCK, (struct IORequest *) &tr, 0) != 0) {
		Printf("FlipProbe: timer.device did not open\n");
		return 20;
	}
	TimerBase = tr.tr_node.io_Device;
	freq = (double) ReadEClock(&ev);
	ms = freq / 1000.0;
	CyberGfxBase = OpenLibrary((CONST_STRPTR) "cybergraphics.library", 40);

	modeid = BestModeID(BIDTAG_NominalWidth, 640, BIDTAG_NominalHeight, 480,
			    BIDTAG_Depth, depth, TAG_DONE);
	if (modeid == INVALID_ID) {
		Printf("FlipProbe: no 640 x 480 mode of depth %ld\n", (LONG) depth);
		rc = 20;
		goto out;
	}
	Printf("mode $%08lx, depth %ld", modeid, (LONG) depth);
	if (CyberGfxBase != NULL && IsCyberModeID(modeid))
		Printf(", CGX pixel format %ld", GetCyberIDAttr(CYBRIDATTR_PIXFMT, modeid));
	Printf("\n");

	scr = OpenScreenTags(NULL, SA_DisplayID, modeid, SA_Width, 640, SA_Height, 480,
			     SA_Depth, depth, SA_Quiet, TRUE, SA_ShowTitle, FALSE,
			     SA_Type, CUSTOMSCREEN, SA_Title, (ULONG) "FlipProbe", TAG_DONE);
	if (scr == NULL) {
		Printf("FlipProbe: the screen did not open\n");
		rc = 20;
		goto out;
	}
	safeport = CreateMsgPort();
	dispport = CreateMsgPort();
	sb[0] = AllocScreenBuffer(scr, NULL, SB_SCREEN_BITMAP);
	sb[1] = sb[0] ? AllocScreenBuffer(scr, NULL, 0) : NULL;
	if (safeport == NULL || dispport == NULL || sb[0] == NULL || sb[1] == NULL) {
		Printf("FlipProbe: ports or screen buffers missing (%lx %lx %lx %lx)\n",
		       (ULONG) safeport, (ULONG) dispport, (ULONG) sb[0], (ULONG) sb[1]);
		rc = 20;
		goto out;
	}
	for (k = 0; k < 2; k++) {
		sb[k]->sb_DBufInfo->dbi_SafeMessage.mn_ReplyPort = safeport;
		sb[k]->sb_DBufInfo->dbi_DispMessage.mn_ReplyPort = dispport;
		InitRastPort(&rp);
		rp.BitMap = sb[k]->sb_BitMap;
		if (CyberGfxBase != NULL && depth > 8)
			FillPixelArray(&rp, 0, 0, 640, 480, k ? 0x303030 : 0x202020);
		else {
			SetAPen(&rp, k ? 1 : 0);
			RectFill(&rp, 0, 0, 639, 479);
		}
	}

	child = CreateNewProcTags(NP_Entry, (ULONG) CounterEntry, NP_Name, (ULONG) "FlipProbe counter",
				  NP_Priority, -1, NP_StackSize, 4096, TAG_DONE);
	if (child == NULL) {
		Printf("FlipProbe: the counter task did not start\n");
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

	/* the switches: buffer 1, 0, 1, ... (0 is on display at the start) */
	c0 = counter;
	t0 = Now();
	for (i = 0; i < nsw; i++) {
		k = (i & 1) ? 0 : 1;
		/* NDK: a DBufInfo is used again only after both its messages are back */
		if (safe_out[k] && !TakeMsg(safeport))
			lost++;
		safe_out[k] = 0;
		if (disp_out[k] && !TakeMsg(dispport))
			lost++;
		disp_out[k] = 0;
		t_call[i] = Now();
		if (!ChangeScreenBuffer(scr, sb[k])) {
			refused++;
			t_ret[i] = t_disp[i] = t_safe[i] = Now();
			Delay(1);
			continue;
		}
		t_ret[i] = Now();
		safe_out[k] = disp_out[k] = 1;
		/* this switch's DispMessage: the new buffer is on display */
		if (TakeMsg(dispport))
			disp_out[k] = 0;
		else
			lost++;
		t_disp[i] = Now();
		/* the SafeMessage of the buffer it replaced */
		if (TakeMsg(safeport))
			safe_out[k] = 0;
		else
			lost++;
		t_safe[i] = Now();
	}
	t1 = Now();
	c1 = counter;
	flip_rate = (ULONG) ((double) (c1 - c0) / ((t1 - t0) / freq));

	/* report: spacing of the DispMessages after the first few */
	sum = 0.0;
	mn = 1e30;
	mx = 0.0;
	for (i = 5; i < nsw; i++) {
		double d = (t_disp[i] - t_disp[i - 1]) / ms;

		sum += d;
		if (d < mn) mn = d;
		if (d > mx) mx = d;
	}
	Printf("%ld switches in %ld ms, refused %ld, messages missing %ld\n", (LONG) nsw,
	       (LONG) ((t1 - t0) / ms), (LONG) refused, (LONG) lost);
	Printf("display spacing: mean %ld.%02ld ms (%ld.%01ld Hz), min %ld.%02ld, max %ld.%02ld\n",
	       (LONG) (sum / (nsw - 5)), (LONG) (sum * 100.0 / (nsw - 5)) % 100,
	       (LONG) (1000.0 * (nsw - 5) / sum), (LONG) (10000.0 * (nsw - 5) / sum) % 10,
	       (LONG) mn, (LONG) (mn * 100.0) % 100, (LONG) mx, (LONG) (mx * 100.0) % 100);
	sum = 0.0;
	mx = 0.0;
	for (i = 5; i < nsw; i++) {
		double d = (t_ret[i] - t_call[i]) / ms;

		sum += d;
		if (d > mx) mx = d;
	}
	Printf("ChangeScreenBuffer call: mean %ld.%02ld ms, max %ld.%02ld\n",
	       (LONG) (sum / (nsw - 5)), (LONG) (sum * 100.0 / (nsw - 5)) % 100,
	       (LONG) mx, (LONG) (mx * 100.0) % 100);
	sum = 0.0;
	for (i = 5; i < nsw; i++)
		sum += (t_disp[i] - t_ret[i]) / ms;
	Printf("call return -> DispMessage: mean %ld.%02ld ms\n", (LONG) (sum / (nsw - 5)),
	       (LONG) (sum * 100.0 / (nsw - 5)) % 100);
	sum = 0.0;
	for (i = 5; i < nsw; i++)
		sum += (t_safe[i] - t_disp[i]) / ms;
	Printf("DispMessage -> SafeMessage: mean %ld.%02ld ms\n", (LONG) (sum / (nsw - 5)),
	       (LONG) (sum * 100.0 / (nsw - 5)) % 100);
	Printf("counter at priority -1: %lu/s with the CPU free, %lu/s while switching (%ld%%)\n",
	       idle_rate, flip_rate, idle_rate ? (LONG) ((double) flip_rate * 100.0 / idle_rate) : -1L);
	Printf("first switches (ms from the first call): ");
	for (i = 0; i < 8 && i < nsw; i++)
		Printf("%ld ", (LONG) ((t_disp[i] - t_call[0]) / ms));
	Printf("\n");

out:
	if (child != NULL) {
		stop_flag = 1;
		for (i = 0; i < 100 && stop_flag != 2; i++)
			Delay(1);
		Delay(2);
	}
	if (scr != NULL) {
		/* back to buffer 0 (the screen's own bitmap), every message in */
		if (sb[0] != NULL && sb[1] != NULL) {
			for (k = 0; k < 2; k++) {
				if (safe_out[k]) { TakeMsg(safeport); safe_out[k] = 0; }
				if (disp_out[k]) { TakeMsg(dispport); disp_out[k] = 0; }
			}
			if (ChangeScreenBuffer(scr, sb[0])) {
				TakeMsg(dispport);
				TakeMsg(safeport);
			}
		}
		if (sb[1] != NULL)
			FreeScreenBuffer(scr, sb[1]);
		if (sb[0] != NULL)
			FreeScreenBuffer(scr, sb[0]);
		CloseScreen(scr);
	}
	if (safeport != NULL)
		DeleteMsgPort(safeport);
	if (dispport != NULL)
		DeleteMsgPort(dispport);
	if (CyberGfxBase != NULL)
		CloseLibrary(CyberGfxBase);
	CloseDevice((struct IORequest *) &tr);
	return rc;
}
