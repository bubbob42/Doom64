/*
 * loadscreen_amiga.c -- Doom 64 for AmigaOS: a loading screen while the
 * game starts and while a level loads.
 *
 * The user, 2026-11-14: "During load, doom shows a grey screen for a
 * longer period, so user does not know what's going on. Show some
 * animated progress text with information." The screen opens at I_Init,
 * before the game's files are read; then the WAD, every texture's and
 * picture's PNG (GL_InitTextures), the remaster's texts, the sound and
 * the renderer come, and later each level's map and textures -- all with
 * nothing drawn.
 *
 * Drawn with GL from the moment the screen is open: its own font texture,
 * made from the ROM's topaz 8 (nothing of the WAD needed), the step being
 * done with a spinner, a bar -- the share done where it is known (a
 * level's textures), else a block moving to and fro -- and the time so
 * far. At most ten frames a second, and nothing for loads shorter than
 * 0.3 s (a restart that keeps its textures). Before GL_Init the GL state
 * is left at GL's defaults; after it, the engine's state caches are kept
 * true (GL_SetState, GL_SetTextureUnit, GL_ResetTextures). The steps'
 * times go to the log ("[load] ..."). Doom64Tune=o: no loading screen.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include "doomdef.h"
#include "doomstat.h"
#include "i_system.h"
#include "i_video.h"
#include "gl_main.h"
#include "gl_texture.h"
#include "dgl.h"
#include "doom64_version.h"

#include <exec/types.h>
#include <graphics/gfx.h>
#include <graphics/text.h>
#include <graphics/rastport.h>
#include <proto/exec.h>
#include <proto/graphics.h>

#include <stdio.h>
#include <string.h>

void Amiga_VideoSwap(void);
int Amiga_GLStateBits(void);
extern int amiga_gl_ready;      /* gl_main.c: GL_Init has set the engine's GL state up */

#define LS_DELAY_MS   300       /* loads shorter than this show nothing */
#define LS_PERIOD_MS  100       /* at most ten frames a second */
#define LS_MAXSTEPS   16
#define LS_FONT_W     128       /* topaz 8: 16 x 6 glyphs, ' ' to DEL */
#define LS_FONT_H     64

static int ls_active;
static int ls_off = -1;         /* Doom64Tune=o */
static unsigned long ls_start, ls_step_start, ls_last_draw;
static char ls_title[48];
static char ls_step[64];
static int ls_done, ls_total;   /* ls_total 0: not known */
static unsigned long ls_frames, ls_draw_ms, ls_font_ms;
static dtexture ls_font;
static int ls_texoff;           /* frames drawn with texturing found off */
static struct {
	char name[40];
	unsigned long ms;
} ls_log[LS_MAXSTEPS];
static int ls_nlog;

/* the font texture: topaz 8 from the ROM, white glyphs on alpha 0 */
static int LS_MakeFont(void) {
	struct TextAttr ta;
	struct TextFont* tf;
	struct BitMap* bm;
	struct RastPort rp;
	byte* rgba;
	char ch;
	int c, x, y, i;

	ta.ta_Name = (STRPTR) "topaz.font";
	ta.ta_YSize = 8;
	ta.ta_Style = 0;
	ta.ta_Flags = FPF_ROMFONT;
	tf = OpenFont(&ta);
	if (tf == NULL) {
		return 0;
	}
	bm = AllocBitMap(LS_FONT_W, LS_FONT_H, 1, BMF_CLEAR, NULL);
	rgba = (byte*)malloc(LS_FONT_W * LS_FONT_H * 4);
	if (bm == NULL || rgba == NULL) {
		if (bm != NULL) {
			FreeBitMap(bm);
		}
		free(rgba);
		CloseFont(tf);
		return 0;
	}
	InitRastPort(&rp);
	rp.BitMap = bm;
	SetFont(&rp, tf);
	SetAPen(&rp, 1);
	SetDrMd(&rp, JAM1);
	for (c = 32; c < 128; c++) {
		i = c - 32;
		ch = (char)c;
		Move(&rp, (i % 16) * 8, (i / 16) * 8 + tf->tf_Baseline);
		Text(&rp, (STRPTR) &ch, 1);
	}
	WaitBlit();
	for (y = 0; y < LS_FONT_H; y++) {
		for (x = 0; x < LS_FONT_W; x++) {
			byte* p = rgba + (y * LS_FONT_W + x) * 4;

			p[0] = p[1] = p[2] = 0xff;
			p[3] = (y < 48 && ReadPixel(&rp, x, y)) ? 0xff : 0x00;
		}
	}
	FreeBitMap(bm);
	CloseFont(tf);

	dglGenTextures(1, &ls_font);
	dglBindTexture(GL_TEXTURE_2D, ls_font);
	dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, DGL_CLAMP);
	dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, DGL_CLAMP);
	/* real bytes, never NULL (PiStorm3D reads a NULL from address 0) */
	dglTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, LS_FONT_W, LS_FONT_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
	free(rgba);
	return 1;
}

/* a string at (x, y), glyphs s x 8 pixels */
static void LS_Text(int x, int y, const char* str, int s, byte r, byte g, byte b) {
	int c;
	float u, v;
	float x0, y0, x1, y1;
	const float du = 8.0f / LS_FONT_W;
	const float dv = 8.0f / LS_FONT_H;

	dglColor4ub(r, g, b, 0xff);
	dglBegin(GL_TRIANGLES);
	for (; *str; str++, x += 8 * s) {
		c = (unsigned char)*str;
		if (c < 33 || c > 127) {
			continue;
		}
		c -= 32;
		u = (float)(c % 16) * du;
		v = (float)(c / 16) * dv;
		x0 = (float)x;
		y0 = (float)y;
		x1 = x0 + 8.0f * s;
		y1 = y0 + 8.0f * s;
		dglTexCoord2f(u, v);           dglVertex3f(x0, y0, 0.0f);
		dglTexCoord2f(u + du, v);      dglVertex3f(x1, y0, 0.0f);
		dglTexCoord2f(u + du, v + dv); dglVertex3f(x1, y1, 0.0f);
		dglTexCoord2f(u, v);           dglVertex3f(x0, y0, 0.0f);
		dglTexCoord2f(u + du, v + dv); dglVertex3f(x1, y1, 0.0f);
		dglTexCoord2f(u, v + dv);      dglVertex3f(x0, y1, 0.0f);
	}
	dglEnd();
}

static void LS_TextCentred(int y, const char* str, int s, byte r, byte g, byte b) {
	LS_Text((video_width - (int)strlen(str) * 8 * s) / 2, y, str, s, r, g, b);
}

/* an untextured rectangle */
static void LS_Rect(int x, int y, int w, int h, byte r, byte g, byte b) {
	float x0 = (float)x, y0 = (float)y, x1 = (float)(x + w), y1 = (float)(y + h);

	dglColor4ub(r, g, b, 0xff);
	dglBegin(GL_TRIANGLES);
	dglVertex3f(x0, y0, 0.0f);
	dglVertex3f(x1, y0, 0.0f);
	dglVertex3f(x1, y1, 0.0f);
	dglVertex3f(x0, y0, 0.0f);
	dglVertex3f(x1, y1, 0.0f);
	dglVertex3f(x0, y1, 0.0f);
	dglEnd();
}

static int ls_depth, ls_scissor, ls_fog, ls_alphatest, ls_bits;

static void LS_StateBegin(void) {
	if (amiga_gl_ready) {
		ls_bits = Amiga_GLStateBits();
		/* unit 0 first, then 1 off, then 0 again (as r_wipe.c): the
		 * call returns at once -- enable and all -- for the unit it
		 * takes for current. In the other order a game started after
		 * the intro, whose last frame left unit 1 current with its env
		 * texture and combiner on, drew the text through unit 1:
		 * "the text around the progress bar is replaced by uniform
		 * blocks" (the user, 2026-11-18) */
		GL_SetTextureUnit(0, true);
		if (has_GL_ARB_multitexture) {
			GL_SetTextureUnit(1, false);
			GL_SetTextureUnit(0, true);
		}
		/* texturing on unit 0 and its mode set for certain, through the
		 * caches (off-on, other-modulate: each a real GL call, and the
		 * caches agree with GL afterwards) */
		GL_SetState(GLSTATE_TEXTURE0, 0);
		GL_SetState(GLSTATE_TEXTURE0, 1);
		GL_SetTextureMode(GL_REPLACE);
		GL_SetTextureMode(GL_MODULATE);
		GL_SetState(GLSTATE_BLEND, 1);
		GL_SetState(GLSTATE_CULL, 0);
	}
	else {
		dglEnable(GL_TEXTURE_2D);
		dglEnable(GL_BLEND);
		dglDisable(GL_CULL_FACE);
		dglTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
	}
	ls_depth = dglIsEnabled(GL_DEPTH_TEST);
	ls_scissor = dglIsEnabled(GL_SCISSOR_TEST);
	ls_fog = dglIsEnabled(GL_FOG);
	ls_alphatest = dglIsEnabled(GL_ALPHA_TEST);
	dglDisable(GL_DEPTH_TEST);
	dglDisable(GL_SCISSOR_TEST);
	dglDisable(GL_FOG);
	dglDisable(GL_ALPHA_TEST);
	dglBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	dglViewport(0, 0, video_width, video_height);
	dglMatrixMode(GL_PROJECTION);
	dglPushMatrix();
	dglLoadIdentity();
	dglOrtho(0, video_width, video_height, 0, -1, 1);
	dglMatrixMode(GL_MODELVIEW);
	dglPushMatrix();
	dglLoadIdentity();
}

static void LS_StateEnd(void) {
	dglMatrixMode(GL_PROJECTION);
	dglPopMatrix();
	dglMatrixMode(GL_MODELVIEW);
	dglPopMatrix();
	if (ls_depth) {
		dglEnable(GL_DEPTH_TEST);
	}
	if (ls_scissor) {
		dglEnable(GL_SCISSOR_TEST);
	}
	if (ls_fog) {
		dglEnable(GL_FOG);
	}
	if (ls_alphatest) {
		dglEnable(GL_ALPHA_TEST);
	}
	dglColor4ub(0xff, 0xff, 0xff, 0xff);
	if (amiga_gl_ready) {
		GL_SetState(GLSTATE_BLEND, (ls_bits >> GLSTATE_BLEND) & 1);
		GL_SetState(GLSTATE_CULL, (ls_bits >> GLSTATE_CULL) & 1);
		GL_ResetTextures();
		GL_ResetViewport();
	}
	else {
		/* GL's defaults, which GL_Init takes for granted */
		dglBindTexture(GL_TEXTURE_2D, 0);
		dglDisable(GL_TEXTURE_2D);
		dglDisable(GL_BLEND);
		dglBlendFunc(GL_ONE, GL_ZERO);
	}
}

static void LS_Draw(unsigned long now) {
	static const char spin[4] = { '|', '/', '-', '\\' };
	char line[96];
	int s, cx, y, bw, bh, bx, fill;
	unsigned long secs;

	if (ls_font == 0) {
		unsigned long t0 = Amiga_Ticks();

		if (!LS_MakeFont()) {
			return;
		}
		ls_font_ms += Amiga_Ticks() - t0;
	}
	s = video_height / 240;
	if (s < 1) {
		s = 1;
	}
	cx = video_width / 2;
	LS_StateBegin();
	if (!dglIsEnabled(GL_TEXTURE_2D)) {
		ls_texoff++;
	}
	dglClearColor(0.0f, 0.0f, 0.0f, 1.0f);
	dglClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
	dglBindTexture(GL_TEXTURE_2D, ls_font);

	y = video_height / 2 - 52 * s;
	LS_TextCentred(y, "DOOM 64", 2 * s, 0xc8, 0x20, 0x18);
	y += 20 * s;
	LS_TextCentred(y, ls_title, s, 0x90, 0x90, 0x90);

	y = video_height / 2 - 4 * s;
	snprintf(line, sizeof(line), "%s %c", ls_step, spin[(now / 120) % 4]);
	LS_TextCentred(y, line, s, 0xe0, 0xe0, 0xe0);

	secs = (now - ls_start) / 1000;
	if (ls_total > 0) {
		snprintf(line, sizeof(line), "%d of %d  -  %lu s", ls_done, ls_total, secs);
	}
	else {
		snprintf(line, sizeof(line), "%lu s", secs);
	}
	LS_TextCentred(video_height / 2 + 26 * s, line, s, 0x90, 0x90, 0x90);

	/* the bar */
	bw = 240 * s;
	if (bw > video_width * 4 / 5) {
		bw = video_width * 4 / 5;
	}
	bh = 6 * s;
	bx = cx - bw / 2;
	y = video_height / 2 + 12 * s;
	dglDisable(GL_TEXTURE_2D);
	LS_Rect(bx - s, y - s, bw + 2 * s, bh + 2 * s, 0x60, 0x60, 0x60);
	LS_Rect(bx, y, bw, bh, 0x10, 0x10, 0x10);
	if (ls_total > 0) {
		fill = (int)((long)bw * (ls_done > ls_total ? ls_total : ls_done) / ls_total);
		LS_Rect(bx, y, fill, bh, 0xb0, 0x18, 0x10);
	}
	else {
		/* a block going to and fro */
		int blk = bw / 5;
		int range = bw - blk;
		int t = (int)((now / 6) % (unsigned long)(2 * range));

		if (t > range) {
			t = 2 * range - t;
		}
		LS_Rect(bx + t, y, blk, bh, 0xb0, 0x18, 0x10);
	}
	dglEnable(GL_TEXTURE_2D);

	LS_StateEnd();
	Amiga_VideoSwap();
	ls_frames++;
}

static void LS_CloseStep(unsigned long now) {
	if (ls_step[0] && ls_nlog < LS_MAXSTEPS) {
		strncpy(ls_log[ls_nlog].name, ls_step, sizeof(ls_log[0].name) - 1);
		ls_log[ls_nlog].name[sizeof(ls_log[0].name) - 1] = 0;
		ls_log[ls_nlog].ms = now - ls_step_start;
		ls_nlog++;
	}
}

/* Doom64NewGameAt=<seconds> (a test aid): that long on the title screen,
 * a new game starts (MAP01, medium) -- as Options' New Game, without the
 * menu's keys (test/auto/LoadAfterIntro) */
int Amiga_TitleNewGame(void) {
	static int at = -1, tics, done;

	if (at < 0) {
		at = Amiga_EnvInt("Doom64NewGameAt", 0) * TICRATE;
	}
	if (at == 0 || done) {
		return 0;
	}
	if (++tics < at) {
		return 0;
	}
	done = 1;
	I_Printf("[load] Doom64NewGameAt: a new game from the title screen\n");
	return 1;
}

void Amiga_LoadBegin(const char* title) {
	if (ls_off < 0) {
		ls_off = Amiga_Tune('o');
	}
	ls_active = 1;
	ls_start = ls_step_start = Amiga_Ticks();
	ls_last_draw = 0;
	ls_frames = 0;
	ls_draw_ms = 0;
	ls_font_ms = 0;
	ls_nlog = 0;
	ls_step[0] = 0;
	ls_done = ls_total = 0;
	strncpy(ls_title, title, sizeof(ls_title) - 1);
	ls_title[sizeof(ls_title) - 1] = 0;
}

void Amiga_LoadTick(void) {
	unsigned long now;

	if (!ls_active || ls_off || !Amiga_VideoOpen()) {
		return;
	}
	now = Amiga_Ticks();
	if (now - ls_start < LS_DELAY_MS || now - ls_last_draw < LS_PERIOD_MS) {
		return;
	}
	ls_last_draw = now;
	LS_Draw(now);
	ls_draw_ms += Amiga_Ticks() - now;
}

void Amiga_LoadStep(const char* what) {
	unsigned long now;

	if (!ls_active) {
		return;
	}
	now = Amiga_Ticks();
	LS_CloseStep(now);
	strncpy(ls_step, what, sizeof(ls_step) - 1);
	ls_step[sizeof(ls_step) - 1] = 0;
	ls_step_start = now;
	ls_done = ls_total = 0;
	ls_last_draw = 0;       /* the new step at once (if the load is long enough) */
	Amiga_LoadTick();
}

void Amiga_LoadProgress(int done, int total) {
	if (!ls_active) {
		return;
	}
	ls_done = done;
	ls_total = total;
	Amiga_LoadTick();
}

void Amiga_LoadEnd(void) {
	unsigned long now;
	char line[768];
	int i, n;

	if (!ls_active) {
		return;
	}
	now = Amiga_Ticks();
	LS_CloseStep(now);
	ls_active = 0;
	if (ls_font != 0) {
		dglDeleteTextures(1, &ls_font);
		ls_font = 0;
		if (amiga_gl_ready) {
			GL_ResetTextures();
		}
	}
	n = snprintf(line, sizeof(line), "[load] %s: %lu ms (%lu frames shown, drawn in %lu ms, the font %lu%s)",
		ls_title, now - ls_start, ls_frames, ls_draw_ms, ls_font_ms,
		ls_texoff ? "; TEXTURING WAS OFF" : "");
	ls_texoff = 0;
	for (i = 0; i < ls_nlog && n < (int)sizeof(line) - 1; i++) {
		n += snprintf(line + n, sizeof(line) - n, "%s %s %lu ms", i ? ";" : " --", ls_log[i].name,
			ls_log[i].ms);
	}
	I_Printf("%s\n", line);
}
