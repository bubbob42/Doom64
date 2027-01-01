/*
 * i_video_amiga.c -- Doom 64 for AmigaOS: the video layer on minigl.library.
 *
 * Replaces src/engine/i_video.c (SDL3). The GL context is a MiniGL
 * context: a screen of its own (v_windowed 0, the default here) or a window
 * on the Workbench (v_windowed 1, -window). minigl.library is opened with
 * the first context and closed at exit.
 *
 * A fullscreen size the library cannot open falls back to 640 x 480, then
 * 320 x 240; the cvars follow, so the engine's viewport matches.
 *
 * Options > Video applies a new screen mode, depth, buffer count or the
 * window at once (Amiga_VideoApply): after the frame's present the context
 * is deleted and a new one opened, minigl.library staying open (as GLTron's
 * "restart video"). Texture objects die with the old context, so the engine
 * deletes them first (GL_ReleaseTextures), GL_Init sets the new context's
 * state, and in a level R_PrecacheLevel uploads its textures again at once
 * (the rest as they are next bound). A mode that does not open falls back
 * to the one that ran.
 *
 * Test aid: the variable Doom64Shot=N reads frame N back before it is shown
 * and writes Doom64Shot-N.ppm (MiniGL's mglWriteShotPPM) into PROGDIR:, or
 * into the drawer Doom64ShotDir names (the hardware runner: RAM:), so no
 * screenshot from outside is needed while GL draws (memory
 * glquake-harness-traps: outside grabs during GL drawing hung the A4000D).
 * Doom64ShotMenu=1 writes Doom64Shot-menu-N.ppm 15 frames after each time
 * a menu opens (up to four): the menu after a level restart, whose frame
 * number nobody can know beforehand.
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
#include "con_console.h"
#include "con_cvar.h"
#include "gl_main.h"
#include "r_main.h"

#include "SDL_opengl.h"

#include <exec/types.h>
#include <intuition/intuition.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <dos/var.h>
#include <proto/intuition.h>
#include <proto/graphics.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* i_video.c's globals, as the engine expects them */
SDL_Window *window = NULL;
SDL_Surface *screen = NULL;
SDL_GLContext glContext = NULL;
float display_scale = 1.0f;
int video_width;
int video_height;
float video_ratio;
boolean window_focused = true;
float mouse_x = 0.0f;
float mouse_y = 0.0f;

/* Fullscreen by default on the Amiga (a screen of its own is the fast
 * path on both libraries); 640 x 480 as upstream.
 *
 * No tearing by default (the user, 2026-11-13: "a big issue"): vertical
 * sync on (v_vsync) and, since 2026-11-14, three buffers panned
 * (v_buffers 3, v_flip pan: ScrollVPort, GLQuake for R200's default; the
 * user: "yes"). MEASURED on the A4000D, RadeonGL 0.14, the MAP01 tour:
 * off 53.5 fps, ScrollVPort 53.2, vsync with 2 buffers 49.4,
 * ChangeScreenBuffer 27.6 (RadeonGL 0.12: off 47.2, 2 buffers 44.7,
 * panned 41.9, v_vsync 2 28.8 -- panning is fast from 0.14 on).
 *   PiStorm3D 30: two or three buffers flip with ChangeScreenBuffer, which
 *     waits for a blank (needs VideoCore.card 2.0 or newer, else it stays
 *     single-buffered: drawn straight into the screen on display, no sync);
 *     mglEnableSync is ignored there with buffers (it would sync twice).
 *   RadeonGL 0.11: draws into a back buffer and copies it onto the screen;
 *     with sync the copy waits in the ring for the beam to leave the
 *     screen. 0.12 copies in bands from the top down (no torn wedge at the
 *     top), and with three buffers pans a screen three times as tall
 *     instead (RadeonGLBuffers=2 keeps the copy).
 * Both are read when the screen opens; v_vsync also switches live. Change
 * them for a run with -setvars v_vsync 0 v_buffers 1.
 *
 * v_vsync 2: each frame waits until it is on screen (glFinish after the
 * present: RadeonGL's runs the synced copy before it returns). A frame then
 * takes a whole number of refreshes -- where the game cannot keep up with
 * the refresh (the A4000D, ~47 fps on 60 Hz) a steady 30 instead of frames
 * shown for one refresh and two by turns (judder). v_vsync 1 lets the CPU
 * go on with the next frame while the copy waits for the beam (the higher
 * rate). The PiStorm's own present always waits (panflip_amiga.c). */

CVAR(v_width, 640);
CVAR(v_height, 480);
CVAR(v_windowed, 0);
CVAR(v_windowborderless, 0);
CVAR(v_buffers, 3);
/* Three buffers on RadeonGL: how the library switches them -- "pan" (the
 * screen three times as tall, ScrollVPort; fast and tear-free from RadeonGL
 * 0.14) or "csb" (ChangeScreenBuffer) -- handed over as the variable
 * RadeonGLFlip, set LOCAL before the screen opens (GLQuake for R200's
 * SetFlipVar) and put back at the end. Libraries without it ignore it. */
CVAR(v_flip, pan);
static int flip_had = -1;       /* -1 untouched, 0 there was none, 1 flip_old */
static char flip_old[16];
static char open_flip[8];
/* PiStorm3D without a synced flip (VideoCore.card below 2.0): Doom 64
 * presents itself on a screen of its own (amiga/panflip_amiga.c) */
CVAR(v_panflip, 1);
/* walls and flats kept on the card (worldstat_amiga.c; RadeonGL only) */
CVAR_EXTERNAL(r_cardworld);
/* the screen's depth asked of the library: 16 or 32 (Options > Video >
 * Screen Depth, from the next start; a size without a 32-bit mode gets 16) */
CVAR(v_depth, 16);
CVAR_CMD(v_vsync, 1) {
	if (Amiga_VideoOpen())
		mglEnableSync(cvar->value != 0.0f ? GL_TRUE : GL_FALSE);
}

int amiga_mirror_wrap = GL_MIRRORED_REPEAT;

static int mgl_open;
static int ctx_open;

/* does the library take GL_MIRRORED_REPEAT? (on the default texture) */
static void ProbeMirror(void)
{
	while (glGetError() != GL_NO_ERROR)
		;
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_MIRRORED_REPEAT);
	if (glGetError() == GL_NO_ERROR) {
		amiga_mirror_wrap = GL_MIRRORED_REPEAT;
	} else {
		amiga_mirror_wrap = GL_REPEAT;
		I_Printf("[video] the library refuses GL_MIRRORED_REPEAT: mirrored walls repeat\n");
	}
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
}
static struct Window *in_win;
/* what the running context was opened with (Amiga_VideoApply compares) */
static int open_depth, open_buffers;
static float open_wincvar;
static int restart_pending;
/* test aid: Doom64Restart=frame,w,h[,frame,w,h...] opens the screen anew
 * at those frames (FS-UAE autotest LevelRestart, hardware runs) */
#define MAX_RESTARTS 4
static long rs_frame[MAX_RESTARTS], rs_w[MAX_RESTARTS], rs_h[MAX_RESTARTS];
static int rs_n;
#define MAX_SHOTS 8
static long shot_frame = -2;    /* -2 unread, -1 none, else the count */
static int shot_menu;           /* Doom64ShotMenu: shots of an opened menu */
static int shot_menu_frames;
static int shot_menu_n;
static long shot_list[MAX_SHOTS];
static char shot_dir[128] = "PROGDIR:";
static unsigned long swaps;

int Amiga_VideoOpen(void)
{
	return ctx_open;
}

/* frames presented since the start (mglSwitchDisplay calls: RadeonGL's
 * frame count for RadeonGLDump) */
unsigned long Amiga_VideoFrames(void)
{
	return swaps;
}

struct Window *Amiga_VideoWindow(void)
{
	return ctx_open ? in_win : NULL;
}

/* called by I_FinishUpdate (i_input_amiga.c) before the swap */
void Amiga_VideoBeforeSwap(void)
{
	char buf[96], name[160];
	int k;

	if (shot_frame == -2) {
		shot_frame = -1;
		/* Doom64Shot=N or N,M,... (up to MAX_SHOTS frames) */
		if (GetVar((CONST_STRPTR) "Doom64Shot", (STRPTR) buf, sizeof(buf), 0) > 0) {
			char *p = buf;

			shot_frame = 0;
			while (*p && shot_frame < MAX_SHOTS) {
				long v = strtol(p, &p, 10);

				if (v > 0)
					shot_list[shot_frame++] = v;
				while (*p && (*p < '0' || *p > '9'))
					p++;
			}
		}
		if (GetVar((CONST_STRPTR) "Doom64Restart", (STRPTR) buf, sizeof(buf), 0) > 0) {
			char *p = buf;

			while (*p && rs_n < MAX_RESTARTS) {
				long v[3];
				int k2;

				for (k2 = 0; k2 < 3; k2++) {
					while (*p && (*p < '0' || *p > '9'))
						p++;
					v[k2] = strtol(p, &p, 10);
				}
				if (v[0] > 0 && v[1] >= 320 && v[2] >= 200) {
					rs_frame[rs_n] = v[0];
					rs_w[rs_n] = v[1];
					rs_h[rs_n] = v[2];
					rs_n++;
				}
			}
		}
		shot_menu = GetVar((CONST_STRPTR) "Doom64ShotMenu", (STRPTR) buf, sizeof(buf), 0) > 0;
		if (GetVar((CONST_STRPTR) "Doom64ShotDir", (STRPTR) name, sizeof(shot_dir) - 1, 0) > 0) {
			strcpy(shot_dir, name);
			if (shot_dir[strlen(shot_dir) - 1] != ':' && shot_dir[strlen(shot_dir) - 1] != '/')
				strcat(shot_dir, "/");
		}
	}
	swaps++;
	for (k = 0; k < rs_n; k++) {
		if (swaps == (unsigned long) rs_frame[k]) {
			I_Printf("[video] Doom64Restart: frame %ld, %ld x %ld, at %lu ms\n", rs_frame[k], rs_w[k],
				 rs_h[k], Amiga_Ticks());
			CON_CvarSetValue(v_width.name, (float) rs_w[k]);
			CON_CvarSetValue(v_height.name, (float) rs_h[k]);
			Amiga_VideoApply();
		}
	}
	if (shot_menu) {
		if (!menuactive) {
			shot_menu_frames = 0;
		}
		else if (++shot_menu_frames == 15 && shot_menu_n < 4) {
			snprintf(name, sizeof(name), "%sDoom64Shot-menu-%d.ppm", shot_dir, ++shot_menu_n);
			mglWriteShotPPM(name);
			I_Printf("[video] the open menu (frame %lu) written to %s\n", swaps, name);
		}
	}
	for (k = 0; k < shot_frame; k++) {
		if (swaps == (unsigned long) shot_list[k]) {
			snprintf(name, sizeof(name), "%sDoom64Shot-%ld.ppm", shot_dir, shot_list[k]);
			mglWriteShotPPM(name);
			I_Printf("[video] frame %ld written to %s\n", shot_list[k], name);
		}
	}
}

static void VideoRestart(void);

void Amiga_VideoSwap(void)
{
	if (!ctx_open)
		return;
	mglSwitchDisplay();
	if (PanFlip_Active())
		PanFlip_Present(v_vsync.value != 0.0f);
	else if (v_vsync.value >= 2.0f)
		glFinish();     /* v_vsync 2: wait until this frame is on screen */
	/* between frames: nothing is half drawn, no vertices are pending */
	if (restart_pending) {
		restart_pending = 0;
		VideoRestart();
	}
}

void Amiga_VideoPointer(int hide)
{
	if (PanFlip_Active())
		PanFlip_Pointer(hide);
	else if (hide)
		mglSetPointer();        /* MiniGL's empty pointer */
	else
		mglClearPointer();
}

/* in a window on the Workbench (not a screen of its own) */
int Amiga_VideoInWindow(void)
{
	return InWindow;
}

static void SetFlipVar(void)
{
	if (flip_had < 0)
		flip_had = (GetVar((CONST_STRPTR) "RadeonGLFlip", (STRPTR) flip_old, sizeof(flip_old),
				   GVF_LOCAL_ONLY) > 0) ? 1 : 0;
	SetVar((CONST_STRPTR) "RadeonGLFlip",
	       (CONST_STRPTR) (dstricmp(v_flip.string, "csb") == 0 ? "csb" : "pan"), -1, GVF_LOCAL_ONLY);
}

static void FlipVarBack(void)
{
	if (flip_had == 1)
		SetVar((CONST_STRPTR) "RadeonGLFlip", (CONST_STRPTR) flip_old, -1, GVF_LOCAL_ONLY);
	else if (flip_had == 0)
		DeleteVar((CONST_STRPTR) "RadeonGLFlip", GVF_LOCAL_ONLY);
	flip_had = -1;
}

static int TryContext(int w, int h)
{
	if (InWindow) {
		mglChooseWindowMode(GL_TRUE);
	} else {
		int nb = (int) v_buffers.value;

		if (nb >= 3)
			SetFlipVar();
		mglChooseWindowMode(GL_FALSE);
		mglChoosePixelDepth(v_depth.value >= 32.0f ? 32 : 16);
		mglChooseNumberOfBuffers(nb < 1 ? 1 : nb > 3 ? 3 : nb);
	}
	/* EX+ draws its world in batches of up to a few thousand vertices
	 * (r_drawlist.c); 4096 as GLQuake and GLTron ask for */
	mglChooseVertexBufferSize(4096);
	if (!mglCreateContext(0, 0, w, h))
		return 0;
	if (w != video_width || h != video_height) {
		I_Printf("[video] %d x %d did not open, using %d x %d\n", video_width, video_height, w, h);
		video_width = w;
		video_height = h;
		CON_CvarSetValue(v_width.name, (float) w);
		CON_CvarSetValue(v_height.name, (float) h);
	}
	return 1;
}

/* Options > Video > Screen Mode (m_menu.c), as GLQuake's Video Modes page:
 * the library's screen modes (mglGetSupportedScreenModes) between 5:4 and
 * 16:9 (half-height modes such as 640 x 200 would squash the picture),
 * each size once, sorted by width, then height; a library without the call
 * gets the common sizes. */
static int *ml_w, *ml_h, ml_n, ml_max;

static GLboolean CollectMode(MGLScreenMode *m)
{
	float r;
	int i;

	if (ml_n >= ml_max)
		return GL_TRUE;         /* enough: stop */
	if (m->width < 320 || m->height < 200 || m->width > 2048 || m->height > 2048)
		return GL_FALSE;
	r = (float) m->width / (float) m->height;
	if (r < 1.2f || r > 1.9f)
		return GL_FALSE;
	for (i = 0; i < ml_n; i++) {
		if (ml_w[i] == m->width && ml_h[i] == m->height)
			return GL_FALSE;
	}
	ml_w[ml_n] = m->width;
	ml_h[ml_n] = m->height;
	ml_n++;
	return GL_FALSE;
}

int Amiga_VideoModes(int *w, int *h, int max)
{
	static const short common[][2] = { {320, 240}, {400, 300}, {512, 384}, {640, 400}, {640, 480},
					   {800, 600}, {1024, 768}, {1280, 720}, {1280, 1024} };
	int i, j;

	ml_w = w;
	ml_h = h;
	ml_n = 0;
	ml_max = max;
	if (PanFlip_Active())
		ml_n = PanFlip_ListModes(w, h, max);   /* the screens Doom 64 opens itself */
	else if (mgl_open)
		mglGetSupportedScreenModes(CollectMode);
	if (ml_n == 0) {
		for (i = 0; i < (int) (sizeof(common) / sizeof(common[0])) && i < max; i++) {
			w[i] = common[i][0];
			h[i] = common[i][1];
		}
		ml_n = i;
	}
	for (i = 1; i < ml_n; i++) {    /* by width, then height */
		int tw = w[i], th = h[i];

		for (j = i; j > 0 && (w[j - 1] > tw || (w[j - 1] == tw && h[j - 1] > th)); j--) {
			w[j] = w[j - 1];
			h[j] = h[j - 1];
		}
		w[j] = tw;
		h[j] = th;
	}
	return ml_n;
}

/* Options > Video > Display Sync: 0 off, 1 vsync (two buffers), 2 steady
 * (v_vsync 2: each frame waits until it is shown), 3 ScrollVPort (three
 * buffers, the screen panned: v_flip pan), 4 ChangeScreenBuffer (three
 * buffers, v_flip csb) -- GLQuake for R200's choices */
int Amiga_SyncMode(void)
{
	if (v_vsync.value == 0.0f)
		return 0;
	if (v_vsync.value >= 2.0f)
		return 2;
	if (v_buffers.value >= 3.0f)
		return dstricmp(v_flip.string, "csb") == 0 ? 4 : 3;
	return 1;
}

void Amiga_SetSyncMode(int mode)
{
	CON_CvarSetValue(v_buffers.name, mode >= 3 ? 3.0f : 2.0f);
	if (mode >= 3)
		CON_CvarSet(v_flip.name, mode == 4 ? "csb" : "pan");
	CON_CvarSetValue(v_vsync.name, mode == 0 ? 0.0f : mode == 2 ? 2.0f : 1.0f);
}

/* the size and depth the screen runs at now (the menu's "Running:" line) */
void Amiga_VideoRunning(int *w, int *h, int *depth)
{
	struct Window *win = Amiga_VideoWindow();

	*w = video_width;
	*h = video_height;
	*depth = (win != NULL && win->WScreen != NULL &&
		  GetBitMapAttr(win->WScreen->RastPort.BitMap, BMA_DEPTH) > 16) ? 32 : 16;
}

/* -setvars is read by D_Init, after I_Init has opened the screen: the
 * video cvars among its pairs are applied here already, so that
 * -setvars v_buffers 1 v_vsync 0 counts for the screen it opens */
static void EarlyVideoSetVars(void)
{
	int p = M_CheckParm("-setvars");

	if (!p)
		return;
	for (p++; p + 1 < myargc && myargv[p][0] != '-'; p += 2) {
		if (strncmp(myargv[p], "v_", 2) == 0)
			CON_CvarSet(myargv[p], myargv[p + 1]);
	}
}

static void CloseContext(void)
{
	if (ctx_open) {
		Amiga_InputDetach();
		in_win = NULL;
		mglDeleteContext();
		ctx_open = 0;
	}
	/* the own present's screen and bitmap after the context drawing into it */
	PanFlip_Close();
}

/* a context of video_width x video_height (the cvars follow a fallback):
 * then alt_w x alt_h (the mode that ran before, alt_w 0 for none), then on
 * a screen 640 x 480 and 320 x 240 */
static int OpenContext(int alt_w, int alt_h)
{
	int ok = 0;

	if (!InWindow && v_panflip.value != 0.0f && PanFlip_Wanted()) {
		mglChooseVertexBufferSize(4096);
		ok = PanFlip_Open(video_width, video_height);
		if (!ok && alt_w > 0 && (alt_w != video_width || alt_h != video_height)) {
			ok = PanFlip_Open(alt_w, alt_h);
			if (ok) {
				I_Printf("[video] %d x %d did not open, using %d x %d\n", video_width, video_height,
					 alt_w, alt_h);
				video_width = alt_w;
				video_height = alt_h;
				CON_CvarSetValue(v_width.name, (float) alt_w);
				CON_CvarSetValue(v_height.name, (float) alt_h);
			}
		}
	}
	if (!ok)
		ok = TryContext(video_width, video_height);
	if (!ok && alt_w > 0 && (alt_w != video_width || alt_h != video_height))
		ok = TryContext(alt_w, alt_h);
	if (!ok && !InWindow) {
		if (video_width != 640 || video_height != 480)
			ok = TryContext(640, 480);
		if (!ok && (video_width != 320 || video_height != 240))
			ok = TryContext(320, 240);
	}
	if (!ok)
		return 0;
	ctx_open = 1;
	video_ratio = (float) video_width / (float) video_height;
	open_depth = v_depth.value >= 32.0f ? 32 : 16;
	open_buffers = (int) v_buffers.value;
	strncpy(open_flip, v_flip.string, sizeof(open_flip) - 1);
	open_wincvar = v_windowed.value;

	/* The library opens its window without IDCMP; it is the input (with
	 * the own present: Doom 64's window on its own screen). */
	if (PanFlip_Active()) {
		in_win = PanFlip_Window();
	} else {
		in_win = (struct Window *) mglGetInputWindowHandle();
		if (in_win == NULL)
			in_win = (struct Window *) mglGetWindowHandle();
	}
	if (in_win != NULL) {
		Amiga_InputAttach(in_win);
		if (InWindow)
			SetWindowTitles(in_win, (CONST_STRPTR) "Doom 64", (CONST_STRPTR) ~0);
	} else {
		I_Printf("[video] the GL context has no window: no keyboard input\n");
	}

	mglEnableSync(v_vsync.value != 0.0f ? GL_TRUE : GL_FALSE);
	if (PanFlip_Active())
		I_Printf("[video] vertical sync %s, own present (two halves of one screen)\n",
			 v_vsync.value != 0.0f ? "on" : "off");
	else
		I_Printf("[video] vertical sync %s, %d buffer(s) asked for\n", v_vsync.value != 0.0f ? "on" : "off",
			 InWindow ? 1 : (int) v_buffers.value);
	ProbeMirror();
	glClearColor(0, 0, 0, 0);
	glClear(GL_COLOR_BUFFER_BIT);
	mglSwitchDisplay();
	I_Printf("[video] %s, %d x %d %s\n", (const char *) glGetString(GL_RENDERER),
		video_width, video_height, InWindow ? "window" : "screen");
	return 1;
}

/* Options > Video (m_menu.c) after a change: when the screen asked for is
 * not the one running -- another size, the window toggled, or (on the
 * library's own screen) another depth or buffer count -- it is opened anew
 * after this frame */
void Amiga_VideoApply(void)
{
	int depth = v_depth.value >= 32.0f ? 32 : 16;

	if (!ctx_open)
		return;
	if ((int) v_width.value != video_width || (int) v_height.value != video_height ||
	    v_windowed.value != open_wincvar ||
	    (!PanFlip_Active() && !InWindow && (depth != open_depth || (int) v_buffers.value != open_buffers ||
	     (open_buffers >= 3 && dstricmp(v_flip.string, open_flip) != 0))))
		restart_pending = 1;
}

static void VideoRestart(void)
{
	int old_w = video_width, old_h = video_height;
	unsigned long t0 = Amiga_Ticks();

	GL_ReleaseTextures();   /* while the old context is current */
	CloseContext();
	if (v_windowed.value != open_wincvar)
		InWindow = v_windowed.value != 0.0f;    /* else -window / -fullscreen stay */
	video_width = (int) v_width.value;
	video_height = (int) v_height.value;
	if (!OpenContext(old_w, old_h)) {
		I_Error("Amiga_VideoRestart: minigl.library gave no %s of %d x %d",
			InWindow ? "window" : "screen", video_width, video_height);
		return;
	}
	GL_Init();
	Amiga_DglNewContext();
	Amiga_WorldStatContext();
	I_Printf("[video] opened anew in %lu ms\n", Amiga_Ticks() - t0);
	/* the level's textures and sprites uploaded at once, as at the level's
	 * start: decoded in the frames instead, they cost the next 10-15 s of
	 * play about a third of the frame rate (A4000D, 2026-11-13: 34 against
	 * 48 fps; the profile was PNG decoding) */
	if (gamestate == GS_LEVEL) {
		t0 = Amiga_Ticks();
		R_PrecacheLevel();
		I_Printf("[video] the level's textures uploaded again in %lu ms\n", Amiga_Ticks() - t0);
		Amiga_MemLog("after the screen change");
	}
}

void I_InitScreen(void)
{
	int newwidth, newheight, p;

	EarlyVideoSetVars();
	InWindow = (int) v_windowed.value;
	InWindowBorderless = (int) v_windowborderless.value;
	video_width = (int) v_width.value;
	video_height = (int) v_height.value;

	if (M_CheckParm("-window"))
		InWindow = 1;
	if (M_CheckParm("-fullscreen"))
		InWindow = 0;

	newwidth = newheight = 0;
	p = M_CheckParm("-width");
	if (p && p < myargc - 1)
		newwidth = datoi(myargv[p + 1]);
	p = M_CheckParm("-height");
	if (p && p < myargc - 1)
		newheight = datoi(myargv[p + 1]);
	if (newwidth && newheight) {
		video_width = newwidth;
		video_height = newheight;
		CON_CvarSetValue(v_width.name, (float) video_width);
		CON_CvarSetValue(v_height.name, (float) video_height);
	}

	usingGL = false;

	if (ctx_open)
		Amiga_VideoShutdown();
	if (!mgl_open) {
		if (!MiniGLOpen()) {
			I_Error("I_InitScreen: minigl.library %d did not open", MINIGL_VERSION);
			return;
		}
		mgl_open = 1;
	}

	if (!OpenContext(0, 0)) {
		I_Error("I_InitScreen: minigl.library gave no %s of %d x %d",
			InWindow ? "window" : "screen", video_width, video_height);
		return;
	}
}

void Amiga_VideoShutdown(void)
{
	restart_pending = 0;
	CloseContext();
	if (mgl_open) {
		MiniGLClose();
		mgl_open = 0;
	}
	FlipVarBack();
}

void I_ShutdownVideo(void)
{
	Amiga_VideoShutdown();
}

void I_InitVideo(void)
{
	I_StartTic();
	I_InitScreen();
}

void V_RegisterCvars(void)
{
	CON_CvarRegister(&v_width);
	CON_CvarRegister(&v_height);
	CON_CvarRegister(&v_windowed);
	CON_CvarRegister(&v_windowborderless);
	CON_CvarRegister(&v_vsync);
	CON_CvarRegister(&v_buffers);
	CON_CvarRegister(&v_flip);
	CON_CvarRegister(&v_panflip);
	CON_CvarRegister(&r_cardworld);
	CON_CvarRegister(&v_depth);
}
