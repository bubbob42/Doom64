// Emacs style mode select   -*- C -*-
//-----------------------------------------------------------------------------
//
// Copyright(C) 1997 Midway Home Entertainment, Inc
// Copyright(C) 2007-2012 Samuel Villarreal
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program; if not, write to the Free Software
// Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA
// 02111-1307, USA.
//
//-----------------------------------------------------------------------------
//
// DESCRIPTION: Endlevel wipe FX.
//
//-----------------------------------------------------------------------------

#include "doomdef.h"
#include "r_wipe.h"
#include "r_local.h"
#include "st_stuff.h"
#include "m_fixed.h"
#include "z_zone.h"
#include "i_system.h"
#include "m_random.h"
#include "gl_texture.h"
#include "doomstat.h"

void M_ClearMenus(void);    // from m_menu.c

static dtexture wipeMeltTexture = 0;
static int wipeFadeAlpha = 0;

//
// WIPE_DisplayScreen
//

static void WIPE_RefreshDelay(void) {
	int starttime = I_GetTime();
	int tics = 0;

	do {
		tics = I_GetTime() - starttime;
		//
		// don't bash the CPU
		//
		I_Sleep(1);
	} while (!tics);
}

//
// WIPE_FadeScreen
//

void WIPE_FadeScreen(int fadetics) {
	int padw, padh;
	vtx_t v[4];
	float left, right, top, bottom;

	allowmenu = false;

	wipeFadeAlpha = 0xff;
	wipeMeltTexture = GL_ScreenToTexture();

	padw = GL_PadTextureDims(video_width);
	padh = GL_PadTextureDims(video_height);

	GL_SetState(GLSTATE_BLEND, 1);
	dglEnable(GL_TEXTURE_2D);

	//
	// setup vertex coordinates for plane
	//
	left = (float)(ViewWindowX * ViewWidth / video_width);
	right = left + (SCREENWIDTH * ViewWidth / video_width);
	top = (float)(ViewWindowY * ViewHeight / video_height);
	bottom = top + (SCREENHEIGHT * ViewHeight / video_height);

	v[0].x = v[2].x = left;
	v[1].x = v[3].x = right;
	v[0].y = v[1].y = top;
	v[2].y = v[3].y = bottom;

	v[0].z = v[1].z = v[2].z = v[3].z = 0.0f;

	v[0].tu = v[2].tu = 0.0f;
	v[1].tu = v[3].tu = (float)video_width / (float)padw;
	v[0].tv = v[1].tv = (float)video_height / (float)padh;
	v[2].tv = v[3].tv = 0.0f;

	dglBindTexture(GL_TEXTURE_2D, wipeMeltTexture);

	//
	// begin fade out
	//
	while (wipeFadeAlpha > 0) {
		rcolor color;

		//
		// clear frame
		//
		GL_ClearView(0xFF000000);

		if (wipeFadeAlpha < 0) {
			wipeFadeAlpha = 0;
		}

		//
		// display screen overlay
		//
		color = D_RGBA(wipeFadeAlpha, wipeFadeAlpha, wipeFadeAlpha, 0xff);

		dglSetVertexColor(v, color, 4);
		GL_Draw2DQuad(v, 1);

		GL_SwapBuffers();

		WIPE_RefreshDelay();

		wipeFadeAlpha -= fadetics;
	}

	GL_SetState(GLSTATE_BLEND, 0);
	GL_UnloadScreenTexture(&wipeMeltTexture);
#ifdef DOOM64_AMIGA
	/* The wipe binds its own texture past GL_BindGfxTexture's cache: curgfx
	 * still named the big font from before, so a menu opened at once (an
	 * Esc pressed during the melt opens it before the level is loaded, and
	 * the level waits while it is open) skipped the bind and drew its
	 * letters from the deleted wipe texture -- red slivers on black (the
	 * user's photo, 2026-11-13). The frame's R_RenderPlayerView resets the
	 * caches, but no frame of the level comes before that menu. */
	GL_ResetTextures();
#endif

	allowmenu = true;
}

#ifdef DOOM64_AMIGA
//
// The melt without reading the screen back (2026-11-13). Upstream's melt
// copies the whole screen into its texture after each of its 80 steps
// (glCopyTexSubImage2D). minigl.library reads the frame back for that: on
// RadeonGL an idle wait, the frame over the PCI bridge and a 1024 x 512
// texture uploaded again, every step -- a restart sat on the red melt for
// ages on the A4000D (the user's photo). Each step is linear in the
// picture: drawn as it is (plus 1/255 red, GL_ADD), then the picture
// shifted down by 0.5 px x the step number blended over at 16/255. After n
// steps the picture is therefore the first one summed over shifts, the
// shift D being the sum of the steps taken (each with probability a =
// 16/255): its distribution follows exactly from step to step (half-pixel
// units, up to 79 x 80 / 2). Drawn as copies of the one captured picture
// (6 to 24, see AMIGA_MELT_BINS), each at the mean shift of an equal share
// of that distribution, averaged by blending over the picture unshifted
// (the rows above a shifted copy keep it, as upstream's), and the red that
// the steps add, uniform, on top; the fade after it scales the same
// picture down instead of capturing it again. One read-back instead of 82.
// Second-order differences: the copies are discrete where upstream's
// feedback smears, and the frame's rounding between steps. Checked on
// the host against upstream's feedback, one column with sharp bars
// (scratch melt_check.py, 2026-11-13): mean difference 0.6% of full scale
// after 20 steps, 2% after 40, 5% after 80 (6 copies; 12 copies 4.3% at 80:
// the rest is the model, not the copies) -- the streaks of the last steps
// lie a little differently. Doom64Tune=U runs upstream's melt.
//

#define AMIGA_MELT_STEPS 80
/* The copies: as many as fit the drawing of AMIGA_MELT_BINS full-screen
 * copies at the renderer's reference size, from 6 up to 24 (the user,
 * 2026-11-14: "by pixel budget"). More copies, fewer ghost images (host
 * sheet melt_sheet.py: 6 copies show the picture stacked where upstream's
 * feedback smears it; 24 come close); each costs a full-screen blended
 * quad: MEASURED at 1920 x 1080 on the PiStorm 2.25 ms (6 copies 29 fps,
 * 24 copies 13 fps), on the A4000D about 14 ms at 640 x 480. So PiStorm3D
 * draws 6 at 1920 x 1080, 13 at 1280 x 720, 24 at 640 x 480; RadeonGL 6
 * at 640 x 480. Doom64MeltCopies=n (1-32) sets the count (a test aid). */
#define AMIGA_MELT_BINS 6
#define AMIGA_MELT_BINS_BUDGET_MAX 24
#define AMIGA_MELT_BINS_MAX 32
static int amiga_melt_bins;
#define AMIGA_MELT_MAXD ((AMIGA_MELT_STEPS - 1) * AMIGA_MELT_STEPS / 2)

static float amiga_melt_p[AMIGA_MELT_MAXD + 1];

/* the picture after `steps' steps (its shift distribution in
 * amiga_melt_p, maxd its last half-pixel), at brightness b */
static void Amiga_MeltDraw(const vtx_t* base, int maxd, int steps, float b) {
	static vtx_t q[4];
	float cut[AMIGA_MELT_BINS_MAX];
	float w, wsum, dsum, total;
	float red;
	int bin, d, j;
	byte bb;

	GL_ClearView(0xFF000000);

	bb = (byte)(b * 255.0f + 0.5f);
	total = 0.0f;
	for (j = 0; j < amiga_melt_bins; j++) {
		cut[j] = (float)(j + 1) / (float)amiga_melt_bins;
	}

	/* the picture unshifted underneath: upstream's moved quad leaves the
	 * rows above it as they were, so they keep the picture; without it
	 * those rows stayed black under the copies, a dark band at the top that
	 * grew from step 60 on (host sheet melt_sheet.py, 2026-11-14) */
	for (j = 0; j < 4; j++) {
		q[j] = base[j];
	}
	dglSetVertexColor(q, D_RGBA(bb, bb, bb, 0xff), 4);
	dglDisable(GL_BLEND);   /* opaque: no read of the frame */
	GL_Draw2DQuad(q, 1);
	dglEnable(GL_BLEND);

	/* the copies, from the smallest shift up; copy i at the alpha that
	 * keeps the blend an average: w_i / (w_0 + ... + w_i) */
	bin = 0;
	wsum = dsum = 0.0f;
	/* the last bin gathers the whole tail into its one copy: with the
	 * total already at 1.0 the test below held for every half pixel of
	 * the long tail, and a frame drew some 640 full-screen quads (9
	 * million pixels; RadeonGL's frame dump, 2026-11-14) -- the 95 ms
	 * frames of the A4000D */
	for (d = 0; d <= maxd; d++) {
		w = amiga_melt_p[d];
		wsum += w;
		dsum += w * (float)d;
		if ((bin < amiga_melt_bins - 1 && total + wsum >= cut[bin] - 1e-6f && wsum > 0.0f) || d == maxd) {
			float shift;
			float alpha;

			if (wsum <= 0.0f) {
				break;
			}
			shift = (dsum / wsum) * 0.5f;
			total += wsum;
			alpha = wsum / total;
			for (j = 0; j < 4; j++) {
				q[j] = base[j];
				q[j].y += shift;
			}
			dglSetVertexColor(q, D_RGBA(bb, bb, bb, (byte)(alpha * 255.0f + 0.5f)), 4);
			GL_Draw2DQuad(q, 1);
			wsum = dsum = 0.0f;
			while (bin < amiga_melt_bins - 1 && total >= cut[bin] - 1e-6f) {
				bin++;
			}
		}
	}

	/* the red the steps add: (1 - a)/255 a step where the moving quad
	 * covers (upstream: the vertex colour 1 under GL_ADD) */
	red = (float)steps * (1.0f - 16.0f / 255.0f) / 255.0f * b;
	if (red > 0.0f) {
		for (j = 0; j < 4; j++) {
			q[j] = base[j];
		}
		dglDisable(GL_TEXTURE_2D);
		dglBlendFunc(GL_ONE, GL_ONE);
		dglSetVertexColor(q, D_RGBA((byte)(red * 255.0f + 0.5f), 0, 0, 0xff), 4);
		GL_Draw2DQuad(q, 1);
		dglBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		dglEnable(GL_TEXTURE_2D);
	}

	GL_SwapBuffers();
}

static void Amiga_MeltScreen(void) {
	vtx_t v[4];
	float left, right, top, bottom;
	int padw, padh;
	int step, maxd, d;
	int alpha;
	const float a = 16.0f / 255.0f;
	unsigned long tc, t0, t1;
	unsigned long t_draw = 0, t_wait = 0;
	int frames = 0;
	int tic0, lastalpha;

	M_ClearMenus();
	allowmenu = false;

	{
		static int env_copies = -1;
		long budget;

		if (env_copies < 0) {
			env_copies = Amiga_EnvInt("Doom64MeltCopies", 0);
		}
		if (env_copies >= 1 && env_copies <= AMIGA_MELT_BINS_MAX) {
			amiga_melt_bins = env_copies;
		}
		else {
			budget = (Amiga_PiStorm3D() ? 1920L * 1080L : 640L * 480L) * AMIGA_MELT_BINS;
			amiga_melt_bins = (int)(budget / ((long)video_width * (long)video_height));
			if (amiga_melt_bins < AMIGA_MELT_BINS) {
				amiga_melt_bins = AMIGA_MELT_BINS;
			}
			if (amiga_melt_bins > AMIGA_MELT_BINS_BUDGET_MAX) {
				amiga_melt_bins = AMIGA_MELT_BINS_BUDGET_MAX;
			}
		}
		I_Printf("[wipe] %d copies at %d x %d\n", amiga_melt_bins, video_width, video_height);
	}
	tc = Amiga_Ticks();
	I_Printf("[wipe] starts at frame %lu, %lu ms\n", Amiga_VideoFrames(), tc);
	wipeMeltTexture = GL_ScreenToTexture();

	padw = GL_PadTextureDims(video_width);
	padh = GL_PadTextureDims(video_height);

	GL_SetState(GLSTATE_BLEND, 1);
	dglEnable(GL_TEXTURE_2D);

	left = (float)(ViewWindowX * ViewWidth / video_width);
	right = left + (SCREENWIDTH * ViewWidth / video_width);
	top = (float)(ViewWindowY * ViewHeight / video_height);
	bottom = top + (SCREENHEIGHT * ViewHeight / video_height);

	v[0].x = v[2].x = left;
	v[1].x = v[3].x = right;
	v[0].y = v[1].y = top;
	v[2].y = v[3].y = bottom;
	v[0].z = v[1].z = v[2].z = v[3].z = 0.0f;
	v[0].tu = v[2].tu = 0.0f;
	v[1].tu = v[3].tu = (float)video_width / (float)padw;
	v[0].tv = v[1].tv = (float)video_height / (float)padh;
	v[2].tv = v[3].tv = 0.0f;

	/* nothing of the world's frame on while the copies fill the screen:
	 * the light's env texture on unit 1 (the ARB path of RadeonGL 0.13)
	 * and fog. MiniGL's GLFill drew this frame in about 26 ms, Doom 64 in
	 * 115 (2026-11-14); a second texture fetch per pixel is the candidate.
	 * The next frame of the level sets both up again (R_SetupFrame). */
	if (has_GL_ARB_multitexture) {
		/* unit 0 first: GL_SetTextureUnit returns early, enable and all,
		 * when the unit asked for is the current one */
		GL_SetTextureUnit(0, true);
		GL_SetTextureUnit(1, false);
		GL_SetTextureUnit(0, true);
	}
	dglDisable(GL_FOG);

	dglBindTexture(GL_TEXTURE_2D, wipeMeltTexture);
	GL_SetTextureMode(GL_MODULATE);

	/* One step a tic, as upstream (WIPE_RefreshDelay after each step), but
	 * by the clock: a frame that takes longer than a tic shows the step its
	 * time has reached instead of slowing the melt down (MEASURED on the
	 * A4000D: 190 ms a frame, 123 frames 24 s; the melt now lasts its 80
	 * tics and the fade its 43, as on a fast machine). Step k shifts by k
	 * half pixels with probability a. */
	amiga_melt_p[0] = 1.0f;
	maxd = 0;
	step = 0;
	t0 = Amiga_Ticks();
	tic0 = I_GetTime();
	while (step < AMIGA_MELT_STEPS) {
		int target = I_GetTime() - tic0 + 1;

		if (target > AMIGA_MELT_STEPS) {
			target = AMIGA_MELT_STEPS;
		}
		if (target <= step) {
			I_Sleep(1);     /* this step is shown: wait for the next tic */
			continue;
		}
		for (; step < target; step++) {
			if (step > 0) {
				for (d = maxd; d >= 0; d--) {
					amiga_melt_p[d + step] += a * amiga_melt_p[d];
					amiga_melt_p[d] *= (1.0f - a);
				}
				maxd += step;
			}
		}
		t1 = Amiga_Ticks();
		Amiga_MeltDraw(v, maxd, step, 1.0f);
		t_draw += Amiga_Ticks() - t1;
		frames++;
	}

	/* the fade (upstream: WIPE_FadeScreen(6) on the melted screen, 6 a
	 * tic), by the clock too */
	tic0 = I_GetTime();
	lastalpha = 0x100;
	for (;;) {
		alpha = 0xff - 6 * (I_GetTime() - tic0);
		if (alpha <= 0) {
			break;
		}
		if (alpha == lastalpha) {
			I_Sleep(1);
			continue;
		}
		lastalpha = alpha;
		t1 = Amiga_Ticks();
		Amiga_MeltDraw(v, maxd, AMIGA_MELT_STEPS, (float)alpha / 255.0f);
		t_draw += Amiga_Ticks() - t1;
		frames++;
	}
	t_wait = (Amiga_Ticks() - t0) - t_draw;
	I_Printf("[wipe] %d frames in %lu ms: drawing and swapping %lu ms, waiting %lu ms; "
		"the capture %lu ms\n", frames, Amiga_Ticks() - t0, t_draw, t_wait, t0 - tc);

	for (d = 0; d <= maxd; d++) {
		amiga_melt_p[d] = 0.0f;
	}
	GL_SetDefaultCombiner();
	GL_SetState(GLSTATE_BLEND, 0);
	GL_UnloadScreenTexture(&wipeMeltTexture);
	GL_ResetTextures();     /* see WIPE_FadeScreen */
	allowmenu = true;
}
#endif

//
// WIPE_MeltScreen
//

void WIPE_MeltScreen(void) {
	int padw, padh;
	vtx_t v[4];
	vtx_t v2[4];
	float left, right, top, bottom;
	int i = 0;

#ifdef DOOM64_AMIGA
	static int upstream_melt = -1;
	unsigned long melt_start = Amiga_Ticks();

	if (upstream_melt < 0) {
		upstream_melt = Amiga_Tune('U');
	}
	if (!upstream_melt) {
		Amiga_MeltScreen();
		I_Printf("[wipe] melt and fade: %lu ms (one read-back)\n", Amiga_Ticks() - melt_start);
		return;
	}
#endif

	M_ClearMenus();
	allowmenu = false;

	wipeMeltTexture = GL_ScreenToTexture();

	padw = GL_PadTextureDims(video_width);
	padh = GL_PadTextureDims(video_height);

	GL_SetState(GLSTATE_BLEND, 1);
	dglEnable(GL_TEXTURE_2D);

	//
	// setup vertex coordinates for plane
	//
	left = (float)(ViewWindowX * ViewWidth / video_width);
	right = left + (SCREENWIDTH * ViewWidth / video_width);
	top = (float)(ViewWindowY * ViewHeight / video_height);
	bottom = top + (SCREENHEIGHT * ViewHeight / video_height);

	v[0].x = v[2].x = left;
	v[1].x = v[3].x = right;
	v[0].y = v[1].y = top;
	v[2].y = v[3].y = bottom;

	v[0].z = v[1].z = v[2].z = v[3].z = 0.0f;

	v[0].tu = v[2].tu = 0.0f;
	v[1].tu = v[3].tu = (float)video_width / (float)padw;
	v[0].tv = v[1].tv = (float)video_height / (float)padh;
	v[2].tv = v[3].tv = 0.0f;

	dmemcpy(v2, v, sizeof(vtx_t) * 4);

	dglBindTexture(GL_TEXTURE_2D, wipeMeltTexture);
	GL_SetTextureMode(GL_ADD);

	for (i = 0; i < 160; i += 2) {
		int j;

		GL_ClearView(0xFF000000);

		dglSetVertexColor(v2, D_RGBA(1, 0, 0, 0xff), 4);
		GL_Draw2DQuad(v2, 1);

		dglSetVertexColor(v, D_RGBA(0, 0, 0, 0x10), 4);
		GL_Draw2DQuad(v, 1);

		//
		// move screen down. without clearing the frame, we should
		// get a nice melt effect using the HOM effect
		//
		for (j = 0; j < 4; j++) {
			v[j].y += 0.5f;
		}

		//
		// update screen buffer
		//
		dglCopyTexSubImage2D(
			GL_TEXTURE_2D,
			0,
			0,
			0,
			0,
			0,
			padw,
			padh
		);

		GL_SwapBuffers();

		WIPE_RefreshDelay();
	}

	//
	// reset combiners and blending
	//
	GL_SetTextureMode(GL_MODULATE);
	GL_SetDefaultCombiner();
	GL_SetState(GLSTATE_BLEND, 0);
	GL_UnloadScreenTexture(&wipeMeltTexture);

	//
	// fade screen out
	//
	WIPE_FadeScreen(6);
#ifdef DOOM64_AMIGA
	I_Printf("[wipe] melt and fade: %lu ms (upstream's: a read-back every step)\n",
		Amiga_Ticks() - melt_start);
#endif
}
