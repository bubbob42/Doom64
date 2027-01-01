// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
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
// DESCRIPTION: Texture handling
//
//-----------------------------------------------------------------------------

#include "doomstat.h"
#include "r_local.h"
#include "i_png.h"
#include "i_system.h"
#include "w_wad.h"
#include "z_zone.h"
#include "gl_texture.h"
#include "gl_main.h"
#include "p_spec.h"
#include "p_local.h"
#include "con_console.h"
#include "g_actions.h"

#define GL_MAX_TEX_UNITS    4

int         curtexture;
int         cursprite;
int         curtrans;
int         curgfx;

// world textures

int         t_start;
int         t_end;
int         swx_start;
int         numtextures;
dtexture** textureptr;
word* texturewidth;
word* textureheight;
word* texturetranslation;
word* palettetranslation;

// gfx textures

int         g_start;
int         g_end;
int         numgfx;
dtexture* gfxptr;
word* gfxwidth;
word* gfxorigwidth;
word* gfxheight;
word* gfxorigheight;

// sprite textures

int         s_start;
int         s_end;
dtexture** spriteptr;
int         numsprtex;
word* spritewidth;
float* spriteoffset;
float* spritetopoffset;
word* spriteheight;
word* spritecount;

typedef struct {
	int mode;
	int combine_rgb;
	int combine_alpha;
	int source_rgb[3];
	int source_alpha[3];
	int operand_rgb[3];
	int operand_alpha[3];
	float color[4];
} gl_env_state_t;

static gl_env_state_t gl_env_state[GL_MAX_TEX_UNITS];
static int curunit = -1;
#ifdef DOOM64_AMIGA
static int amiga_virtual_unit;      /* see GL_SetTextureUnit */
static int amiga_env_stale;         /* unit 1 holds envtexture: see GL_UpdateEnvTexture */
#endif

CVAR_EXTERNAL(r_fillmode);
CVAR_CMD(r_texturecombiner, 1) {
	int i;

#ifdef DOOM64_AMIGA
	/* not to be switched on (console, -setvars) where GL_Init found no
	 * usable combiners; the call below comes back here with 0 */
	if (usingGL && !gl_has_combiner && r_texturecombiner.value > 0) {
		CON_CvarSetValue(r_texturecombiner.name, 0.0f);
		return;
	}
#endif

	curunit = -1;

	for (i = 0; i < GL_MAX_TEX_UNITS; i++) {
		dmemset(&gl_env_state[i], 0, sizeof(gl_env_state_t));
	}
}

//
// CMD_DumpTextures
//

static CMD(DumpTextures) {
	GL_DumpTextures();
}

//
// CMD_ResetTextures
//

static CMD(ResetTextures) {
	GL_ResetTextures();
}

//
// InitWorldTextures
//

static void InitWorldTextures(void) {
	int i = 0;

	t_start = W_GetNumForName("T_START") + 1;
	t_end = W_GetNumForName("T_END") - 1;
#ifdef DOOM64_AMIGA
	Amiga_WadPrefetch(t_start, t_end);
#endif
	swx_start = -1;
	numtextures = (t_end - t_start) + 1;
	textureptr = (dtexture**)Z_Calloc(sizeof(dtexture*) * numtextures, PU_STATIC, NULL);
	texturetranslation = Z_Calloc(numtextures * sizeof(word), PU_STATIC, NULL);
	palettetranslation = Z_Calloc(numtextures * sizeof(word), PU_STATIC, NULL);
	texturewidth = Z_Calloc(numtextures * sizeof(word), PU_STATIC, NULL);
	textureheight = Z_Calloc(numtextures * sizeof(word), PU_STATIC, NULL);

	for (i = 0; i < numtextures; i++) {
		byte* png;
		int w;
		int h;

		// allocate at least one slot for each texture pointer
		textureptr[i] = (dtexture*)Z_Malloc(1 * sizeof(dtexture), PU_STATIC, 0);

		// get starting index for switch textures
		if (!dstrnicmp(lumpinfo[t_start + i].name, "SWX", 3) && swx_start == -1) {
			swx_start = i;
		}

		texturetranslation[i] = i;
		palettetranslation[i] = 0;

		// read PNG and setup global width and heights
#ifdef DOOM64_AMIGA
		Amiga_LoadProgress(i, numtextures);
#endif
#ifdef DOOM64_AMIGA
		Amiga_PNGInfo(t_start + i, false, &w, &h, NULL);
#else
		png = I_PNGReadData(t_start + i, true, true, false, &w, &h, NULL, 0);
#endif

		textureptr[i][0] = 0;
		texturewidth[i] = w;
		textureheight[i] = h;

#ifndef DOOM64_AMIGA
		Z_Free(png);
#endif
	}

	CON_DPrintf("%i world textures initialized\n", numtextures);
}

#ifdef DOOM64_AMIGA
/* Upstream sets a cached texture's wrap mode again on every bind: two
 * library calls a bind, Core_TexParameteri 1.0% of MAP33's time on the
 * A4000D (MEASURED 2026-11-14). A sprite keeps the GL_CLAMP it was made
 * with (nothing else touches sprite textures), so its calls go. A world
 * texture is GL_REPEAT, but a wall draw sets mirrored repeat on it where
 * the wall says so (DL_ProcessDrawList), and walls and flats share the
 * textures -- so its calls go only where the library refuses mirroring
 * (RadeonGL: amiga_mirror_wrap is GL_REPEAT, a world texture is never
 * anything else), and there the wall draw's own two calls go too
 * (Amiga_WorldWrapFixed). Doom64Tune=w: upstream's calls everywhere. */
int Amiga_RewrapOnBind(void) {
	static int rewrap = -1;

	if (rewrap < 0) {
		rewrap = Amiga_Tune('w');
	}
	return rewrap;
}

int Amiga_WorldWrapFixed(void) {
	return !Amiga_RewrapOnBind() && amiga_mirror_wrap == GL_REPEAT;
}
#endif

//
// GL_BindWorldTexture
//

void GL_BindWorldTexture(int texnum, int* width, int* height) {
	byte* png;
	int w;
	int h;

	if (r_fillmode.value <= 0) {
		return;
	}

	// get translation index
	texnum = texturetranslation[texnum];

	if (width) {
		*width = texturewidth[texnum];
	}
	if (height) {
		*height = textureheight[texnum];
	}

	if (curtexture == texnum) {
		return;
	}

	curtexture = texnum;

	// if texture is already in video ram
	if (textureptr[texnum][palettetranslation[texnum]]) {
		dglBindTexture(GL_TEXTURE_2D, textureptr[texnum][palettetranslation[texnum]]);
#ifdef DOOM64_AMIGA
		if (!Amiga_WorldWrapFixed())
#endif
		{
		dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
		dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
		}
		if (devparm) {
			glBindCalls++;
		}
		return;
	}

	// create a new texture
	png = I_PNGReadData(t_start + texnum, false, true, true,
		&w, &h, NULL, palettetranslation[texnum]);

	dglGenTextures(1, &textureptr[texnum][palettetranslation[texnum]]);
	dglBindTexture(GL_TEXTURE_2D, textureptr[texnum][palettetranslation[texnum]]);
	dglTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, png);

	dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
	dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

	GL_CheckFillMode();
	GL_SetTextureFilter();

	// update global width and heights
	texturewidth[texnum] = w;
	textureheight[texnum] = h;

	if (width) {
		*width = texturewidth[texnum];
	}
	if (height) {
		*height = textureheight[texnum];
	}

	Z_Free(png);

	if (devparm) {
		glBindCalls++;
	}
}

//
// GL_SetNewPalette
//

void GL_SetNewPalette(int id, byte palID) {
	palettetranslation[id] = palID;
	/*if(textureptr[id])
	{
	dglDeleteTextures(1, &textureptr[id]);
	textureptr[id] = 0;
	}*/
}

//
// SetTextureImage
//

static void SetTextureImage(byte* data, int bits, int* origwidth, int* origheight, int format, int type) {
	dglTexImage2D(
		GL_TEXTURE_2D,
		0,
		format,
		*origwidth,
		*origheight,
		0,
		type,
		GL_UNSIGNED_BYTE,
		data
	);

	GL_CheckFillMode();
	GL_SetTextureFilter();
}

//
// InitGfxTextures
//

static void InitGfxTextures(void) {
	int i = 0;

	g_start = W_GetNumForName("SYMBOLS");
	g_end = W_GetNumForName("MOUNTC");
#ifdef DOOM64_AMIGA
	Amiga_WadPrefetch(g_start, g_end);
#endif
	numgfx = (g_end - g_start) + 1;
	gfxptr = Z_Calloc(numgfx * sizeof(dtexture), PU_STATIC, NULL);
	gfxwidth = Z_Calloc(numgfx * sizeof(int16_t), PU_STATIC, NULL);
	gfxorigwidth = Z_Calloc(numgfx * sizeof(int16_t), PU_STATIC, NULL);
	gfxheight = Z_Calloc(numgfx * sizeof(int16_t), PU_STATIC, NULL);
	gfxorigheight = Z_Calloc(numgfx * sizeof(int16_t), PU_STATIC, NULL);

	for (i = 0; i < numgfx; i++) {
		byte* png;
		int w;
		int h;

#ifdef DOOM64_AMIGA
		Amiga_LoadProgress(i, numgfx);
#endif
#ifdef DOOM64_AMIGA
		Amiga_PNGInfo(g_start + i, false, &w, &h, NULL);
#else
		png = I_PNGReadData(g_start + i, true, true, false, &w, &h, NULL, 0);
#endif

		gfxptr[i] = 0;
		gfxwidth[i] = w;
		gfxorigwidth[i] = w;
		gfxorigheight[i] = h;
		gfxheight[i] = h;

#ifndef DOOM64_AMIGA
		Z_Free(png);
#endif
	}

	CON_DPrintf("%i generic textures initialized\n", numgfx);
}

//
// GL_BindGfxTexture
//

int GL_BindGfxTexture(const char* name, int alpha) {
	byte* png;
	int lump;
	int width;
	int height;
	int format;
	int type;
	int gfxid;

	lump = W_GetNumForName(name);
	gfxid = (lump - g_start);

	if (gfxid == curgfx) {
		return gfxid;
	}

	curgfx = gfxid;

	// if texture is already in video ram
	if (gfxptr[gfxid]) {
		dglBindTexture(GL_TEXTURE_2D, gfxptr[gfxid]);
		if (devparm) {
			glBindCalls++;
		}
		return gfxid;
	}

	png = I_PNGReadData(lump, false, true, alpha, &width, &height, NULL, 0);

	dglGenTextures(1, &gfxptr[gfxid]);
	dglBindTexture(GL_TEXTURE_2D, gfxptr[gfxid]);

	// if alpha is specified, setup the format for only RGBA pixels (4 bytes) per pixel
	format = alpha ? GL_RGBA8 : GL_RGB8;
	type = alpha ? GL_RGBA : GL_RGB;

	SetTextureImage(png, (alpha ? 4 : 3), &width, &height, format, type);
	Z_Free(png);

	gfxwidth[gfxid] = width;
	gfxheight[gfxid] = height;

	if (devparm) {
		glBindCalls++;
	}

	return gfxid;
}

//
// InitSpriteTextures
//

static void InitSpriteTextures(void) {
	int i = 0;
	int j = 0;
	int p = 0;
	int palcnt = 0;
	int offset[2];

	s_start = W_GetNumForName("S_START") + 1;
	s_end = W_GetNumForName("S_END") - 1;
#ifdef DOOM64_AMIGA
	Amiga_WadPrefetch(s_start, s_end);
#endif
	numsprtex = (s_end - s_start) + 1;
	spritewidth = (word*)Z_Malloc(numsprtex * sizeof(word), PU_STATIC, 0);
	spriteoffset = (float*)Z_Malloc(numsprtex * sizeof(float), PU_STATIC, 0);
	spritetopoffset = (float*)Z_Malloc(numsprtex * sizeof(float), PU_STATIC, 0);
	spriteheight = (word*)Z_Malloc(numsprtex * sizeof(word), PU_STATIC, 0);
	spriteptr = (dtexture**)Z_Malloc(sizeof(dtexture*) * numsprtex, PU_STATIC, 0);
	spritecount = (word*)Z_Calloc(numsprtex * sizeof(word), PU_STATIC, 0);

	// gather # of sprites per texture pointer
	for (i = 0; i < numsprtex; i++) {
#ifdef DOOM64_AMIGA
		Amiga_LoadProgress(i, numsprtex);
#endif
		spritecount[i]++;

		for (j = 0; j < NUMSPRITES; j++) {
			// start looking for external palette lumps
			if (!dstrncmp(lumpinfo[s_start + i].name, sprnames[j], 4)) {
				char palname[9];

				// increase the count if a palette lump is found
				for (p = 1; p < 10; p++) {
					sprintf(palname, "PAL%s%i", sprnames[j], p);
					if (W_CheckNumForName(palname) != -1) {
						palcnt++;
						spritecount[i]++;
					}
					else {
						break;
					}
				}
				break;
			}
		}
	}

	CON_DPrintf("%i sprites initialized\n", numsprtex);
	CON_DPrintf("%i external palettes initialized\n", palcnt);

	for (i = 0; i < numsprtex; i++) {
		byte* png;
		int w;
		int h;
		size_t x;

		// allocate # of sprites per pointer
		spriteptr[i] = (dtexture*)Z_Malloc(spritecount[i] * sizeof(dtexture), PU_STATIC, 0);

		// reset references
		for (x = 0; x < spritecount[i]; x++) {
			spriteptr[i][x] = 0;
		}

		// read data and setup globals
#ifdef DOOM64_AMIGA
		Amiga_LoadProgress(i, numsprtex);
		Amiga_PNGInfo(s_start + i, false, &w, &h, offset);
#else
		png = I_PNGReadData(s_start + i, true, true, false, &w, &h, offset, 0);
#endif

		spritewidth[i] = w;
		spriteheight[i] = h;
		spriteoffset[i] = (float)offset[0];
		spritetopoffset[i] = (float)offset[1];

#ifndef DOOM64_AMIGA
		Z_Free(png);
#endif
	}
}

#ifdef DOOM64_AMIGA
int amiga_sprite_log;   /* 1: log sprite decodes (set after a level's precache) */
#endif

//
// GL_BindSpriteTexture
//

void GL_BindSpriteTexture(int spritenum, int pal) {
	byte* png;
	int w;
	int h;

	if (r_fillmode.value <= 0) {
		return;
	}

	if ((spritenum == cursprite) && (pal == curtrans)) {
		return;
	}

	// switch to default palette if pal is invalid
	if (pal && pal >= spritecount[spritenum]) {
		pal = 0;
	}

	cursprite = spritenum;
	curtrans = pal;

	// if texture is already in video ram
	if (spriteptr[spritenum][pal]) {
		dglBindTexture(GL_TEXTURE_2D, spriteptr[spritenum][pal]);
#ifdef DOOM64_AMIGA
		if (Amiga_RewrapOnBind())
#endif
		{
		dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, DGL_CLAMP);
		dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, DGL_CLAMP);
		}
		if (devparm) {
			glBindCalls++;
		}
		return;
	}

#ifdef DOOM64_AMIGA
	{
		unsigned long t0 = Amiga_Ticks();

		png = I_PNGReadData(s_start + spritenum, false, true, true, &w, &h, NULL, pal);
		/* Doom64SpriteLog=1: the sprites decoded in play (after the
		 * level's precache), a test aid */
		if (amiga_sprite_log > 0) {
			I_Printf("[sprite] %.8s palette %d decoded in play: %lu ms\n",
				lumpinfo[s_start + spritenum].name, pal, Amiga_Ticks() - t0);
		}
	}
#else
	png = I_PNGReadData(s_start + spritenum, false, true, true, &w, &h, NULL, pal);
#endif

	dglGenTextures(1, &spriteptr[spritenum][pal]);
	dglBindTexture(GL_TEXTURE_2D, spriteptr[spritenum][pal]);

	dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, DGL_CLAMP);
	dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, DGL_CLAMP);

	SetTextureImage(png, 4, &w, &h, GL_RGBA8, GL_RGBA);
	Z_Free(png);

	spritewidth[spritenum] = w;
	spriteheight[spritenum] = h;

	if (devparm) {
		glBindCalls++;
	}
}

#ifdef DOOM64_AMIGA
/* The wipes' capture on RadeonGL into the bound texture (width x height,
 * the padded size; the wipes draw only video_width x video_height of it).
 * RadeonGL reads the frame back over PCI and uploads what it read: 1.1 s
 * for upstream's 1024 x 512 on the A4000D at 640 x 480 (MEASURED
 * 2026-11-13), so only the picture is copied. 1: done, 0: upstream's
 * padded copy (Doom64Tune=Q). */
static int Amiga_ScreenToTexture(int width, int height) {
	static int upstream_copy = -1;
	unsigned long t0 = Amiga_Ticks();

	if (upstream_copy < 0) {
		upstream_copy = Amiga_Tune('Q');
	}
	if (upstream_copy) {
		return 0;
	}
	dglTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, width, height, 0, GL_RGB, GL_UNSIGNED_BYTE, 0);
	dglCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, video_width, video_height);
	I_Printf("[wipe] the frame copied by the library: %lu ms\n", Amiga_Ticks() - t0);
	return 1;
}

/* The wipes' capture on PiStorm3D 30, which has two traps:
 *
 * It takes glTexImage2D's NULL ("no data yet") for an address and reads
 * the texture's bytes from address 0 on. MEASURED 2026-11-14 at 1920 x
 * 1080 (the user: "a long pause before the melt, almost a minute"): the
 * empty 2048 x 2048 GL_RGB texture took 16.5 s -- 12 MB, exactly
 * $000000-$BFFFFF, chip RAM and the CIAs over the Amiga's bus at 1.3 us a
 * byte -- and as GL_RGBA (16 MB, up to the custom chips at $DFF000) the
 * PiStorm froze and rebooted. So it never gets NULL.
 *
 * It keeps a deleted texture's memory: 16.4 MB more in use after each
 * restart at 1920 x 1080, three restarts in a row (MEASURED the same day).
 * So the capture texture is kept for the next wipe (GL_UnloadScreenTexture
 * leaves it) and only the picture replaced; a screen change deletes it
 * with its context (GL_ReleaseTextures).
 *
 * With the own present the frame comes from the bitmap the context draws
 * into (PanFlip_ReadFrame, 13 ms); the first capture uploads it with the
 * padding zeroed in one go (2048 x 2048: 357 ms), later ones only the
 * picture (1920 x 1080: 173 ms). In a window the library copies it. */
static dtexture amiga_capture;
static int amiga_capture_w, amiga_capture_h;

static dtexture Amiga_PiStormCapture(void) {
	int width = GL_PadTextureDims(video_width);
	int height = GL_PadTextureDims(video_height);
	unsigned long t0 = Amiga_Ticks();
	unsigned long t1;
	byte* buf;
	int y, fresh, own;

	dglEnable(GL_TEXTURE_2D);
	if (amiga_capture != 0 && (amiga_capture_w != width || amiga_capture_h != height)) {
		GL_UnloadTexture(&amiga_capture);
	}
	fresh = (amiga_capture == 0);
	if (fresh) {
		dglGenTextures(1, &amiga_capture);
		dglBindTexture(GL_TEXTURE_2D, amiga_capture);
		dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, DGL_CLAMP);
		dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, DGL_CLAMP);
		dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		amiga_capture_w = width;
		amiga_capture_h = height;
	}
	else {
		dglBindTexture(GL_TEXTURE_2D, amiga_capture);
	}

	own = 0;
	if (fresh) {
		/* the whole padded texture, zeroed, the frame (if any) in its rows */
		buf = (byte*)Z_Calloc(width * height * 4, PU_STATIC, 0);
		own = PanFlip_Active() && PanFlip_ReadFrame(buf, video_width, video_height, width * 4);
		t1 = Amiga_Ticks();
		dglTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, buf);
		Z_Free(buf);
	}
	else {
		buf = NULL;
		if (PanFlip_Active()) {
			buf = (byte*)Z_Malloc(video_width * video_height * 4, PU_STATIC, 0);
			own = PanFlip_ReadFrame(buf, video_width, video_height, video_width * 4);
		}
		t1 = Amiga_Ticks();
		if (own) {
			dglTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, video_width, video_height, GL_RGBA,
				GL_UNSIGNED_BYTE, buf);
		}
		if (buf != NULL) {
			Z_Free(buf);
		}
	}
	if (!own) {
		dglCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, video_width, video_height);
	}
	I_Printf("[wipe] the frame %s into the %s texture: read %lu ms, upload %lu ms\n",
		own ? "from the own present's bitmap" : "copied by the library",
		fresh ? "new" : "kept", t1 - t0, Amiga_Ticks() - t1);
	return amiga_capture;
}
#endif

//
// GL_UnloadScreenTexture
// A wipe's GL_ScreenToTexture texture, done with
//

void GL_UnloadScreenTexture(dtexture* texture) {
#ifdef DOOM64_AMIGA
	if (*texture != 0 && *texture == amiga_capture) {
		*texture = 0;   /* kept for the next wipe (PiStorm3D) */
		return;
	}
#endif
	GL_UnloadTexture(texture);
}

//
// GL_ScreenToTexture
//

dtexture GL_ScreenToTexture(void) {
	dtexture id;
	int width;
	int height;

#ifdef DOOM64_AMIGA
	if (Amiga_PiStorm3D()) {
		return Amiga_PiStormCapture();
	}
#endif

	dglEnable(GL_TEXTURE_2D);

	dglGenTextures(1, &id);
	dglBindTexture(GL_TEXTURE_2D, id);

	dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, DGL_CLAMP);
	dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, DGL_CLAMP);
	dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);

	width = GL_PadTextureDims(video_width);
	height = GL_PadTextureDims(video_height);

#ifdef DOOM64_AMIGA
	if (Amiga_ScreenToTexture(width, height)) {
		return id;
	}
#endif

	dglTexImage2D(
		GL_TEXTURE_2D,
		0,
		GL_RGB8,
		width,
		height,
		0,
		GL_RGB,
		GL_UNSIGNED_BYTE,
		0
	);

	dglCopyTexSubImage2D(
		GL_TEXTURE_2D,
		0,
		0,
		0,
		0,
		0,
		width,
		height
	);

	return id;
}

//
// GL_BindDummyTexture
//

static dtexture dummytexture = 0;

void GL_BindDummyTexture(void) {
#ifdef DOOM64_AMIGA
	if (has_GL_ARB_multitexture && amiga_virtual_unit) {
		return;     /* "unit 2 or 3": the library has no such unit */
	}
#endif
	if (dummytexture == 0) {
		//
		// build dummy texture
		//

		byte rgb[48];   // 4x4 RGB texture

		dmemset(rgb, 0xff, 48);

		dglGenTextures(1, &dummytexture);
		dglBindTexture(GL_TEXTURE_2D, dummytexture);
		dglTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, 4, 4, 0, GL_RGB, GL_UNSIGNED_BYTE, rgb);
		dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
		dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

		GL_CheckFillMode();
		GL_SetTextureFilter();
	}
	else {
		dglBindTexture(GL_TEXTURE_2D, dummytexture);
	}
}

//
// GL_BindEnvTexture
//

static dtexture envtexture = 0;

void GL_BindEnvTexture(void) {
	rcolor rgb[16];

	if (r_fillmode.value <= 0) {
		return;
	}
#ifdef DOOM64_AMIGA
	if (has_GL_ARB_multitexture && amiga_virtual_unit) {
		return;
	}
#endif

	dmemset(rgb, 0xff, sizeof(rcolor) * 16);
#ifdef DOOM64_AMIGA
	amiga_env_stale = 1;    /* the next colour is bound again */
#endif

	if (envtexture == 0) {
		dglGenTextures(1, &envtexture);
		dglBindTexture(GL_TEXTURE_2D, envtexture);
		dglTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, (byte*)rgb);
		dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
		dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

		GL_CheckFillMode();
		GL_SetTextureFilter();
	}
	else {
		dglBindTexture(GL_TEXTURE_2D, envtexture);
	}
}

//
// GL_UpdateEnvTexture
//

static rcolor lastenvcolor = 0;

#ifdef DOOM64_AMIGA
/* With multitexture (RadeonGL's release after 0.12) upstream writes each new
 * light colour into unit 1's one 4x4 env texture with glTexSubImage2D, in
 * the middle of the frame, while draws before it still use the old
 * contents: RadeonGL then flushes and waits for the card (a texture hazard,
 * Core_TexHazard) at every switch. Instead each colour gets a 4x4 texture
 * of its own, made once and then only bound (the light levels give about
 * 130 colours, the skies a few more); a full table falls back to upstream's
 * update. Agreed with the RadeonGL session, 2026-11-13. */
#define AMIGA_ENV_CACHE 256
static rcolor amiga_env_color[AMIGA_ENV_CACHE];
static dtexture amiga_env_tex[AMIGA_ENV_CACHE];
static int amiga_env_n;
#endif

#ifdef DOOM64_AMIGA
void Amiga_EnvReport(void) {
	if (amiga_env_n > 0) {
		I_Printf("[gl] env textures: %i light colours bound on unit 1 (of %i)\n", amiga_env_n, AMIGA_ENV_CACHE);
	}
}
#endif

void GL_UpdateEnvTexture(rcolor color) {
	rcolor env;
	rcolor rgb[16];
	byte* c;
	int i;

	if (!has_GL_ARB_multitexture) {
		return;
	}

	if (r_fillmode.value <= 0) {
		return;
	}

#ifdef DOOM64_AMIGA
	if (lastenvcolor == color && !amiga_env_stale) {
		return;
	}
	amiga_env_stale = 0;
#else
	if (lastenvcolor == color) {
		return;
	}
#endif

	dglActiveTextureARB(GL_TEXTURE1_ARB);

	env = color;
	lastenvcolor = color;
	c = (byte*)rgb;

	dmemset(rgb, 0, sizeof(rcolor) * 16);

	for (i = 0; i < 16; i++) {
		*c++ = (byte)((env >> 0) & 0xff);
		*c++ = (byte)((env >> 8) & 0xff);
		*c++ = (byte)((env >> 16) & 0xff);
		*c++ = (byte)((env >> 24) & 0xff);
	}

#ifdef DOOM64_AMIGA
	{
		static int upstream = -1;   /* Doom64Tune=E: upstream's update (A/B) */

		if (upstream < 0) {
			upstream = Amiga_Tune('E');
		}
		i = upstream ? amiga_env_n + AMIGA_ENV_CACHE : 0;
	}
	for (; i < amiga_env_n; i++) {
		if (amiga_env_color[i] == color) {
			break;
		}
	}
	if (i < amiga_env_n) {
		dglBindTexture(GL_TEXTURE_2D, amiga_env_tex[i]);
		dglActiveTextureARB(GL_TEXTURE0_ARB);
		return;
	}
	if (i == amiga_env_n && amiga_env_n < AMIGA_ENV_CACHE) {
		dglGenTextures(1, &amiga_env_tex[amiga_env_n]);
		dglBindTexture(GL_TEXTURE_2D, amiga_env_tex[amiga_env_n]);
		dglTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, (byte*)rgb);
		dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
		dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
		GL_SetTextureFilter();
		amiga_env_color[amiga_env_n] = color;
		amiga_env_n++;
		dglActiveTextureARB(GL_TEXTURE0_ARB);
		return;
	}
	if (envtexture != 0) {
		dglBindTexture(GL_TEXTURE_2D, envtexture);  /* not a cached colour's */
	}
#endif
	dglTexSubImage2D(
		GL_TEXTURE_2D,
		0,
		0,
		0,
		4,
		4,
		GL_RGBA,
		GL_UNSIGNED_BYTE,
		(byte*)rgb
	);

	dglActiveTextureARB(GL_TEXTURE0_ARB);
}

//
// GL_UnloadTexture
//

void GL_UnloadTexture(dtexture* texture) {
	if (*texture != 0) {
		dglDeleteTextures(1, texture);
		*texture = 0;
	}
}

//
// GL_SetTextureUnit
//

#ifdef DOOM64_AMIGA
/* Without multitexture upstream still says GL_SetTextureUnit(1) and then
 * sets that unit's mode (GL_ADD of the light level's env texture: the world
 * in R_RenderWorld, the weapon in R_DrawPSprite, ...). GL_SetTextureUnit
 * returned at once, the current unit stayed 0, and the mode landed on the
 * one real unit: RadeonGL 0.11 took GL_ADD there and drew texture + light
 * (far too bright, MEASURED on the A4000D 2026-11-12, against a picture of
 * the remaster's MAP01 start). The unit asked for is remembered here, and
 * GL_SetTextureMode ignores modes meant for a unit that does not exist.
 *
 * Likewise with multitexture: EX+ asks for units 2 and 3 (r_main.c, r_sky.c,
 * r_scene.c, r_things.c), while minigl.library has GL_MAX_TEXTURE_UNITS_ARB
 * 2 (RadeonGL; its next release advertises GL_ARB_multitexture). There
 * glActiveTextureARB(GL_TEXTURE2_ARB) fails and keeps the current unit, so
 * the dummy texture bound "on unit 2" and its modes landed on unit 1. A unit
 * at or above the library's count is virtual now: no GL call, its modes
 * dropped, nothing bound -- but curunit still records it, so the next real
 * unit is selected again (upstream's GL_SetTextureUnit(1, false) after units
 * 2 and 3 disables unit 1 only because the unit changed).
 *
 * And without multitexture upstream left curunit at -1: GL_SetTextureMode
 * and the other env functions used gl_env_state[-1], the 76 bytes before the
 * array -- the end of gl_main.o's BSS (GL_SetEnvColor's colour would fall on
 * glstate_flag, GL_SetState's enable cache; only r_texturecombiner, 0
 * without a combiner, kept it from being called). The one unit's state is
 * gl_env_state[0] now (AMIGA_ENV_STATE). */
#define AMIGA_ENV_STATE (&gl_env_state[curunit < 0 ? 0 : curunit])
#endif

void GL_SetTextureUnit(int unit, int enable) {
#ifdef DOOM64_AMIGA
	if (!has_GL_ARB_multitexture) {
		amiga_virtual_unit = unit != 0;
		curunit = 0;
		return;
	}
	if (unit >= gl_max_texture_units && unit <= 3) {
		amiga_virtual_unit = 1;
		curunit = unit;
		return;
	}
	if (unit <= 3) {
		amiga_virtual_unit = 0;
	}
#else
	if (!has_GL_ARB_multitexture) {
		return;
	}
#endif

	if (r_fillmode.value <= 0) {
		return;
	}

	if (unit > 3) {
		return;
	}

	if (curunit == unit) {
		return;
	}

	curunit = unit;

	dglActiveTextureARB(GL_TEXTURE0_ARB + unit);
	GL_SetState(GLSTATE_TEXTURE0 + unit, enable);
}

//
// GL_SetTextureMode
//

void GL_SetTextureMode(int mode) {
	gl_env_state_t* state;

#ifdef DOOM64_AMIGA
	if (amiga_virtual_unit) {
		return;     /* a mode for a unit that does not exist, see above */
	}
	state = AMIGA_ENV_STATE;
#else
	state = &gl_env_state[curunit];
#endif

#ifdef DOOM64_AMIGA
	/* Without a combine extension upstream still asks for GL_COMBINE_ARB
	 * (DL_BeginDrawList, r_things.c, r_scene.c, r_sky.c ...). RadeonGL
	 * refuses it and stays in MODULATE, which is the intended fallback;
	 * PiStorm3D 30.0 took the request and drew the world nearly black
	 * (MEASURED on the PiStorm, 2026-11-12). Ask for MODULATE ourselves. */
	if (mode == GL_COMBINE_ARB && !gl_has_combiner) {
		mode = GL_MODULATE;
	}
#endif

	if (state->mode == mode) {
		return;
	}

	state->mode = mode;
	dglTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, state->mode);
}

//
// GL_SetCombineState
//

void GL_SetCombineState(int combine) {
	gl_env_state_t* state;

#ifdef DOOM64_AMIGA
	if (!gl_has_combiner || amiga_virtual_unit) {
		return;     /* combine-only state: see GL_SetTextureMode */
	}
	state = AMIGA_ENV_STATE;
#else
	state = &gl_env_state[curunit];
#endif

	if (state->combine_rgb == combine) {
		return;
	}

	state->combine_rgb = combine;
	dglTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, state->combine_rgb);
}

//
// GL_SetCombineStateAlpha
//

void GL_SetCombineStateAlpha(int combine) {
	gl_env_state_t* state;

#ifdef DOOM64_AMIGA
	if (!gl_has_combiner || amiga_virtual_unit) {
		return;     /* combine-only state: see GL_SetTextureMode */
	}
	state = AMIGA_ENV_STATE;
#else
	state = &gl_env_state[curunit];
#endif

	if (state->combine_alpha == combine) {
		return;
	}

	state->combine_alpha = combine;
	dglTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, state->combine_alpha);
}

//
// GL_SetEnvColor
//

void GL_SetEnvColor(float* param) {
	float* f = (float*)param;
#ifdef DOOM64_AMIGA
	gl_env_state_t* state = AMIGA_ENV_STATE;

	if (amiga_virtual_unit) {
		return;
	}
#else
	gl_env_state_t* state = &gl_env_state[curunit];
#endif

	if (f == NULL) {
		CON_Warnf("GL_SetEnvColor: passed in NULL for GL_TEXTURE_ENV_COLOR\n");
		return;
	}

	if (state->color[0] == f[0] &&
		state->color[1] == f[1] &&
		state->color[2] == f[2] &&
		state->color[3] == f[3]) {
		return;
	}

	state->color[0] = f[0];
	state->color[1] = f[1];
	state->color[2] = f[2];
	state->color[3] = f[3];

	dglTexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, f);
}

//
// GL_SetCombineSourceRGB
//

void GL_SetCombineSourceRGB(int source, int target) {
	gl_env_state_t* state;

#ifdef DOOM64_AMIGA
	if (!gl_has_combiner || amiga_virtual_unit) {
		return;     /* combine-only state: see GL_SetTextureMode */
	}
	state = AMIGA_ENV_STATE;
#else
	state = &gl_env_state[curunit];
#endif

	if (state->source_rgb[source] == target) {
		return;
	}

	state->source_rgb[source] = target;
	dglTexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB + source, state->source_rgb[source]);
}

//
// GL_SetCombineSourceAlpha
//

void GL_SetCombineSourceAlpha(int source, int target) {
	gl_env_state_t* state;

#ifdef DOOM64_AMIGA
	if (!gl_has_combiner || amiga_virtual_unit) {
		return;     /* combine-only state: see GL_SetTextureMode */
	}
	state = AMIGA_ENV_STATE;
#else
	state = &gl_env_state[curunit];
#endif

	if (state->source_alpha[source] == target) {
		return;
	}

	state->source_alpha[source] = target;
	dglTexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_ALPHA + source, state->source_alpha[source]);
}

//
// GL_SetCombineOperandRGB
//

void GL_SetCombineOperandRGB(int operand, int target) {
	gl_env_state_t* state;

#ifdef DOOM64_AMIGA
	if (!gl_has_combiner || amiga_virtual_unit) {
		return;     /* combine-only state: see GL_SetTextureMode */
	}
	state = AMIGA_ENV_STATE;
#else
	state = &gl_env_state[curunit];
#endif

	if (state->operand_rgb[operand] == target) {
		return;
	}

	state->operand_rgb[operand] = target;
	dglTexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_RGB + operand, state->operand_rgb[operand]);
}

//
// GL_SetCombineOperandAlpha
//

void GL_SetCombineOperandAlpha(int operand, int target) {
	gl_env_state_t* state;

#ifdef DOOM64_AMIGA
	if (!gl_has_combiner || amiga_virtual_unit) {
		return;     /* combine-only state: see GL_SetTextureMode */
	}
	state = AMIGA_ENV_STATE;
#else
	state = &gl_env_state[curunit];
#endif

	if (state->operand_alpha[operand] == target) {
		return;
	}

	state->operand_alpha[operand] = target;
	dglTexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_ALPHA + operand, state->operand_alpha[operand]);
}

//
// GL_InitTextures
//

void GL_InitTextures(void) {
	CON_DPrintf("--------Initializing textures--------\n");

#ifdef DOOM64_AMIGA
	Amiga_LoadStep("Measuring the textures");
	InitWorldTextures();
	Amiga_LoadStep("Measuring the pictures");
	InitGfxTextures();
	Amiga_LoadStep("Counting the sprites");
	InitSpriteTextures();
#else
	InitWorldTextures();
	InitGfxTextures();
	InitSpriteTextures();
#endif

	G_AddCommand("dumptextures", CMD_DumpTextures, 0);
	G_AddCommand("resettextures", CMD_ResetTextures, 0);
}

//
// GL_PadTextureDims
//

#define MAXTEXSIZE    2048
#define MINTEXSIZE    1

int GL_PadTextureDims(int n) {
	int mask = 1;

	while (mask < 0x40000000) {
		if (n == mask || (n & (mask - 1)) == n) {
			return mask;
		}

		mask <<= 1;
	}
	return n;
}

//
// GL_DumpTextures
// Unbinds all textures from memory
//

void GL_DumpTextures(void) {
	int i;
	int j;
	int p;

	for (i = 0; i < numtextures; i++) {
		GL_UnloadTexture(&textureptr[i][0]);

		for (p = 0; p < numanimdef; p++) {
			int lump = W_GetNumForName(animdefs[p].name) - t_start;

			if (lump != i) {
				continue;
			}

			if (animdefs[p].palette) {
				for (j = 1; j < animdefs[p].frames; j++) {
					GL_UnloadTexture(&textureptr[i][j]);
				}
			}
		}
	}

	for (i = 0; i < numsprtex; i++) {
		for (p = 0; p < spritecount[i]; p++) {
			GL_UnloadTexture(&spriteptr[i][p]);
		}
	}

	for (i = 0; i < numgfx; i++) {
		GL_UnloadTexture(&gfxptr[i]);
	}
}

//
// GL_ResetTextures
// Resets the current texture index
//

void GL_ResetTextures(void) {
	curtexture = cursprite = curgfx = -1;
}

#ifdef DOOM64_AMIGA
/* Options > Video opens a new screen at once (i_video_amiga.c,
 * Amiga_VideoRestart), and a new screen is a new GL context: texture
 * objects do not outlive the old one. Called while the old context is
 * still current: every texture is deleted and its name forgotten, so each
 * is uploaded again into the new context on its next bind (as after
 * upstream's GL_DumpTextures), and the texture unit and env caches start
 * again from GL's defaults. */
void GL_ReleaseTextures(void) {
	int i;

	GL_DumpTextures();
	GL_UnloadTexture(&amiga_capture);
	GL_UnloadTexture(&dummytexture);
	GL_UnloadTexture(&envtexture);
	for (i = 0; i < amiga_env_n; i++) {
		GL_UnloadTexture(&amiga_env_tex[i]);
	}
	amiga_env_n = 0;
	lastenvcolor = 0;
	curunit = has_GL_ARB_multitexture ? -1 : 0;
	for (i = 0; i < GL_MAX_TEX_UNITS; i++) {
		dmemset(&gl_env_state[i], 0, sizeof(gl_env_state_t));
	}
	amiga_virtual_unit = 0;
	GL_ResetTextures();
}
#endif
