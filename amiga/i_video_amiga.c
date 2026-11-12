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
 * Test aid: the variable Doom64Shot=N reads frame N back before it is shown
 * and writes Doom64Shot-N.ppm (MiniGL's mglWriteShotPPM) into PROGDIR:, or
 * into the drawer Doom64ShotDir names (the hardware runner: RAM:), so no
 * screenshot from outside is needed while GL draws (memory
 * glquake-harness-traps: outside grabs during GL drawing hung the A4000D).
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

#include "SDL_opengl.h"

#include <exec/types.h>
#include <intuition/intuition.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>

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
 * path on both libraries); 640 x 480 as upstream. */
CVAR(v_width, 640);
CVAR(v_height, 480);
CVAR(v_windowed, 0);
CVAR(v_windowborderless, 0);
CVAR_CMD(v_vsync, 0) {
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
#define MAX_SHOTS 8
static long shot_frame = -2;    /* -2 unread, -1 none, else the count */
static long shot_list[MAX_SHOTS];
static char shot_dir[128] = "PROGDIR:";
static unsigned long swaps;

int Amiga_VideoOpen(void)
{
	return ctx_open;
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
		if (GetVar((CONST_STRPTR) "Doom64ShotDir", (STRPTR) name, sizeof(shot_dir) - 1, 0) > 0) {
			strcpy(shot_dir, name);
			if (shot_dir[strlen(shot_dir) - 1] != ':' && shot_dir[strlen(shot_dir) - 1] != '/')
				strcat(shot_dir, "/");
		}
	}
	swaps++;
	for (k = 0; k < shot_frame; k++) {
		if (swaps == (unsigned long) shot_list[k]) {
			snprintf(name, sizeof(name), "%sDoom64Shot-%ld.ppm", shot_dir, shot_list[k]);
			mglWriteShotPPM(name);
			I_Printf("[video] frame %ld written to %s\n", shot_list[k], name);
		}
	}
}

void Amiga_VideoSwap(void)
{
	if (ctx_open)
		mglSwitchDisplay();
}

static int TryContext(int w, int h)
{
	if (InWindow) {
		mglChooseWindowMode(GL_TRUE);
	} else {
		mglChooseWindowMode(GL_FALSE);
		mglChoosePixelDepth(16);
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

void I_InitScreen(void)
{
	int newwidth, newheight, p;
	int ok;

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

	ok = TryContext(video_width, video_height);
	if (!ok && !InWindow) {
		if (video_width != 640 || video_height != 480)
			ok = TryContext(640, 480);
		if (!ok && (video_width != 320 || video_height != 240))
			ok = TryContext(320, 240);
	}
	if (!ok) {
		I_Error("I_InitScreen: minigl.library gave no %s of %d x %d",
			InWindow ? "window" : "screen", video_width, video_height);
		return;
	}
	ctx_open = 1;
	video_ratio = (float) video_width / (float) video_height;

	/* The library opens its window without IDCMP; it is the input. */
	in_win = (struct Window *) mglGetInputWindowHandle();
	if (in_win == NULL)
		in_win = (struct Window *) mglGetWindowHandle();
	if (in_win != NULL) {
		Amiga_InputAttach(in_win);
		if (InWindow)
			SetWindowTitles(in_win, (CONST_STRPTR) "Doom 64", (CONST_STRPTR) ~0);
	} else {
		I_Printf("[video] the GL context has no window: no keyboard input\n");
	}

	mglEnableSync(v_vsync.value != 0.0f ? GL_TRUE : GL_FALSE);
	ProbeMirror();
	glClearColor(0, 0, 0, 0);
	glClear(GL_COLOR_BUFFER_BIT);
	mglSwitchDisplay();
	I_Printf("[video] %s, %d x %d %s\n", (const char *) glGetString(GL_RENDERER),
		video_width, video_height, InWindow ? "window" : "screen");
}

void Amiga_VideoShutdown(void)
{
	if (ctx_open) {
		Amiga_InputDetach();
		in_win = NULL;
		mglDeleteContext();
		ctx_open = 0;
	}
	if (mgl_open) {
		MiniGLClose();
		mgl_open = 0;
	}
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
}
