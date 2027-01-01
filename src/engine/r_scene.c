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
// DESCRIPTION:
//
//-----------------------------------------------------------------------------

#include "doomdef.h"
#include "doomstat.h"
#include "gl_main.h"
#include "gl_texture.h"
#include "r_local.h"
#include "r_sky.h"
#include "r_drawlist.h"

CVAR_EXTERNAL(r_texturecombiner);
CVAR_EXTERNAL(i_interpolateframes);
CVAR_EXTERNAL(r_fog);
CVAR_EXTERNAL(r_rendersprites);
CVAR_EXTERNAL(st_flashoverlay);
#ifdef DOOM64_AMIGA
CVAR_EXTERNAL(r_nearclip);
#endif

//
// ProcessWalls
//

static boolean ProcessWalls(vtxlist_t* vl, int* drawcount) {
	seg_t* seg = (seg_t*)vl->data;
	sector_t* sec = seg->frontsector;

	bspColor[LIGHT_FLOOR] = R_GetSectorLight(0xff, sec->colors[LIGHT_FLOOR]);
	bspColor[LIGHT_CEILING] = R_GetSectorLight(0xff, sec->colors[LIGHT_CEILING]);
	bspColor[LIGHT_THING] = R_GetSectorLight(0xff, sec->colors[LIGHT_THING]);
	bspColor[LIGHT_UPRWALL] = R_GetSectorLight(0xff, sec->colors[LIGHT_UPRWALL]);
	bspColor[LIGHT_LWRWALL] = R_GetSectorLight(0xff, sec->colors[LIGHT_LWRWALL]);

	if (!vl->callback(seg, &drawVertex[*drawcount])) {
		return false;
	}

	dglTriangle(*drawcount + 0, *drawcount + 1, *drawcount + 2);
	dglTriangle(*drawcount + 3, *drawcount + 2, *drawcount + 1);

	*drawcount += 4;

	return true;
}

//
// ProcessFlats
//

#ifdef DOOM64_AMIGA
#define ProcessFlats ProcessFlatsUpstream
#endif
static boolean ProcessFlats(vtxlist_t* vl, int* drawcount) {
	int j;
	fixed_t tx;
	fixed_t ty;
	leaf_t* leaf;
	subsector_t* ss;
	sector_t* sector;
	int count;

	ss = (subsector_t*)vl->data;
	leaf = &leafs[ss->leaf];
	sector = ss->sector;
	count = *drawcount;

	for (j = 0; j < ss->numleafs - 2; j++) {
		dglTriangle(count, count + 1 + j, count + 2 + j);
	}

	// need to keep texture coords small to avoid
	// floor 'wobble' due to rounding errors on some cards
	// make relative to first vertex, not (0,0)
	// which is arbitary anyway

	tx = (leaf->vertex->x >> 6) & ~(FRACUNIT - 1);
	ty = (leaf->vertex->y >> 6) & ~(FRACUNIT - 1);

	for (j = 0; j < ss->numleafs; j++) {
		int idx;
		vtx_t* v = &drawVertex[count];

		if (vl->flags & DLF_CEILING) {
			leaf = &leafs[(ss->leaf + (ss->numleafs - 1)) - j];
		}
		else {
			leaf = &leafs[ss->leaf + j];
		}

		v->x = F2D3D(leaf->vertex->x);
		v->y = F2D3D(leaf->vertex->y);

		if (vl->flags & DLF_CEILING) {
			if (i_interpolateframes.value) {
				v->z = F2D3D(sector->frame_z2[1]);
			}
			else {
				v->z = F2D3D(sector->ceilingheight);
			}
		}
		else {
			if (i_interpolateframes.value) {
				v->z = F2D3D(sector->frame_z1[1]);
			}
			else {
				v->z = F2D3D(sector->floorheight);
			}
		}

		v->tu = F2D3D((leaf->vertex->x >> 6) - tx);
		v->tv = -F2D3D((leaf->vertex->y >> 6) - ty);

		// set the mapping offsets for scrolling floors/ceilings
		if ((!(vl->flags & DLF_CEILING) && sector->flags & MS_SCROLLFLOOR) ||
			(vl->flags & DLF_CEILING && sector->flags & MS_SCROLLCEILING)) {
			v->tu += F2D3D(sector->xoffset >> 6);
			v->tv += F2D3D(sector->yoffset >> 6);
		}

		v->a = 0xff;

		if (vl->flags & DLF_CEILING) {
			idx = sector->colors[LIGHT_CEILING];
		}
		else {
			idx = sector->colors[LIGHT_FLOOR];
		}

		R_LightToVertex(v, idx, 1);

		//
		// water layer 1
		//
		if (vl->flags & DLF_WATER1) {
			v->tv -= F2D3D(scrollfrac >> 6);
			v->a = 0xA0;
		}

		//
		// water layer 2
		//
		if (vl->flags & DLF_WATER2) {
			v->tu += F2D3D(scrollfrac >> 6);
		}

		count++;
	}

	*drawcount = count;

	return true;
}

#ifdef DOOM64_AMIGA
#undef ProcessFlats
/* ProcessFlats with everything that is the same for the whole subsector --
 * the height, the light, the scroll offsets, the flags -- worked out once
 * before the vertex loop instead of once per vertex (the flats were ~5% of
 * the A4000D's frame, 2026-11-12). The additions to tu and tv keep
 * upstream's order: the same bits on the 060, whose float adds round to
 * single after every step (Emu68 runs them in double). */
static boolean ProcessFlatsHoisted(vtxlist_t* vl, int* drawcount) {
	int j, n, count, step, water1, water2, scroll;
	fixed_t tx, ty;
	leaf_t* leaf;
	subsector_t* ss;
	sector_t* sector;
	light_t* light;
	vtx_t* v;
	rfloat z, su = 0, sv = 0, wf = 0;
	byte r, g, b, a;

	ss = (subsector_t*)vl->data;
	sector = ss->sector;
	n = ss->numleafs;
	count = *drawcount;

	for (j = 0; j < n - 2; j++) {
		dglTriangle(count, count + 1 + j, count + 2 + j);
	}

	leaf = &leafs[ss->leaf];
	tx = (leaf->vertex->x >> 6) & ~(FRACUNIT - 1);
	ty = (leaf->vertex->y >> 6) & ~(FRACUNIT - 1);

	if (vl->flags & DLF_CEILING) {
		leaf = &leafs[ss->leaf + n - 1];
		step = -1;
		z = F2D3D(i_interpolateframes.value ? sector->frame_z2[1] : sector->ceilingheight);
		scroll = (sector->flags & MS_SCROLLCEILING) != 0;
		light = &lights[sector->colors[LIGHT_CEILING]];
	}
	else {
		step = 1;
		z = F2D3D(i_interpolateframes.value ? sector->frame_z1[1] : sector->floorheight);
		scroll = (sector->flags & MS_SCROLLFLOOR) != 0;
		light = &lights[sector->colors[LIGHT_FLOOR]];
	}
	if (scroll) {
		su = F2D3D(sector->xoffset >> 6);
		sv = F2D3D(sector->yoffset >> 6);
	}
	water1 = (vl->flags & DLF_WATER1) != 0;
	water2 = (vl->flags & DLF_WATER2) != 0;
	if (water1 || water2)
		wf = F2D3D(scrollfrac >> 6);
	r = light->active_r;
	g = light->active_g;
	b = light->active_b;
	a = water1 ? 0xA0 : 0xff;

	v = &drawVertex[count];
	for (j = 0; j < n; j++, leaf += step, v++) {
		fixed_t x = leaf->vertex->x, y = leaf->vertex->y;
		rfloat tu, tv;

		v->x = F2D3D(x);
		v->y = F2D3D(y);
		v->z = z;
		tu = F2D3D((x >> 6) - tx);
		tv = -F2D3D((y >> 6) - ty);
		if (scroll) {
			tu += su;
			tv += sv;
		}
		if (water1)
			tv -= wf;
		if (water2)
			tu += wf;
		v->tu = tu;
		v->tv = tv;
		v->r = r;
		v->g = g;
		v->b = b;
		v->a = a;
	}

	*drawcount = count + n;

	return true;
}

/* Doom64Tune=V: both versions on every subsector, compared byte for byte
 * (vertices and indices). Each subsector is compared twice: once as the
 * level has it, once with water layers 1 and 2, scrolling and odd offsets
 * forced on for the comparison only (restored before upstream's version
 * draws the frame) -- so the branches no early map has (MAP01, 02, 04, 09:
 * no scrolling flats, no water) are checked on every subsector too.
 * The totals come at -quitafter. */
#define FLATS_VMAX 1024
static unsigned long flats_calls, flats_bad, flats_skipped, flats_cov[4];

static void FlatsCompare(vtxlist_t* vl, int* drawcount, const char* what) {
	static vtx_t vbuf[FLATS_VMAX];
	static unsigned short ibuf[FLATS_VMAX * 3];
	subsector_t* ss = (subsector_t*)vl->data;
	int c0 = *drawcount, i0 = Amiga_DglIndexCount(), n, ni, scroll;
	const unsigned short* idx;

	ProcessFlatsHoisted(vl, drawcount);
	n = *drawcount - c0;
	ni = Amiga_DglIndexCount() - i0;
	*drawcount = c0;
	Amiga_DglSetIndexCount(i0);
	if (n > FLATS_VMAX || ni > FLATS_VMAX * 3) {
		flats_skipped++;
		return;
	}
	idx = Amiga_DglIndices();
	memcpy(vbuf, &drawVertex[c0], n * sizeof(vtx_t));
	memcpy(ibuf, &idx[i0], ni * sizeof(unsigned short));
	ProcessFlatsUpstream(vl, drawcount);

	flats_calls++;
	if (vl->flags & DLF_CEILING)
		flats_cov[0]++;
	scroll = (vl->flags & DLF_CEILING) ? (ss->sector->flags & MS_SCROLLCEILING) : (ss->sector->flags & MS_SCROLLFLOOR);
	if (scroll)
		flats_cov[1]++;
	if (vl->flags & DLF_WATER1)
		flats_cov[2]++;
	if (vl->flags & DLF_WATER2)
		flats_cov[3]++;
	if (*drawcount - c0 != n || Amiga_DglIndexCount() - i0 != ni ||
	    memcmp(vbuf, &drawVertex[c0], n * sizeof(vtx_t)) != 0 ||
	    memcmp(ibuf, &idx[i0], ni * sizeof(unsigned short)) != 0) {
		if (flats_bad++ < 5) {
			int k;

			for (k = 0; k < n && memcmp(&vbuf[k], &drawVertex[c0 + k], sizeof(vtx_t)) == 0; k++)
				;
			I_Printf("[flats] MISMATCH (%s) subsector %d flags 0x%x: %d/%d vertices, %d/%d indices, first vertex %d\n",
				 what, (int) (ss - subsectors), vl->flags, n, *drawcount - c0, ni,
				 Amiga_DglIndexCount() - i0, k);
		}
	}
	*drawcount = c0;
	Amiga_DglSetIndexCount(i0);
}

static boolean ProcessFlatsVerify(vtxlist_t* vl, int* drawcount) {
	subsector_t* ss = (subsector_t*)vl->data;
	sector_t* sec = ss->sector;
	int vflags = vl->flags, sflags = sec->flags;
	fixed_t xo = sec->xoffset, yo = sec->yoffset, sf = scrollfrac;

	vl->flags |= DLF_WATER1 | DLF_WATER2;
	sec->flags |= MS_SCROLLFLOOR | MS_SCROLLCEILING;
	sec->xoffset = 0x01234567;
	sec->yoffset = -0x00765433;
	scrollfrac = 0x00abcdef;
	FlatsCompare(vl, drawcount, "forced");
	vl->flags = vflags;
	sec->flags = sflags;
	sec->xoffset = xo;
	sec->yoffset = yo;
	scrollfrac = sf;

	FlatsCompare(vl, drawcount, "level");
	return ProcessFlatsUpstream(vl, drawcount);
}

void Amiga_FlatsReport(void)
{
	if (flats_calls == 0 && flats_skipped == 0)
		return;
	I_Printf("[flats] check: %lu comparisons, %lu mismatches, %lu skipped (too big); "
		 "ceilings %lu, scrolling %lu, water1 %lu, water2 %lu\n", flats_calls, flats_bad,
		 flats_skipped, flats_cov[0], flats_cov[1], flats_cov[2], flats_cov[3]);
}

/* Doom64Tune=X uses upstream's version (an A/B in one binary), V checks
 * the two against each other */
static boolean ProcessFlats(vtxlist_t* vl, int* drawcount) {
	static int mode = -1;

	if (mode < 0)
		mode = Amiga_Tune('X') ? 1 : Amiga_Tune('V') ? 2 : 0;
	if (mode == 1)
		return ProcessFlatsUpstream(vl, drawcount);
	if (mode == 2)
		return ProcessFlatsVerify(vl, drawcount);
	return ProcessFlatsHoisted(vl, drawcount);
}
#endif

#ifdef DOOM64_AMIGA
/* for worldstat_amiga.c */
void Amiga_WorldProcs(boolean(**walls)(vtxlist_t*, int*), boolean(**flats)(vtxlist_t*, int*)) {
	*walls = ProcessWalls;
	*flats = ProcessFlats;
}
#endif

//
// ProcessSprites
//

static boolean ProcessSprites(vtxlist_t* vl, int* drawcount) {
	visspritelist_t* vis;
	mobj_t* mobj;

	vis = (visspritelist_t*)vl->data;
	mobj = vis->spr;

	if (!mobj) {
		return false;
	}

	if (!vl->callback(vis, &drawVertex[*drawcount])) {
		return false;
	}

	GL_SetState(GLSTATE_CULL, !(mobj->flags & MF_RENDERLASER));

	dglTriangle(*drawcount + 0, *drawcount + 1, *drawcount + 2);
	dglTriangle(*drawcount + 3, *drawcount + 2, *drawcount + 1);

	*drawcount += 4;

	return true;
}

//
// SetupFog
//
// Fog is handled via RGB colour combinations.  This includes
// fog color.  Fog distance and density are included
// but are not RGB values themselves, but integers.
// The factor for fog density is based on values from the original N64 version.
//

static void SetupFog(void) {
	dglFogi(GL_FOG_MODE, GL_LINEAR);

    // don't render fog in wireframe mode
    if(r_fillmode.value <= 0) {
        return;
    }

#ifdef DOOM64_AMIGA
	/* Doom64Tune=G: no fog at all (a test switch for the PiStorm3D dark
	 * world, 2026-11-12) */
	if (Amiga_Tune('G')) {
		dglDisable(GL_FOG);
		return;
	}
#endif
	if (!skyflatnum) {
		dglDisable(GL_FOG);
	}
	else if (r_fog.value) {
		rfloat color[4] = { 0, 0, 0, 0 };
		rcolor fogcolor = 0;
		int fognear = 0;
		int fogfactor;

		// density factors range from 990 to 900
		// each step in density is suppose to be (128 * 1000)
		// 985 is the default if no sky is present at all

		fognear = sky ? sky->fognear : 985;
		fogfactor = (1000 - fognear);

		if (fogfactor <= 0) {
			fogfactor = 1;
		}

		dglEnable(GL_FOG);

		// do exponential fog if color is black
		if (sky && (sky->fogcolor & 0xFFFFFF) != 0) {
			int min;
			int max;

			max = 128000 / fogfactor;
			min = ((fognear - 500) * 256) / fogfactor;

			fogcolor = sky->fogcolor;
			dglFogi(GL_FOG_MODE, GL_EXP);
			dglFogf(GL_FOG_DENSITY, 14.0f / (max + min));
		}
		// do linear rendering for colored fog
		else {
			float min;
			float max;
			float position;

			position = ((float)fogfactor / 1000.0f);

			if (position <= 0.0f) {
				position = 0.00001f;
			}

			min = 5.0f / position;
			max = 30.0f / position;

			dglFogf(GL_FOG_START, min);
			dglFogf(GL_FOG_END, max);
		}

		dglGetColorf(fogcolor, color);
		dglFogfv(GL_FOG_COLOR, color);
	}
}

//
// R_SetViewMatrix
//

void R_SetViewMatrix(void) {
	dglMatrixMode(GL_PROJECTION);
	dglLoadIdentity();
#ifdef DOOM64_AMIGA
	/* the world only: the sky draws without the depth test (r_nearclip,
	 * r_main.c) */
	dglViewFrustum(video_width, video_height, r_fov.value,
		r_nearclip.value >= 0.1f && r_nearclip.value <= 16.0f ? r_nearclip.value : 5.0f);
#else
	dglViewFrustum(video_width, video_height, r_fov.value, 0.1f);
#endif
	dglMatrixMode(GL_MODELVIEW);
	dglLoadIdentity();
	dglRotatef(-TRUEANGLES(viewpitch), 1.0f, 0.0f, 0.0f);
	dglRotatef(-TRUEANGLES(viewangle) + 90.0f, 0.0f, 0.0f, 1.0f);
	dglTranslatef(-fviewx, -fviewy, -fviewz);
}

//
// R_RenderWorld
//

void R_RenderWorld(void) {
    SetupFog();

    dglEnable(GL_DEPTH_TEST);

    DL_BeginDrawList(r_fillmode.value >= 1, r_texturecombiner.value >= 1);

    // setup texture environment for effects
    if(r_texturecombiner.value) {
        if(!nolights) {
            GL_UpdateEnvTexture(WHITE);
            GL_SetTextureUnit(1, true);
            dglTexCombModulate(GL_PREVIOUS, GL_PRIMARY_COLOR);
        }

        if(st_flashoverlay.value <= 0) {
            GL_SetTextureUnit(2, true);
            dglTexCombColor(GL_PREVIOUS, flashcolor, GL_ADD);
        }

        dglTexCombReplaceAlpha(GL_TEXTURE0_ARB);

        GL_SetTextureUnit(0, true);
    }
    else {
        GL_SetTextureUnit(1, true);
        GL_SetTextureMode(GL_ADD);
        GL_SetTextureUnit(0, true);

        if(nolights) {
            GL_SetTextureMode(GL_REPLACE);
        }
    }

    dglEnable(GL_ALPHA_TEST);

    // begin draw list loop

    // -------------- Draw walls (segs) --------------------------

#ifdef DOOM64_AMIGA
    Amiga_PhaseMark(PH_WALLS);
#endif
    DL_ProcessDrawList(DLT_WALL, ProcessWalls);

    // -------------- Draw floors/ceilings (leafs) ---------------

#ifdef DOOM64_AMIGA
    Amiga_PhaseMark(PH_FLATS);
#endif
    GL_SetState(GLSTATE_BLEND, 1);
    DL_ProcessDrawList(DLT_FLAT, ProcessFlats);

    // -------------- Draw things (sprites) ----------------------

    if(devparm) {
        spriteRenderTic = I_GetTimeMS();
    }

#ifdef DOOM64_AMIGA
    Amiga_PhaseMark(PH_SPRSETUP);
#endif
    if(r_rendersprites.value) {
        R_SetupSprites();
    }

#ifdef DOOM64_AMIGA
    Amiga_PhaseMark(PH_SPRDRAW);
#endif
    dglDepthMask(GL_FALSE);
    DL_ProcessDrawList(DLT_SPRITE, ProcessSprites);
#ifdef DOOM64_AMIGA
    Amiga_PhaseMark(PH_POST);
#endif

    // -------------- Restore states -----------------------------

    dglDisable(GL_ALPHA_TEST);
    dglDepthMask(GL_TRUE);
    dglDisable(GL_FOG);
    dglDisable(GL_DEPTH_TEST);

    GL_SetOrthoScale(1.0f);
    GL_SetState(GLSTATE_BLEND, 0);
    GL_SetState(GLSTATE_CULL, 1);
    GL_SetDefaultCombiner();

    // villsa 12152013 - make sure we're using the default blend function
    dglBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}
