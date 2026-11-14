/*
 * panflip_amiga.c -- Doom 64 for AmigaOS: frames without tearing on
 * PiStorm3D when the library cannot flip in sync itself.
 *
 * PiStorm3D 30 flips buffers in sync only on VideoCore.card 2.0 or newer
 * (a card with a vertical blank interrupt); on 1.5, the newest there is
 * (2026-11), it keeps a single buffer -- the GPU draws straight into the
 * screen on display and the picture tears. What the PiStorm offers instead,
 * MEASURED 2026-11-13 (test/amiga/vblank.c, flipprobe.c, panprobe.c):
 *
 *   WaitTOF            the chipset's 50 Hz, not the HDMI output: no use
 *   ChangeScreenBuffer 34 ms a switch (two refreshes), spinning the CPU
 *   ScrollVPort        one refresh (17.9 ms mean at 60 Hz), spinning the CPU
 *   BltBitMap 640x480  1.0 ms
 *
 * So Doom 64 presents by itself here: its own screen, twice as tall as the
 * display (BGRA32, the format V3D writes), a bitmap of its own that the GL
 * context draws into (mglCreateContextFromBitMap), and per frame: the
 * finished frame copied into the half not on display, then the display
 * panned onto it (RasInfo RyOffset + ScrollVPort, which waits for the
 * blank). The rate follows the refresh (60 fps on the user's HDMI output;
 * PiStorm3D draws ~120); the wait spins the CPU, but within a refresh the
 * game's own work is done by then. Without v_vsync the frame is copied
 * into the half on display and nothing waits (tearing, full speed).
 *
 * Used only on PiStorm3D (the library's id string), only full screen, and
 * not when a VideoCore.card 2+ is in the library list (then the library's
 * own flip with v_buffers serves). v_panflip 0 turns it off.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include "doomdef.h"
#include "i_system.h"

#include "SDL_opengl.h"

#include <exec/types.h>
#include <exec/memory.h>
#include <exec/execbase.h>
#include <graphics/modeid.h>
#include <graphics/displayinfo.h>
#include <graphics/gfx.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <cybergraphx/cybergraphics.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/cybergraphics.h>
#include <libraries/Picasso96.h>
#include <proto/Picasso96.h>
#include <devices/timer.h>
#include <proto/timer.h>

#include <string.h>

struct Library *CyberGfxBase;
extern struct Device *TimerBase;        /* sys_amiga.c */

static struct Screen *pf_scr;
static struct Window *pf_win;
static struct BitMap *pf_off;
static UWORD *pf_blank;         /* an empty sprite in chip RAM: no pointer */
static int pf_pointer = 1;      /* Intuition's pointer shown (menus, title) */
struct Library *P96Base;        /* Picasso96API.library: a screen without a sprite */
static int pf_p96screen;        /* pf_scr opened by p96OpenScreenTags */
static int pf_w, pf_h;
static int pf_shown;            /* the half on display: 0 top, 1 bottom */
static unsigned long pf_frames, pf_tear_frames;

/* The user, 2026-11-13: "a slight stutter about every 50-90 degrees" of the
 * tour's turn (54 degrees a second): 58.8 fps on a 60 Hz output, about one
 * refresh a second shown twice. Per frame: the game's work and the render
 * wait since the last pan (work), the copy, the pan's wait for the blank;
 * a frame-to-frame time over 1.5 refreshes is a missed refresh, counted as
 * LATE when work + copy already took more than a refresh, else as a MISSED
 * BLANK (the pan spins on the line counter; the blank of the HDMI output
 * is short, and a task switch or interrupt then costs a whole refresh).
 * MEASURED on the PiStorm, -tour 600 tics: plain 31 refreshes missed (26
 * missed blanks); the pan at priority 20 10 (8), in Forbid() 9 (6). But a
 * raised priority starves everything else while the pan spins (~11 ms of
 * every 16.7 ms frame: AmiAgent no longer answered), and the user, the same
 * night: "priority is dangerous". So the pan keeps the game's priority.
 * Sleeping on timer.device until 3 ms before the predicted blank and
 * spinning only the rest did NOT help (30 and 39 missed against 27 and 27
 * spinning all the way, ABBA): a task woken at priority 0 can wait for
 * another one's whole quantum. So the pan spins all the way; Doom64Tune=Y
 * sleeps first (kept for measuring). The misses that remain come from
 * tasks above priority 0 (Workbench 1, the network stack). */
#define PF_REFRESH_US 16667UL
static struct timeval pf_last;
static int pf_have_last;
static unsigned long pf_late, pf_missed, pf_work_max, pf_wait_max;
static double pf_work_sum, pf_wait_sum, pf_blit_sum;
static int pf_sleep = -1;       /* sleep before the spin (Doom64Tune=Y) */
#define PF_MARGIN_US 3000UL     /* wake this long before the predicted blank */
static unsigned long pf_period = PF_REFRESH_US; /* the refresh, learnt */
static unsigned long pf_slept;  /* frames that slept before their pan */
static struct MsgPort *pf_tport;
static struct timerequest *pf_treq;
static int pf_topen;

static unsigned long UsSince(const struct timeval *a, const struct timeval *b)
{
	return (unsigned long) ((b->tv_secs - a->tv_secs) * 1000000UL + b->tv_micro - a->tv_micro);
}

/* PiStorm3D without a synced flip of its own? */
/* minigl.library is PiStorm3D (its id string) */
int Amiga_PiStorm3D(void)
{
	const char *id;

	if (MiniGLBase == NULL)
		return 0;
	id = (const char *) MiniGLBase->lib_IdString;
	return id != NULL && strstr(id, "PiStorm3D") != NULL;
}

int PanFlip_Wanted(void)
{
	struct Library *card;
	LONG ver = -1;
	const char *id;

	if (MiniGLBase == NULL)
		return 0;
	id = (const char *) MiniGLBase->lib_IdString;
	if (id == NULL || strstr(id, "PiStorm3D") == NULL)
		return 0;
	Forbid();
	card = (struct Library *) FindName(&SysBase->LibList, (CONST_STRPTR) "VideoCore.card");
	if (card != NULL)
		ver = card->lib_Version;
	Permit();
	return ver < 2;
}

/* the display onto half i */
static void Pan(int i)
{
	struct ViewPort *vp = &pf_scr->ViewPort;

	vp->RasInfo->RxOffset = 0;
	vp->RasInfo->RyOffset = (WORD) (i * pf_h);
	ScrollVPort(vp);
	pf_shown = i;
}

void PanFlip_Close(void)
{
	if (pf_frames > 0) {
		unsigned long n = pf_frames - pf_tear_frames;

		I_Printf("[video] own present: %lu frames, %lu of them without sync\n", pf_frames,
			 pf_tear_frames);
		if (n > 1)
			I_Printf("[video] own present (%s): refreshes missed %lu (late frames %lu, missed blanks %lu); "
				 "work mean %lu us max %lu, copy mean %lu us, pan wait mean %lu us max %lu; "
				 "slept %lu, refresh %lu us\n",
				 pf_sleep ? "sleeping before the pan" : "spinning all the way",
				 pf_late + pf_missed, pf_late, pf_missed, (unsigned long) (pf_work_sum / (n - 1)),
				 pf_work_max, (unsigned long) (pf_blit_sum / n), (unsigned long) (pf_wait_sum / n),
				 pf_wait_max, pf_slept, pf_period);
	}
	pf_frames = pf_tear_frames = 0;
	pf_late = pf_missed = pf_work_max = pf_wait_max = pf_slept = 0;
	pf_period = PF_REFRESH_US;
	if (pf_topen) {
		CloseDevice((struct IORequest *) pf_treq);
		pf_topen = 0;
	}
	if (pf_treq != NULL) {
		DeleteIORequest((struct IORequest *) pf_treq);
		pf_treq = NULL;
	}
	if (pf_tport != NULL) {
		DeleteMsgPort(pf_tport);
		pf_tport = NULL;
	}
	pf_work_sum = pf_wait_sum = pf_blit_sum = 0.0;
	pf_have_last = 0;
	if (pf_win != NULL) {
		ClearPointer(pf_win);
		CloseWindow(pf_win);
		pf_win = NULL;
	}
	if (pf_off != NULL) {
		FreeBitMap(pf_off);
		pf_off = NULL;
	}
	if (pf_scr != NULL) {
		if (pf_p96screen)
			p96CloseScreen(pf_scr);
		else
			CloseScreen(pf_scr);
		pf_scr = NULL;
	}
	pf_p96screen = 0;
	if (P96Base != NULL) {
		CloseLibrary(P96Base);
		P96Base = NULL;
	}
	if (pf_blank != NULL) {
		FreeVec(pf_blank);
		pf_blank = NULL;
	}
	if (CyberGfxBase != NULL) {
		CloseLibrary(CyberGfxBase);
		CyberGfxBase = NULL;
	}
}

/* The screen, the bitmap and the context drawing into it. 1: the context is
 * open (and current); 0: nothing is left open, the caller opens the
 * library's own screen instead. */
/* the display database's BGRA32 mode of exactly w x h, as PanFlip_ListModes
 * finds them: BestModeID gave $50021303 for 1280 x 720 and 1920 x 1080
 * alike on VideoCore.card 1.5, so the modes the menu lists never opened
 * ("not applicable", the user, 2026-11-14). INVALID_ID: none. */
static ULONG FindMode(int w, int h)
{
	struct DimensionInfo dims;
	ULONG id = INVALID_ID;

	while ((id = NextDisplayInfo(id)) != INVALID_ID) {
		if (!IsCyberModeID(id) || GetCyberIDAttr(CYBRIDATTR_PIXFMT, id) != PIXFMT_BGRA32)
			continue;
		if (GetDisplayInfoData(NULL, (UBYTE *) &dims, sizeof(dims), DTAG_DIMS, id) == 0)
			continue;
		if (dims.Nominal.MaxX - dims.Nominal.MinX + 1 == w &&
		    dims.Nominal.MaxY - dims.Nominal.MinY + 1 == h)
			return id;
	}
	return INVALID_ID;
}

int PanFlip_Open(int w, int h)
{
	struct Rectangle clip;
	ULONG id;
	void *ctx;

	CyberGfxBase = OpenLibrary((CONST_STRPTR) "cybergraphics.library", 40);
	if (CyberGfxBase == NULL) {
		I_Printf("[video] own present: no cybergraphics.library\n");
		return 0;
	}
	id = FindMode(w, h);
	if (id == INVALID_ID)
		id = BestModeID(BIDTAG_NominalWidth, w, BIDTAG_NominalHeight, h, BIDTAG_Depth, 24, TAG_DONE);
	if (id == INVALID_ID || !IsCyberModeID(id) || GetCyberIDAttr(CYBRIDATTR_PIXFMT, id) != PIXFMT_BGRA32 ||
	    GetCyberIDAttr(CYBRIDATTR_WIDTH, id) != (ULONG) w || GetCyberIDAttr(CYBRIDATTR_HEIGHT, id) != (ULONG) h) {
		I_Printf("[video] own present: no %d x %d BGRA32 mode ($%08lx)\n", w, h, id);
		PanFlip_Close();
		return 0;
	}
	clip.MinX = 0;
	clip.MinY = 0;
	clip.MaxX = (WORD) (w - 1);
	clip.MaxY = (WORD) (h - 1);
	/* Without the mouse sprite where Picasso96API is there (P96SA_NoSprite):
	 * VideoCore.card 1.5's hardware pointer ignored the blank SetPointer
	 * while playing and showed through (the user, 2026-11-14), and the game
	 * draws no pointer of its own. Opened with the mode's depth and pixel
	 * format, closed with p96CloseScreen (memory picasso96-rtg-reference);
	 * without the library, intuition's screen as before. */
	pf_scr = NULL;
	P96Base = OpenLibrary((CONST_STRPTR) P96NAME, 2);
	if (P96Base != NULL) {
		pf_scr = p96OpenScreenTags(P96SA_DisplayID, id, P96SA_Width, w, P96SA_Height, 2 * h,
					   P96SA_Depth, p96GetModeIDAttr(id, P96IDA_DEPTH),
					   P96SA_RGBFormat, p96GetModeIDAttr(id, P96IDA_RGBFORMAT),
					   P96SA_DClip, (ULONG) &clip, P96SA_AutoScroll, FALSE,
					   P96SA_Quiet, TRUE, P96SA_ShowTitle, FALSE,
					   P96SA_Type, CUSTOMSCREEN, P96SA_Title, (ULONG) "Doom 64",
					   P96SA_NoSprite, TRUE, TAG_DONE);
		if (pf_scr != NULL)
			pf_p96screen = 1;
		else
			I_Printf("[video] own present: Picasso96's screen did not open, intuition's instead\n");
	}
	if (pf_scr == NULL)
		pf_scr = OpenScreenTags(NULL, SA_DisplayID, id, SA_Width, w, SA_Height, 2 * h,
					SA_DClip, (ULONG) &clip, SA_AutoScroll, FALSE, SA_Depth, 24,
					SA_Quiet, TRUE, SA_ShowTitle, FALSE, SA_Type, CUSTOMSCREEN,
					SA_Title, (ULONG) "Doom 64", TAG_DONE);
	if (pf_scr == NULL || pf_scr->RastPort.BitMap->Rows < (UWORD) (2 * h) ||
	    GetCyberMapAttr(pf_scr->RastPort.BitMap, CYBRMATTR_BPPIX) != 4) {
		I_Printf("[video] own present: the %d x %d screen did not open as it should\n", w, 2 * h);
		PanFlip_Close();
		return 0;
	}
	/* what the library allocates for itself (minigl gl.h,
	 * MGLCreateContextFromBitMap): 32 bits, displayable, the screen's friend */
	pf_off = AllocBitMap(w, h, 32, BMF_MINPLANES | BMF_DISPLAYABLE, pf_scr->RastPort.BitMap);
	pf_blank = (UWORD *) AllocVec(16, MEMF_CHIP | MEMF_CLEAR);
	/* the input window covers both halves: a click never lands outside it */
	pf_win = OpenWindowTags(NULL, WA_CustomScreen, (ULONG) pf_scr, WA_Left, 0, WA_Top, 0,
				WA_Width, w, WA_Height, 2 * h, WA_Backdrop, TRUE, WA_Borderless, TRUE,
				WA_Activate, TRUE, WA_RMBTrap, TRUE, WA_SimpleRefresh, TRUE,
				WA_NoCareRefresh, TRUE, WA_BackFill, (ULONG) LAYERS_NOBACKFILL,
				WA_IDCMP, 0, TAG_DONE);
	pf_pointer = 1;     /* a new window shows Intuition's pointer */
	if (pf_off == NULL || pf_blank == NULL || pf_win == NULL) {
		I_Printf("[video] own present: bitmap, pointer or window missing\n");
		PanFlip_Close();
		return 0;
	}
	ctx = mglCreateContextFromBitMap(pf_off);
	if (ctx == NULL) {
		I_Printf("[video] own present: the library gave no context for the bitmap\n");
		PanFlip_Close();
		return 0;
	}
	/* the sleep before the pan: a timer request of its own (without it the
	 * pan spins all the way, as before) */
	pf_tport = CreateMsgPort();
	pf_treq = pf_tport ? (struct timerequest *) CreateIORequest(pf_tport, sizeof(struct timerequest)) : NULL;
	if (pf_treq != NULL && OpenDevice((CONST_STRPTR) TIMERNAME, UNIT_MICROHZ, (struct IORequest *) pf_treq, 0) == 0)
		pf_topen = 1;
	else
		I_Printf("[video] own present: no timer for the sleep, the pan spins all the way\n");
	pf_w = w;
	pf_h = h;
	Pan(0);
	I_Printf("[video] own present: %d x %d screen, the display panned between its halves\n", w, 2 * h);
	return 1;
}

struct Window *PanFlip_Window(void)
{
	return pf_win;
}

int PanFlip_Active(void)
{
	return pf_scr != NULL;
}

/* The frame last drawn, from the bitmap the context draws into (pf_off,
 * ours, in the Pi's memory), as RGBA bytes with the rows from the bottom
 * as a texture's go (glCopyTexSubImage2D's order): w x h into rgba, stride
 * bytes a row (a padded texture's width x 4: no second copy). The wipes' capture: PiStorm3D 30's glCopyTexSubImage2D took
 * 16.9 s for the 2048 x 2048 texture of a 1920 x 1080 screen (MEASURED
 * 2026-11-14, the user: "a long pause before the melt, almost a minute").
 * Called after the frame's present (its render is done). 1: read. */
int PanFlip_ReadFrame(unsigned char *rgba, int w, int h, int stride)
{
	struct RastPort rp;
	int y;

	if (pf_off == NULL || CyberGfxBase == NULL || w > pf_w || h > pf_h || w <= 0 || h <= 0)
		return 0;
	InitRastPort(&rp);
	rp.BitMap = pf_off;
	for (y = 0; y < h; y++) {
		if (ReadPixelArray(rgba + (ULONG) y * (ULONG) stride, 0, 0, (UWORD) stride, &rp,
				0, (UWORD) (h - 1 - y), (UWORD) w, 1, RECTFMT_RGBA) == 0 && y == 0)
			return 0;
	}
	return 1;
}

/* after mglSwitchDisplay (which waits for the frame's render): the frame
 * into the half not on display, then the display onto it; without sync
 * into the half on display */
void PanFlip_Present(int sync)
{
	int target;

	/* No panning while Intuition's pointer is shown (the menus, the title:
	 * the game does not own the mouse). The pointer stays where it is in
	 * the screen while the view jumps between its halves, so with
	 * VideoCore.card 1.5's hardware pointer it flickered across the
	 * screen (the user, 2026-11-14). The frame goes into the half on
	 * display instead; behind a menu the game is paused, so nothing tears. */
	if (pf_pointer && !pf_p96screen)
		sync = 0;       /* (a screen without the sprite pans as always) */
	target = sync ? !pf_shown : pf_shown;
	struct timeval t0, t1, t2;
	unsigned long work = 0, blit, wait, frame;

	if (pf_sleep < 0)
		pf_sleep = Amiga_Tune('Y') ? 1 : 0;
	GetSysTime(&t0);
	if (pf_have_last) {
		work = UsSince(&pf_last, &t0);
		pf_work_sum += (double) work;
		if (work > pf_work_max)
			pf_work_max = work;
	}
	BltBitMap(pf_off, 0, 0, pf_scr->RastPort.BitMap, 0, target * pf_h, pf_w, pf_h, 0xC0, 0xFF, NULL);
	WaitBlit();
	GetSysTime(&t1);
	blit = UsSince(&t0, &t1);
	pf_blit_sum += (double) blit;
	pf_frames++;
	if (!sync) {
		pf_tear_frames++;
		pf_last = t1;
		pf_have_last = 1;
		return;
	}
	/* sleep until shortly before the predicted blank, then spin */
	if (pf_sleep && pf_topen && pf_have_last) {
		unsigned long since = UsSince(&pf_last, &t1);

		if (since + PF_MARGIN_US < pf_period) {
			unsigned long us = pf_period - PF_MARGIN_US - since;

			pf_treq->tr_node.io_Command = TR_ADDREQUEST;
			pf_treq->tr_time.tv_secs = 0;
			pf_treq->tr_time.tv_micro = us;
			DoIO((struct IORequest *) pf_treq);
			pf_slept++;
		}
	}
	Pan(target);
	GetSysTime(&t2);
	wait = UsSince(&t1, &t2);
	pf_wait_sum += (double) wait;
	if (wait > pf_wait_max)
		pf_wait_max = wait;
	if (pf_have_last) {
		frame = UsSince(&pf_last, &t2);
		if (frame > pf_period * 3 / 2) {
			if (work + blit > pf_period)
				pf_late++;
			else
				pf_missed++;
		} else if (frame > pf_period / 2) {
			/* the refresh, learnt: a slow average of the single-refresh
			 * frames (50 Hz and 60 Hz outputs alike) */
			pf_period = (pf_period * 15 + frame) / 16;
		}
	}
	pf_last = t2;
	pf_have_last = 1;
}

/* Options > Video > Screen Mode where Doom 64 opens the screen itself: the
 * display database's BGRA32 modes (the format V3D writes) between 5:4 and
 * 16:9, each size once. PiStorm3D 30's mglGetSupportedScreenModes lists
 * nothing. Returns how many (0: no cybergraphics.library). */
int PanFlip_ListModes(int *w, int *h, int max)
{
	struct Library *cgx = CyberGfxBase;
	struct DimensionInfo dims;
	ULONG id = INVALID_ID;
	int n = 0, i;

	if (cgx == NULL)
		CyberGfxBase = OpenLibrary((CONST_STRPTR) "cybergraphics.library", 40);
	if (CyberGfxBase == NULL)
		return 0;
	while (n < max && (id = NextDisplayInfo(id)) != INVALID_ID) {
		int mw, mh;
		float r;

		if (!IsCyberModeID(id) || GetCyberIDAttr(CYBRIDATTR_PIXFMT, id) != PIXFMT_BGRA32)
			continue;
		if (GetDisplayInfoData(NULL, (UBYTE *) &dims, sizeof(dims), DTAG_DIMS, id) == 0)
			continue;
		mw = dims.Nominal.MaxX - dims.Nominal.MinX + 1;
		mh = dims.Nominal.MaxY - dims.Nominal.MinY + 1;
		if (mw < 320 || mh < 200 || mw > 2048 || mh > 2048)
			continue;
		r = (float) mw / (float) mh;
		if (r < 1.2f || r > 1.9f)
			continue;
		for (i = 0; i < n && (w[i] != mw || h[i] != mh); i++)
			;
		if (i < n)
			continue;
		w[n] = mw;
		h[n] = mh;
		n++;
	}
	if (cgx == NULL && pf_scr == NULL) {
		CloseLibrary(CyberGfxBase);
		CyberGfxBase = NULL;
	}
	return n;
}

/* the game's pointer: none while playing, Intuition's otherwise */
void PanFlip_Pointer(int hide)
{
	if (pf_win == NULL)
		return;
	if (hide)
		SetPointer(pf_win, pf_blank, 1, 16, 0, 0);
	else
		ClearPointer(pf_win);
	pf_pointer = !hide;
}
