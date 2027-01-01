// Emacs style mode select   -*- C -*-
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
// DESCRIPTION: Inlined OpenGL-exclusive functions
//
//-----------------------------------------------------------------------------

#ifdef __OpenBSD__
#include <SDL_opengl.h>
#else
#include <SDL_opengl.h>
#endif

#ifdef __APPLE__
#include <math.h>
#endif

#include "doomdef.h"
#include "doomstat.h"
#include "gl_main.h"
#include "gl_texture.h"
#include "con_console.h"
#include "i_system.h"

#define MAXINDICES  0x10000

word statindice = 0;

static word indicecnt = 0;
static word drawIndices[MAXINDICES];

#ifdef DOOM64_AMIGA
/* the index list for r_scene.c's flats check (Doom64Tune=V): it runs both
 * versions of ProcessFlats on one subsector and compares what each added */
int Amiga_DglIndexCount(void)
{
	return indicecnt;
}

void Amiga_DglSetIndexCount(int n)
{
	indicecnt = (word) n;
}

const unsigned short *Amiga_DglIndices(void)
{
	return drawIndices;
}
#endif

//
// dglLogError
//

#ifdef USE_DEBUG_GLFUNCS
void dglLogError(const char* message, const char* file, int line) {
	GLint err = glGetError();
	if (err != GL_NO_ERROR) {
		char str[64];

		switch (err) {
		case GL_INVALID_ENUM:
			dstrcpy(str, "INVALID_ENUM");
			break;
		case GL_INVALID_VALUE:
			dstrcpy(str, "INVALID_VALUE");
			break;
		case GL_INVALID_OPERATION:
			dstrcpy(str, "INVALID_OPERATION");
			break;
		case GL_STACK_OVERFLOW:
			dstrcpy(str, "STACK_OVERFLOW");
			break;
		case GL_STACK_UNDERFLOW:
			dstrcpy(str, "STACK_UNDERFLOW");
			break;
		case GL_OUT_OF_MEMORY:
			dstrcpy(str, "OUT_OF_MEMORY");
			break;
		default:
			sprintf(str, "0x%x", err);
			break;
		}

		I_Printf("\nGL ERROR (%s) on gl function: %s (file = %s, line = %i)\n\n", str, message, file, line);
		I_Sleep(1);
	}
}
#endif

//
// dglSetVertex
//

static vtx_t* dgl_prevptr = NULL;

void dglSetVertex(vtx_t* vtx) {
#ifdef LOG_GLFUNC_CALLS
	I_Printf("dglSetVertex(vtx=0x%p)\n", vtx);
#endif

	// 20120623 villsa - avoid redundant calls by checking for
	// the previous pointer that was set
	if (dgl_prevptr == vtx) {
		return;
	}

	dglTexCoordPointer(2, GL_FLOAT, sizeof(vtx_t), &vtx->tu);
	dglVertexPointer(3, GL_FLOAT, sizeof(vtx_t), vtx);
	dglColorPointer(4, GL_UNSIGNED_BYTE, sizeof(vtx_t), &vtx->r);

	dgl_prevptr = vtx;
}

//
// dglTriangle
//

void dglTriangle(int v0, int v1, int v2) {
#ifdef LOG_GLFUNC_CALLS
    I_Printf("dglTriangle(v0=%i, v1=%i, v2=%i)\n", v0, v1, v2);
#endif
    if(indicecnt + 3 >= MAXINDICES) {
        I_Error("Triangle indice overflow");
    }

    drawIndices[indicecnt++] = v0;
    drawIndices[indicecnt++] = v1;
    drawIndices[indicecnt++] = v2;
}

//
// dglDrawGeometry
//

#ifdef DOOM64_AMIGA
/* Doom64Tune test switches for the PiStorm3D dark world (2026-11-12):
 *   P  set the three array pointers again before every draw (upstream sets
 *      them once per vertex buffer and refills the buffer in place)
 *   F  hand the colours to GL as floats (a copy) instead of bytes
 *   W  as F, but every colour white: what the picture is without lights
 * and for speed (A/B in one binary, 2026-11-12):
 *   L  lock the arrays around every draw (glLockArraysEXT over the indexed
 *      range): RadeonGL's unlocked glDrawElements emits a whole vertex per
 *      INDEX (walls 6 per 4 vertices, flats 3(n-2) per n); locked it packs
 *      each vertex once and the card follows the 16-bit indices
 *   D  with L: glHint(GL_RGL_DYNAMIC_ARRAYS_HINT, GL_NICEST) when the
 *      library has GL_RGL_dynamic_arrays -- new vertices each draw, so no
 *      upload-cache hashing
 *   l  never lock
 * THE DEFAULT (MEASURED 2026-11-12, -tour on the A4000D, ABCCBA, one
 * binary): where the library has GL_RGL_dynamic_arrays (RadeonGL) the
 * arrays are locked with the hint -- 42.2 -> 47.35 fps (+12.2%), GL command
 * dwords 2.9M -> 0.8M; elsewhere (PiStorm3D 30.0: L was 3% slower) not. */

#define AMIGA_FCOLOR_MAX 65536    /* the indices are 16 bits */
static float *amiga_fcolor;         /* allocated on the first F draw */
static int amiga_dgl_tune = -1;     /* -1: not yet read for this context */

/* a new GL context (Options > Video, Amiga_VideoRestart): the array
 * pointers and the dynamic-arrays hint are set again on the first draw */
void Amiga_DglResetPointers(void)
{
	dgl_prevptr = NULL;
}

void Amiga_DglNewContext(void)
{
	amiga_dgl_tune = -1;
	dgl_prevptr = NULL;
	indicecnt = 0;
}
#endif

#ifdef DOOM64_AMIGA
extern unsigned long amiga_stat_draws, amiga_stat_indices;
static int amiga_imm_max;      /* draws of up to this many indices: glBegin */

/* The current colour carries over from vertex to vertex (GL's current
 * colour), so a vertex of the same colour as the one before needs no
 * glColor4ub: a sprite's four vertices share one (MEASURED 2026-11-15, the
 * A4000D's MAP33: the sprites' immediate calls are where their draw time
 * goes). */
#define AMIGA_SAME_COLOR(p, q) ((p)->r == (q)->r && (p)->g == (q)->g && (p)->b == (q)->b && (p)->a == (q)->a)

/* the sprite batches (r_drawlist.c) raise it for their draws of several
 * quads; returns the limit before */
int Amiga_DglImmediateLimit(int n) {
	int old = amiga_imm_max;

	if (amiga_dgl_tune >= 0 && old > 0) {
		amiga_imm_max = n;
	}
	return old;
}
static int amiga_imm_strips;   /* a quad's six indices as a strip or fan of four */
#endif

void dglDrawGeometry(int count, vtx_t* vtx) {
#ifdef LOG_GLFUNC_CALLS
	I_Printf("dglDrawGeometry(count=0x%x, vtx=0x%p)\n", count, vtx);
#endif

#ifdef DOOM64_AMIGA
	{
		int tune = amiga_dgl_tune;
		int i, n;

		if (tune < 0) {
			const char* ext = (const char*)dglGetString(GL_EXTENSIONS);
			int rgl_dyn = ext != NULL && strstr(ext, "GL_RGL_dynamic_arrays") != NULL;

			tune = (Amiga_Tune('P') ? 1 : 0) | (Amiga_Tune('F') ? 2 : 0) |
			       (Amiga_Tune('W') ? 6 : 0);
			/* locked by default where the dynamic-arrays hint exists */
			if (Amiga_Tune('L') || (rgl_dyn && !Amiga_Tune('l')))
				tune |= 8;
			if ((tune & 8) && rgl_dyn && (Amiga_Tune('D') || !Amiga_Tune('L')))
				dglHint(0x52474c03 /* GL_RGL_DYNAMIC_ARRAYS_HINT */, GL_NICEST);
			I_Printf("[amiga] arrays %s%s\n", (tune & 8) ? "locked per draw" : "not locked",
				 ((tune & 8) && rgl_dyn) ? ", dynamic-arrays hint" : "");
			if ((tune & 2) && amiga_fcolor == NULL) {
				amiga_fcolor = malloc(4 * AMIGA_FCOLOR_MAX * sizeof(float));
				if (amiga_fcolor == NULL)
					tune &= ~2;
			}
			amiga_dgl_tune = tune;
			amiga_imm_max = Amiga_Tune('i') ? 0 : 6;
			amiga_imm_strips = !Amiga_Tune('t');
		}
		if (tune & 1) {
			dglTexCoordPointer(2, GL_FLOAT, sizeof(vtx_t), &vtx->tu);
			dglVertexPointer(3, GL_FLOAT, sizeof(vtx_t), vtx);
			dglColorPointer(4, GL_UNSIGNED_BYTE, sizeof(vtx_t), &vtx->r);
			dgl_prevptr = vtx;
		}
		if (tune & 2) {
			n = 0;
			for (i = 0; i < indicecnt; i++)
				if (drawIndices[i] >= n)
					n = drawIndices[i] + 1;
			if (n > AMIGA_FCOLOR_MAX)
				n = AMIGA_FCOLOR_MAX;
			for (i = 0; i < n; i++) {
				if (tune & 4) {
					amiga_fcolor[i * 4 + 0] = amiga_fcolor[i * 4 + 1] = amiga_fcolor[i * 4 + 2] = 1.0f;
				} else {
					amiga_fcolor[i * 4 + 0] = vtx[i].r * (1.0f / 255.0f);
					amiga_fcolor[i * 4 + 1] = vtx[i].g * (1.0f / 255.0f);
					amiga_fcolor[i * 4 + 2] = vtx[i].b * (1.0f / 255.0f);
				}
				amiga_fcolor[i * 4 + 3] = vtx[i].a * (1.0f / 255.0f);
			}
			dglColorPointer(4, GL_FLOAT, 0, amiga_fcolor);
			dglDrawElements(GL_TRIANGLES, indicecnt, GL_UNSIGNED_SHORT, drawIndices);
			dglColorPointer(4, GL_UNSIGNED_BYTE, sizeof(vtx_t), &dgl_prevptr->r);
		} else if (amiga_imm_max > 0 && indicecnt <= amiga_imm_max) {
			/* A quad or less (a sprite: 76 of MAP33's 103 draws a frame)
			 * through glBegin/glEnd: RadeonGL's array draw costs some 120
			 * us a draw on the A4000D whatever its size (the lock, the
			 * upload cache, the validation; MEASURED 2026-11-14). The
			 * same vertices, colours and texture coordinates.
			 * Doom64Tune=i: arrays for every draw. */
			const vtx_t* v;
			const word* d = drawIndices;
			int quad[4];
			int mode = GL_TRIANGLES;

			/* Two triangles sharing an edge as a strip or a fan of four
			 * vertices: the same two triangles, their vertices in the same
			 * order -- a sprite's (0,1,2)(3,2,1) is the strip 0,1,2,3, whose
			 * second triangle GL forms as (2,1,3); (a,b,c)(a,c,d) is the
			 * fan a,b,c,d. Doom64Tune=t: six vertices as triangles. */
			if (indicecnt == 6 && amiga_imm_strips) {
				if (d[3] == d[2] && d[4] == d[1]) {
					mode = GL_TRIANGLE_STRIP;
				}
				else if (d[3] == d[0] && d[4] == d[2]) {
					mode = GL_TRIANGLE_FAN;
				}
			}
			if (mode != GL_TRIANGLES) {
				quad[0] = d[0];
				quad[1] = d[1];
				quad[2] = d[2];
				quad[3] = d[5];
				dglBegin(mode);
				for (i = 0; i < 4; i++) {
					v = &vtx[quad[i]];
					dglTexCoord2f(v->tu, v->tv);
					if (i == 0 || !AMIGA_SAME_COLOR(v, &vtx[quad[i - 1]]))
						dglColor4ub(v->r, v->g, v->b, v->a);
					dglVertex3f(v->x, v->y, v->z);
				}
				dglEnd();
			}
			else {
				dglBegin(GL_TRIANGLES);
				for (i = 0; i < indicecnt; i++) {
					v = &vtx[drawIndices[i]];
					dglTexCoord2f(v->tu, v->tv);
					if (i == 0 || !AMIGA_SAME_COLOR(v, &vtx[drawIndices[i - 1]]))
						dglColor4ub(v->r, v->g, v->b, v->a);
					dglVertex3f(v->x, v->y, v->z);
				}
				dglEnd();
			}
		} else if (tune & 8) {
			n = 0;
			for (i = 0; i < indicecnt; i++)
				if (drawIndices[i] >= n)
					n = drawIndices[i] + 1;
			glLockArrays(0, n);     /* minigl.library's own (GL_EXT_compiled_vertex_array) */
			dglDrawElements(GL_TRIANGLES, indicecnt, GL_UNSIGNED_SHORT, drawIndices);
			glUnlockArrays();
		} else {
			dglDrawElements(GL_TRIANGLES, indicecnt, GL_UNSIGNED_SHORT, drawIndices);
		}
	}
#else
	dglDrawElements(GL_TRIANGLES, indicecnt, GL_UNSIGNED_SHORT, drawIndices);
#endif

	if (devparm) {
		statindice += indicecnt;
	}
#ifdef DOOM64_AMIGA
	amiga_stat_draws++;
	amiga_stat_indices += indicecnt;
#endif

	indicecnt = 0;
}

#ifdef DOOM64_AMIGA
/* draws and indices over a run, printed at -quitafter (Amiga_DglReport) */
unsigned long amiga_stat_draws, amiga_stat_indices;

void Amiga_DglReport(unsigned long frames) {
	if (frames > 0) {
		extern unsigned long amiga_stat_tagdraws[4];
		extern unsigned long amiga_stat_sprites, amiga_stat_sprite_same, amiga_stat_sprite_keys;

		I_Printf("[amiga] draws: %lu a frame, %lu indices a frame (%lu a draw); "
			"lists 0-3: %lu %lu %lu %lu a frame\n",
			amiga_stat_draws / frames, amiga_stat_indices / frames,
			amiga_stat_draws ? amiga_stat_indices / amiga_stat_draws : 0,
			amiga_stat_tagdraws[0] / frames, amiga_stat_tagdraws[1] / frames,
			amiga_stat_tagdraws[2] / frames, amiga_stat_tagdraws[3] / frames);
		{
			extern unsigned long amiga_stat_sprite_draws;

			if (amiga_stat_sprites) {
				I_Printf("[amiga] sprites with the same texture and state as the one before: %lu of %lu; "
					"distinct texture+state keys %lu a frame\n",
					amiga_stat_sprite_same, amiga_stat_sprites, amiga_stat_sprite_keys / frames);
			}
			I_Printf("[amiga] sprite draws %lu a frame\n", amiga_stat_sprite_draws / frames);
		}

	}
}
#endif

//
// dglViewFrustum
//

void dglViewFrustum(int width, int height, rfloat fovy, rfloat znear) {
	rfloat left;
	rfloat right;
	rfloat bottom;
	rfloat top;
	rfloat aspect;
	rfloat m[16];

#ifdef LOG_GLFUNC_CALLS
	I_Printf("dglViewFrustum(width=%i, height=%i, fovy=%f, znear=%f)\n", width, height, fovy, znear);
#endif

	aspect = (rfloat)width / (rfloat)height;
	top = znear * (rfloat)tan((double)fovy * M_PI / 360.0f);
	bottom = -top;
	left = bottom * aspect;
	right = top * aspect;

	m[0] = (2 * znear) / (right - left);
	m[4] = 0;
	m[8] = (right + left) / (right - left);
	m[12] = 0;

	m[1] = 0;
	m[5] = (2 * znear) / (top - bottom);
	m[9] = (top + bottom) / (top - bottom);
	m[13] = 0;

	m[2] = 0;
	m[6] = 0;
	m[10] = -1;
	m[14] = -2 * znear;

	m[3] = 0;
	m[7] = 0;
	m[11] = -1;
	m[15] = 0;

	dglMultMatrixf(m);
}

//
// dglSetVertexColor
//

void dglSetVertexColor(vtx_t* v, rcolor c, word count) {
	int i = 0;
#ifdef LOG_GLFUNC_CALLS
	I_Printf("dglSetVertexColor(v=0x%p, c=0x%x, count=0x%x)\n", v, c, count);
#endif
#ifdef DOOM64_AMIGA
	/* the bytes R, G, B, A whatever the CPU's byte order */
	c = AMIGA_RGBA_BYTES(c);
#endif
	for (i = 0; i < count; i++) {
		*(rcolor*)&v[i].r = c;
	}
}

//
// dglGetColorf
//

void dglGetColorf(rcolor color, float* argb) {
#ifdef LOG_GLFUNC_CALLS
	I_Printf("dglGetColorf(color=0x%x, argb=0x%p)\n", color, argb);
#endif
	argb[3] = (float)((color >> 24) & 0xff) / 255.0f;
	argb[2] = (float)((color >> 16) & 0xff) / 255.0f;
	argb[1] = (float)((color >> 8) & 0xff) / 255.0f;
	argb[0] = (float)(color & 0xff) / 255.0f;
}

//
// dglTexCombReplace
//

void dglTexCombReplace(void) {
#ifdef LOG_GLFUNC_CALLS
	I_Printf("dglTexCombReplace\n");
#endif
	GL_SetTextureMode(GL_COMBINE_ARB);
	GL_SetCombineState(GL_REPLACE);
	GL_SetCombineSourceRGB(0, GL_TEXTURE);
	GL_SetCombineOperandRGB(0, GL_SRC_COLOR);
}

//
// dglTexCombColor
//

void dglTexCombColor(int t, rcolor c, int func) {
	float f[4];
#ifdef LOG_GLFUNC_CALLS
	I_Printf("dglTexCombColor(t=0x%x, c=0x%x)\n", t, c);
#endif
	dglGetColorf(c, f);
	GL_SetTextureMode(GL_COMBINE_ARB);
	GL_SetEnvColor(f);
	GL_SetCombineState(func);
	GL_SetCombineSourceRGB(0, t);
	GL_SetCombineOperandRGB(0, GL_SRC_COLOR);
	GL_SetCombineSourceRGB(1, GL_CONSTANT);
	GL_SetCombineOperandRGB(1, GL_SRC_COLOR);
}

//
// dglTexCombColorf
//

void dglTexCombColorf(int t, float* f, int func) {
#ifdef LOG_GLFUNC_CALLS
	I_Printf("dglTexCombColorf(t=0x%x, f=%p)\n", t, f);
#endif
	GL_SetTextureMode(GL_COMBINE_ARB);
	GL_SetEnvColor(f);
	GL_SetCombineState(func);
	GL_SetCombineSourceRGB(0, t);
	GL_SetCombineOperandRGB(0, GL_SRC_COLOR);
	GL_SetCombineSourceRGB(1, GL_CONSTANT);
	GL_SetCombineOperandRGB(1, GL_SRC_COLOR);
}

//
// dglTexCombModulate
//

void dglTexCombModulate(int t, int s) {
#ifdef LOG_GLFUNC_CALLS
	I_Printf("dglTexCombFinalize(t=0x%x)\n", t);
#endif
	GL_SetTextureMode(GL_COMBINE_ARB);
	GL_SetCombineState(GL_MODULATE);
	GL_SetCombineSourceRGB(0, t);
	GL_SetCombineOperandRGB(0, GL_SRC_COLOR);
	GL_SetCombineSourceRGB(1, s);
	GL_SetCombineOperandRGB(1, GL_SRC_COLOR);
}

//
// dglTexCombAdd
//

void dglTexCombAdd(int t, int s) {
#ifdef LOG_GLFUNC_CALLS
	I_Printf("dglTexCombFinalize(t=0x%x)\n", t);
#endif
	GL_SetTextureMode(GL_COMBINE_ARB);
	GL_SetCombineState(GL_ADD);
	GL_SetCombineSourceRGB(0, t);
	GL_SetCombineOperandRGB(0, GL_SRC_COLOR);
	GL_SetCombineSourceRGB(1, s);
	GL_SetCombineOperandRGB(1, GL_SRC_COLOR);
}

//
// dglTexCombInterpolate
//

void dglTexCombInterpolate(int t, float a) {
	float f[4];
#ifdef LOG_GLFUNC_CALLS
	I_Printf("dglTexCombInterpolate(t=0x%x, a=%f)\n", t, a);
#endif
	f[0] = f[1] = f[2] = 0.0f;
	f[3] = a;

	GL_SetTextureMode(GL_COMBINE_ARB);
	GL_SetCombineState(GL_INTERPOLATE);
	GL_SetEnvColor(f);
	GL_SetCombineSourceRGB(0, GL_TEXTURE);
	GL_SetCombineOperandRGB(0, GL_SRC_COLOR);
	GL_SetCombineSourceRGB(1, t);
	GL_SetCombineOperandRGB(1, GL_SRC_COLOR);
	GL_SetCombineSourceRGB(2, GL_CONSTANT);
	GL_SetCombineOperandRGB(2, GL_SRC_ALPHA);
}

//
// dglTexCombReplaceAlpha
//

void dglTexCombReplaceAlpha(int t) {
#ifdef LOG_GLFUNC_CALLS
	I_Printf("dglTexCombReplaceAlpha(t=0x%x)\n", t);
#endif
	GL_SetTextureMode(GL_COMBINE_ARB);
	GL_SetCombineStateAlpha(GL_MODULATE);
	GL_SetCombineSourceAlpha(0, t);
	GL_SetCombineOperandAlpha(0, GL_SRC_ALPHA);
	GL_SetCombineSourceAlpha(1, GL_PRIMARY_COLOR);
	GL_SetCombineOperandAlpha(1, GL_SRC_ALPHA);
}
