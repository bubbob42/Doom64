// Emacs style mode select   -*- C -*-
//-----------------------------------------------------------------------------
//
// Copyright(C) 1993-1997 Id Software, Inc.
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
// DESCRIPTION: Main rendering code.
//
//-----------------------------------------------------------------------------

#include <math.h>

#include "doomdef.h"
#include "doomstat.h"
#include "i_video.h"
#include "d_devstat.h"
#include "r_local.h"
#include "r_sky.h"
#include "r_clipper.h"
#include "gl_texture.h"
#include "gl_main.h"
#include "m_fixed.h"
#include "tables.h"
#include "i_system.h"
#include "m_random.h"
#include "d_net.h"
#include "p_local.h"
#include "z_zone.h"
#include "con_console.h"
#include "r_drawlist.h"
#include "gl_draw.h"
#include "g_actions.h"

lumpinfo_t* lumpinfo;
int             skytexture;

fixed_t         viewx = 0;
fixed_t         viewy = 0;
fixed_t         viewz = 0;
float           fviewx = 0;
float           fviewy = 0;
float           fviewz = 0;
angle_t         viewangle = 0;
angle_t         viewpitch = 0;
fixed_t         quakeviewx = 0;
fixed_t         quakeviewy = 0;
rcolor          flashcolor = 0;
angle_t         viewangleoffset = 0;
float           viewoffset = 0;
float           viewsin[2];
float           viewcos[2];
player_t* renderplayer;

// [d64] for the interpolated water flats
fixed_t         scrollfrac;

int             logoAlpha = 0;

int             vertCount = 0;
unsigned int    renderTic = 0;
unsigned int    spriteRenderTic = 0;
unsigned int    glBindCalls = 0;

boolean        bRenderSky = false;

CVAR(r_fov, 74.0);
#ifdef DOOM64_AMIGA
/* the near clipping plane in map units. Upstream's 0.1 leaves a 16-bit depth
 * buffer (RadeonGL, every MiniGL) a step of d*d/6554 units at distance d: a
 * switch quad 2 units in front of its wall fought the wall from ~115 units on
 * (the user's flicker on Hamiller, 2026-11-22). At 5 a step at 500 units is
 * 0.8; the player's radius keeps walls more than 12 units from the eye.
 * 0.1 = upstream (A/B) */
CVAR(r_nearclip, 5.0);
#endif
CVAR(r_fillmode, 1);
CVAR(r_fog, 1);
CVAR(r_wipe, 1);
CVAR(r_drawmobjbox, 0);
CVAR(r_rendersprites, 1);
CVAR(r_skybox, 0);
CVAR(hud_disablesecretmessages, 0);

CVAR_CMD(r_colorscale, 0) {
    GL_SetColorScale();
}

CVAR_CMD(r_filter, 0) {
	GL_DumpTextures();
	GL_SetTextureFilter();
}

CVAR_CMD(r_anisotropic, 1) {
	GL_DumpTextures();
	GL_SetTextureFilter();
}

CVAR_EXTERNAL(r_texturecombiner);
CVAR_EXTERNAL(i_interpolateframes);
CVAR_EXTERNAL(p_usecontext);

//
// R_PointToAngle
// To get a global angle from cartesian coordinates,
// the coordinates are flipped until they are in
// the first octant of the coordinate system, then
// the y (<=x) is scaled and divided by x to get a
// tangent (slope) value which is looked up in the
// tantoangle[] table.
//Note not same as software version, which gets angle from (viewx, viewy) rather than (0, 0)

angle_t R_PointToAngle(fixed_t x, fixed_t y) {
	if ((!x) && (!y)) {
		return 0;
	}

	if (x >= 0) {
		// x >=0
		if (y >= 0) {
			// y>= 0

			if (x > y) {
				// octant 0
				return tantoangle[SlopeDiv(y, x)];
			}
			else {
				// octant 1
				return ANG90 - 1 - tantoangle[SlopeDiv(x, y)];
			}
		}
		else {
			// y<0
			y = -y;

			if (x > y) {
				// octant 8
				return 0 - tantoangle[SlopeDiv(y, x)];
			}
			else {
				// octant 7
				return ANG270 + tantoangle[SlopeDiv(x, y)];
			}
		}
	}
	else {
		// x<0
		x = -x;

		if (y >= 0) {
			// y>= 0
			if (x > y) {
				// octant 3
				return ANG180 - 1 - tantoangle[SlopeDiv(y, x)];
			}
			else {
				// octant 2
				return ANG90 + tantoangle[SlopeDiv(x, y)];
			}
		}
		else {
			// y<0
			y = -y;

			if (x > y) {
				// octant 4
				return ANG180 + tantoangle[SlopeDiv(y, x)];
			}
			else {
				// octant 5
				return ANG270 - 1 - tantoangle[SlopeDiv(x, y)];
			}
		}
	}
}

//
// R_PointOnSide
// Traverse BSP (sub) tree,
// check point against partition plane.
// Returns side 0 (front) or 1 (back).
//

#ifdef DOOM64_AMIGA
/* R_PointOnSide's two products have a whole number on one side (the
 * node's F2INT'ed dx and dy): Amiga_FixedMulInt gives Amiga_FixedMul's
 * result with two 32-bit products instead of four 16-bit ones and the
 * sign corrections (fixed_amiga.h; test/host/fixed_test.c checks every
 * whole number). R_PointInSubsector -- every thing's move, P_TryMove's
 * checks and P_SetThingPosition: 15% of the game logic in MAP33 on the
 * A4000D (MEASURED 2026-11-15, R_PointOnSide 62 and R_PointInSubsector
 * 22 of 567 samples under P_Ticker) -- walks the nodes with the test
 * inlined. The same side for every point and node, so the same subsector
 * and the same BSP walk. Doom64Tune=n: upstream's FixedMul and calls. */
static int amiga_pos_upstream = -1;

static inline __attribute__((always_inline)) int Amiga_PointOnSide(fixed_t x, fixed_t y,
	const node_t* node) {
	fixed_t    dx;
	fixed_t    dy;

	if (!node->dx) {
		if (x <= node->x) {
			return node->dy > 0;
		}

		return node->dy < 0;
	}
	if (!node->dy) {
		if (y <= node->y) {
			return node->dx < 0;
		}

		return node->dx > 0;
	}

	dx = (x - node->x);
	dy = (y - node->y);

	// Try to quickly decide by looking at sign bits.
	if ((node->dy ^ node->dx ^ dx ^ dy) & 0x80000000) {
		if ((node->dy ^ dx) & 0x80000000) {
			// (left is negative)
			return 1;
		}
		return 0;
	}

	// FixedMul(F2INT(node->dy), dx) < FixedMul(dy, F2INT(node->dx))
	return Amiga_FixedMulInt(F2INT(node->dx), dy) >= Amiga_FixedMulInt(F2INT(node->dy), dx);
}
#endif

int R_PointOnSide(fixed_t x, fixed_t y, node_t* node) {
	fixed_t    dx;
	fixed_t    dy;
	fixed_t    left;
	fixed_t    right;

#ifdef DOOM64_AMIGA
	if (amiga_pos_upstream < 0) {
		amiga_pos_upstream = Amiga_Tune('n');
	}
	if (!amiga_pos_upstream) {
		return Amiga_PointOnSide(x, y, node);
	}
#endif

	if (!node->dx) {
		if (x <= node->x) {
			return node->dy > 0;
		}

		return node->dy < 0;
	}
	if (!node->dy) {
		if (y <= node->y) {
			return node->dx < 0;
		}

		return node->dx > 0;
	}

	dx = (x - node->x);
	dy = (y - node->y);

	// Try to quickly decide by looking at sign bits.
	if ((node->dy ^ node->dx ^ dx ^ dy) & 0x80000000) {
		if ((node->dy ^ dx) & 0x80000000) {
			// (left is negative)
			return 1;
		}
		return 0;
	}

	left = FixedMul(F2INT(node->dy), dx);
	right = FixedMul(dy, F2INT(node->dx));

	if (right < left) {
		// front side
		return 0;
	}
	// back side
	return 1;
}

//
// R_PointToAngle2
//

angle_t R_PointToAngle2(fixed_t x1, fixed_t y1, fixed_t x2, fixed_t y2) {
	return R_PointToAngle(x2 - x1, y2 - y1);
}

//
// R_PointToPitch
//

angle_t R_PointToPitch(fixed_t z1, fixed_t z2, fixed_t dist) {
	return R_PointToAngle2(0, z1, dist, z2);
}

//
// R_Init
//

void R_Init(void) {
	int i = 0;
	int a = 0;
	double an;

	//
	// [d64] build finesine table
	//
#ifdef DOOM64_AMIGA
	Amiga_LoadStep("Building the sine table");
#endif
	for (i = 0; i < (5 * FINEANGLES / 4); i++) {
		an = a * M_PI / (double)FINEANGLES;
		finesine[i] = (fixed_t)(sin(an) * (double)FRACUNIT);
		a += 2;
#ifdef DOOM64_AMIGA
		if ((i & 255) == 0) {
			Amiga_LoadProgress(i, 5 * FINEANGLES / 4);
		}
#endif
	}

	GL_InitTextures();
	GL_ResetTextures();
}

//
// R_PointInSubsector
//

subsector_t* R_PointInSubsector(fixed_t x, fixed_t y) {
	node_t* node;
	int        side;
	int        nodenum;

	// single subsector is a special case
	if (!numnodes) {
		return subsectors;
	}

	nodenum = numnodes - 1;

#ifdef DOOM64_AMIGA
	if (amiga_pos_upstream < 0) {
		amiga_pos_upstream = Amiga_Tune('n');
	}
	if (!amiga_pos_upstream) {
		while (!(nodenum & NF_SUBSECTOR)) {
			node = &nodes[nodenum];
			nodenum = node->children[Amiga_PointOnSide(x, y, node)];
		}
		return &subsectors[nodenum & ~NF_SUBSECTOR];
	}
#endif

	while (!(nodenum & NF_SUBSECTOR)) {
		node = &nodes[nodenum];
		side = R_PointOnSide(x, y, node);
		nodenum = node->children[side];
	}

	return &subsectors[nodenum & ~NF_SUBSECTOR];
}

//
// R_SetViewAngleOffset
//

void R_SetViewAngleOffset(angle_t angle) {
	viewangleoffset = angle;
}

//
// R_SetViewOffset
//

void R_SetViewOffset(int offset) {
	viewoffset = ((float)offset) / 10.0f;
}

//
// R_SetupLevel
//

void R_SetupLevel(void) {
	R_AllocSubsectorBuffer();
	R_RefreshBrightness();

	DL_Init();

	bRenderSky = true;
}

#ifdef DOOM64_AMIGA
static int amiga_pc_total, amiga_pc_done;   /* R_PrecacheLevel's loading screen count */

/* R_PrecacheLevel: palettes 1-7 a sprite needs besides 0 (bit p) */
static byte amiga_sprite_pals[NUMSPRITES];

/* the sprites of a state chain (a projectile's flight, its explosion) */
static void Amiga_MarkStates(int st, char* present) {
	int n;

	for (n = 0; st != S_NULL && n < 64; n++) {
		present[states[st].sprite] = 1;
		st = states[st].nextstate;
	}
}

/* a sprite lump in the palettes of `pals' (bits 1-7); returns how many */
static int Amiga_BindSpritePals(int lump, int pals) {
	int p;
	int n = 0;

	for (p = 1; p < 8; p++) {
		if (pals & (1 << p)) {
			GL_BindSpriteTexture(lump, p);
			n++;
		}
	}
	return n;
}
#endif

//
// R_PrecacheLevel
// Loads and binds all world textures before level startup
//

void R_PrecacheLevel(void) {
	char* texturepresent;
	char* spritepresent;
	int    i;
	int j;
	int    p;
	int num;
	mobj_t* mo;

	CON_DPrintf("--------R_PrecacheLevel--------\n");
#ifdef DOOM64_AMIGA
	/* A restart of the same map (Restart Level, or Use after dying: upstream
	 * reloads the level from scratch) needs exactly the textures that are
	 * loaded: they are kept instead of being thrown away and decoded and
	 * uploaded again (5.4 s on the A4000D, MEASURED 2026-11-13). Nothing
	 * rewrites a world texture in play; the fire sky's is rewritten whole
	 * on its next draw (R_DrawFire), as after a fresh upload. Another map
	 * dumps them as upstream does, and so does Doom64Tune=A (every load). */
	{
		static int precached_map = -1;
		static int dump_always = -1;

		if (dump_always < 0) {
			dump_always = Amiga_Tune('A');
		}
		if (dump_always || gamemap != precached_map) {
			GL_DumpTextures();
		}
		else {
			I_Printf("[amiga] the same map again: its textures kept\n");
		}
		precached_map = gamemap;
	}
#else
	GL_DumpTextures();
#endif

	texturepresent = (char*)Z_Alloca(numtextures);
	spritepresent = (char*)Z_Alloca(NUMSPRITES);

	for (i = 0; i < numsides; i++) {
		texturepresent[sides[i].toptexture] = 1;
		texturepresent[sides[i].midtexture] = 1;
		texturepresent[sides[i].bottomtexture] = 1;
	}

	for (i = 0; i < numsectors; i++) {
		texturepresent[sectors[i].ceilingpic] = 1;
		texturepresent[sectors[i].floorpic] = 1;

		if (sectors[i].flags & MS_LIQUIDFLOOR) {
			texturepresent[sectors[i].floorpic + 1] = 1;
		}
	}

	num = 0;
#ifdef DOOM64_AMIGA
	/* the loading screen's "N of M": the textures to bind (the sprites
	 * get a step of their own below, once spritepresent is known -- at
	 * this point it is not filled yet: the user saw "50-odd of 21") */
	{
		int k;

		amiga_pc_total = 0;
		amiga_pc_done = 0;
		for (k = 0; k < numtextures; k++) {
			amiga_pc_total += texturepresent[k] ? 1 : 0;
		}
	}
#endif

	for (i = 0; i < numtextures; i++) {
		if (texturepresent[i]) {
#ifdef DOOM64_AMIGA
			Amiga_LoadProgress(++amiga_pc_done, amiga_pc_total);
#endif
			GL_BindWorldTexture(i, 0, 0);
			num++;

			for (p = 0; p < numanimdef; p++) {
				int lump = W_GetNumForName(animdefs[p].name) - t_start;

				if (lump != i) {
					continue;
				}

				//
				// TODO - add support for precaching palettes
				//
				if (!animdefs[p].palette) {
					for (j = 1; j < animdefs[p].frames; j++) {
						GL_BindWorldTexture(i + j, 0, 0);
						num++;
					}
				}
			}
		}
	}

	CON_DPrintf("%i world textures cached\n", num);

	for (mo = mobjhead.next; mo != &mobjhead; mo = mo->next) {
		spritepresent[mo->sprite] = 1;
	}

#ifdef DOOM64_AMIGA
	/* More of what play draws, decoded here instead of in the middle of it
	 * (MEASURED 2026-11-14, MAP33 -- the intro the user found "very slow"
	 * on the A4000D -- first 300 tics: 112 sprite textures decoded in play,
	 * about a second on the A4000D): every projectile with its explosion
	 * (they exist only once fired), puffs and blood. The same textures,
	 * only sooner. And the other palettes of the things present (upstream's
	 * TODO below): the intro's marines (palettes 1 and 2 of the player's
	 * sprite) cost 1.5 s more load on the A4000D, but the intro's first
	 * 10 s then run at 15.0 instead of 13.2 fps, no frame decoded in play
	 * (MEASURED 2026-11-14/15; the projectiles 0.9 s, puffs and blood
	 * 0.2 s). Doom64Tune=x: palette 0 only, the others decoded when drawn.
	 * Doom64Tune=p: only upstream's (palette 0 of the things present). */
	{
		static int upstream = -1;

		if (upstream < 0) {
			upstream = Amiga_Tune('p');
		}
		dmemset(amiga_sprite_pals, 0, sizeof(amiga_sprite_pals));
		if (!upstream) {
			for (mo = mobjhead.next; mo != &mobjhead && !Amiga_Tune('x'); mo = mo->next) {
				if (mo->info->palette > 0 && mo->info->palette < 8) {
					amiga_sprite_pals[mo->sprite] |= (byte)(1 << mo->info->palette);
				}
			}
			for (i = 0; i < NUMMOBJTYPES; i++) {
				if (mobjinfo[i].flags & MF_MISSILE) {
					Amiga_MarkStates(mobjinfo[i].spawnstate, spritepresent);
					Amiga_MarkStates(mobjinfo[i].deathstate, spritepresent);
				}
			}
			spritepresent[SPR_PUFF] = 1;
			spritepresent[SPR_PUF2] = 1;
			spritepresent[SPR_BLUD] = 1;
		}
	}
	Amiga_LoadStep("Loading the level's sprites");
	{
		int k;

		amiga_pc_total = 0;
		amiga_pc_done = 0;
		for (k = 0; k < NUMSPRITES; k++) {
			amiga_pc_total += spritepresent[k] ? 1 : 0;
		}
	}
#endif

	num = 0;

	//
	// TODO - add support for precaching palettes
	//
	for (i = 0; i < NUMSPRITES; i++) {
		if (spritepresent[i]) {
			spritedef_t* sprdef;
			int k;

#ifdef DOOM64_AMIGA
			Amiga_LoadProgress(++amiga_pc_done, amiga_pc_total);
#endif

			sprdef = &spriteinfo[i];

			for (k = 0; k < sprdef->numframes; k++) {
				spriteframe_t* sprframe;
				int p;

				sprframe = &sprdef->spriteframes[k];
				if (sprframe->rotate) {
					for (p = 0; p < 8; p++) {
						GL_BindSpriteTexture(sprframe->lump[p], 0);
						num++;
#ifdef DOOM64_AMIGA
						num += Amiga_BindSpritePals(sprframe->lump[p], amiga_sprite_pals[i]);
#endif
					}
				}
				else {
					GL_BindSpriteTexture(sprframe->lump[0], 0);
					num++;
#ifdef DOOM64_AMIGA
					num += Amiga_BindSpritePals(sprframe->lump[0], amiga_sprite_pals[i]);
#endif
				}
			}
		}
	}

	CON_DPrintf("%i sprites cached\n", num);
#ifdef DOOM64_AMIGA
	{
		extern int amiga_sprite_log;
		static int want = -1;

		if (want < 0) {
			want = Amiga_EnvInt("Doom64SpriteLog", 0);
		}
		amiga_sprite_log = want;
	}
#endif

	if (has_GL_ARB_multitexture) {
		GL_SetTextureUnit(1, true);
		GL_BindEnvTexture();

		GL_SetTextureUnit(2, true);
		GL_BindDummyTexture();

		GL_SetTextureUnit(3, true);
		GL_BindDummyTexture();
	}

	GL_SetDefaultCombiner();
}

//
// R_SetupFrame
//

void R_SetupFrame(player_t* player) {
	angle_t pitch;
	angle_t angle;
	fixed_t cam_z;
	mobj_t* viewcamera;

	//
	// reset list indexes
	//
	drawlist[DLT_WALL].index = 0;
	drawlist[DLT_FLAT].index = 0;
	drawlist[DLT_SPRITE].index = 0;

	renderplayer = player;

	//
	// reset active textures
	//
	GL_ResetTextures();

	//
	// setup view rotation/position
	//
	viewcamera = player->cameratarget;
	angle = (viewcamera->angle + quakeviewx) + viewangleoffset;
	pitch = viewcamera->pitch + ANG90;
	cam_z = (viewcamera == player->mo ? player->viewz : viewcamera->z) + quakeviewy;

	if (viewcamera == player->mo) {
		pitch += player->recoilpitch;
	}

	viewangle = R_Interpolate(angle, frame_angle, (int)i_interpolateframes.value);
	viewpitch = R_Interpolate(pitch, frame_pitch, (int)i_interpolateframes.value);
	viewx = R_Interpolate(viewcamera->x, frame_viewx, (int)i_interpolateframes.value);
	viewy = R_Interpolate(viewcamera->y, frame_viewy, (int)i_interpolateframes.value);
	viewz = R_Interpolate(cam_z, frame_viewz, (int)i_interpolateframes.value);

	fviewx = F2D3D(viewx);
	fviewy = F2D3D(viewy);
	fviewz = F2D3D(viewz);

	viewsin[0] = F2D3D(dsin(viewangle));
	viewsin[1] = F2D3D(dsin(viewpitch - ANG90));

	viewcos[0] = F2D3D(dcos(viewangle));
	viewcos[1] = F2D3D(dcos(viewpitch - ANG90));

	validcount++;
}

//
// R_SetViewClipping
//

static void R_SetViewClipping(angle_t angle) {
	R_Clipper_Clear();
	R_Clipper_SafeAddClipRange(viewangle + angle, viewangle - angle);
	R_FrustrumSetup();
}

//
// R_Interpolate
//

#ifdef DOOM64_AMIGA
/* Every frame R_InterpolateSectors interpolated the floor and ceiling of
 * every sector, two FixedMul calls each (on the 68060 a function of four
 * multiplies: no 64-bit product in hardware), and nearly all of them stand
 * still. FixedMul(f, 0) is 0 (Amiga_FixedMul too: every partial product is
 * 0), so where tic and frame agree the value is the frame's as it was --
 * the same result without the call, for every caller (sectors, sprites,
 * the view). The tour profile on the A4000D (2026-11-13): FixedMul 2.1%,
 * R_Interpolate 1.0% of the running samples. Doom64Tune=I: upstream's. */
static int amiga_interp_upstream = -1;
#endif

fixed_t R_Interpolate(fixed_t ticframe, fixed_t updateframe, boolean enable) {
#ifdef DOOM64_AMIGA
	fixed_t d;

	if (!enable) {
		return ticframe;
	}
	d = ticframe - updateframe;
	if (!d && amiga_interp_upstream == 0) {
		return updateframe;
	}
	return updateframe + FixedMul(rendertic_frac, d);
#else
	return !enable ? ticframe : updateframe + FixedMul(rendertic_frac, ticframe - updateframe);
#endif
}

//
// R_InterpolateSectors
//

static void R_InterpolateSectors(void) {
	int i;

#ifdef DOOM64_AMIGA
	if (amiga_interp_upstream < 0) {
		amiga_interp_upstream = Amiga_Tune('I');
	}
	if (!amiga_interp_upstream) {
		fixed_t frac = rendertic_frac;

		for (i = 0; i < numsectors; i++) {
			sector_t* s = &sectors[i];
			fixed_t f0 = s->frame_z1[0];
			fixed_t c0 = s->frame_z2[0];
			fixed_t df = s->floorheight - f0;
			fixed_t dc = s->ceilingheight - c0;

			s->frame_z1[1] = df ? f0 + FixedMul(frac, df) : f0;
			s->frame_z2[1] = dc ? c0 + FixedMul(frac, dc) : c0;
		}
		return;
	}
#endif
	for (i = 0; i < numsectors; i++) {
		sector_t* s = &sectors[i];

		s->frame_z1[1] = R_Interpolate(s->floorheight, s->frame_z1[0], 1);
		s->frame_z2[1] = R_Interpolate(s->ceilingheight, s->frame_z2[0], 1);
	}
}

//
// R_DrawReadDisk
//

static void R_DrawReadDisk(void) {
	if (!BusyDisk) {
		return;
	}

	Draw_Text(296, 8, WHITE, 1, 0, "**");

	BusyDisk = true;
}

//
// R_DrawContextWall
// Displays an hightlight over the useable linedef
//

extern line_t* contextline; // from p_map.c
boolean R_GenerateSwitchPlane(seg_t* line, vtx_t* v); // from r_bsp.c

static vertex_t* TraverseVertex(vertex_t* vertex, line_t* line) {
	int i;
	line_t** l;

	for (i = 0, l = line->frontsector->lines; i < line->frontsector->linecount; i++) {
		if (l[i] == line) {
			continue;
		}

		if (l[i]->v1 == vertex) {
			if (l[i]->angle != line->angle) {
				return vertex;
			}

			if (l[i]->special != line->special) {
				return vertex;
			}

			// keep searching
			return TraverseVertex(l[i]->v2, l[i]);
		}
		else if (l[i]->v2 == vertex) {
			if (l[i]->angle != line->angle) {
				return vertex;
			}

			if (l[i]->special != line->special) {
				return vertex;
			}

			// keep searching
			return TraverseVertex(l[i]->v1, l[i]);
		}
	}

	// stop here
	return vertex;
}

static void R_DrawContextWall(line_t* line) {
	vtx_t vtx[4];

	if (!line) {
		return;
	}

	if (!SWITCHMASK(line->flags)) {
		vertex_t* v1;
		vertex_t* v2;

		//
		// try to merge all parallel lines by
		// finding the farthest left and right vertex
		//
		v1 = TraverseVertex(line->v1, line);
		v2 = TraverseVertex(line->v2, line);

		vtx[0].x = F2D3D(v1->x);
		vtx[1].x = F2D3D(v2->x);
		vtx[2].x = F2D3D(v2->x);
		vtx[3].x = F2D3D(v1->x);
		vtx[0].y = F2D3D(v1->y);
		vtx[1].y = F2D3D(v2->y);
		vtx[2].y = F2D3D(v2->y);
		vtx[3].y = F2D3D(v1->y);
		vtx[0].z = F2D3D(line->frontsector->floorheight);
		vtx[1].z = F2D3D(line->frontsector->floorheight);
		vtx[2].z = F2D3D(line->frontsector->ceilingheight);
		vtx[3].z = F2D3D(line->frontsector->ceilingheight);
	}
	else {
		int i;
		vtx_t v[4];
		seg_t* seg = NULL;

		for (i = 0; i < numsegs; i++) {
			if (segs[i].linedef == line) {
				seg = &segs[i];
				break;
			}
		}

		if (seg == NULL) {
			return;
		}

		R_GenerateSwitchPlane(seg, v);

		vtx[0].x = v[0].x;
		vtx[1].x = v[1].x;
		vtx[2].x = v[3].x;
		vtx[3].x = v[2].x;
		vtx[0].y = v[0].y;
		vtx[1].y = v[1].y;
		vtx[2].y = v[3].y;
		vtx[3].y = v[2].y;
		vtx[0].z = v[0].z;
		vtx[1].z = v[1].z;
		vtx[2].z = v[3].z;
		vtx[3].z = v[2].z;
	}

	//
	// do the actual drawing
	//
	GL_SetState(GLSTATE_BLEND, 1);

	dglDepthRange(0.0f, 0.0f);
	dglDisable(GL_TEXTURE_2D);
	dglDisable(GL_CULL_FACE);
	dglColor4ub(128, 128, 128, 64);
	dglBegin(GL_POLYGON);
	dglVertex3f(vtx[0].x, vtx[0].y, vtx[0].z);
	dglVertex3f(vtx[1].x, vtx[1].y, vtx[1].z);
	dglVertex3f(vtx[2].x, vtx[2].y, vtx[2].z);
	dglVertex3f(vtx[3].x, vtx[3].y, vtx[3].z);
	dglEnd();
	dglColor4ub(255, 255, 255, 255);
	dglPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
	dglBegin(GL_POLYGON);
	dglVertex3f(vtx[0].x, vtx[0].y, vtx[0].z);
	dglVertex3f(vtx[1].x, vtx[1].y, vtx[1].z);
	dglVertex3f(vtx[2].x, vtx[2].y, vtx[2].z);
	dglVertex3f(vtx[3].x, vtx[3].y, vtx[3].z);
	dglEnd();
	dglPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
	dglEnable(GL_TEXTURE_2D);
	dglEnable(GL_CULL_FACE);
	dglDepthRange(0.0f, 1.0f);

	GL_SetState(GLSTATE_BLEND, 0);
}

//
// R_RenderPlayerView
//

void R_RenderPlayerView(player_t* player) {

    if(!r_fillmode.value) {
        dglPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    }

	if (devparm) {
		renderTic = I_GetTimeMS();
	}
#ifdef DOOM64_AMIGA
	Amiga_PhaseMark(PH_SETUP);
#endif

	//
	// clear sprite list
	//
	R_ClearSprites();

	//
	// setup draw frame
	//
	R_SetupFrame(player);

	//
	// draw sky
	//
	if (bRenderSky) {
		R_DrawSky();
	}

	bRenderSky = false;

	//
	// setup view matrix
	//
	R_SetViewMatrix();

	//
	// check for new console commands
	//
	NetUpdate();

	//
	// setup clipping
	//
	R_SetViewClipping(R_FrustumAngle());

	//
	// interpolate moving sectors before draw
	//
	if (i_interpolateframes.value) {
		R_InterpolateSectors();
	}

	//
	// traverse BSP for rendering
	//
#ifdef DOOM64_AMIGA
	Amiga_PhaseMark(PH_BSP);
#endif
	R_RenderBSPNode(numnodes - 1);

	//
	// check for new console commands
	//
	NetUpdate();

	//
	// render world
	//
#ifdef DOOM64_AMIGA
	Amiga_PhaseMark(PH_WORLD);
#endif
	R_RenderWorld();

	if (r_drawmobjbox.value) {
		R_DrawThingBBox();
	}

	if (p_usecontext.value) {
		R_DrawContextWall(contextline);
	}

	//
	// render player weapon sprites
	//
	if (ShowGun && player->cameratarget == player->mo &&
		!(player->cheats & CF_SPECTATOR)) {
		R_RenderPlayerSprites(player);
	}

	if (devparm) {
		spriteRenderTic = (I_GetTimeMS() - spriteRenderTic);
	}

	if (devparm) {
		R_DrawReadDisk();
	}

	if (devparm) {
		renderTic = (I_GetTimeMS() - renderTic);
	}

	//
	// check for new console commands
	//
	NetUpdate();
}

//
// R_RegisterCvars
//

void R_RegisterCvars(void) {
	CON_CvarRegister(&r_fov);
#ifdef DOOM64_AMIGA
	CON_CvarRegister(&r_nearclip);
#endif
    CON_CvarRegister(&r_fillmode);
	CON_CvarRegister(&r_fog);
	CON_CvarRegister(&r_filter);
	CON_CvarRegister(&r_anisotropic);
	CON_CvarRegister(&r_wipe);
	CON_CvarRegister(&r_drawmobjbox);
    CON_CvarRegister(&r_rendersprites);
	CON_CvarRegister(&r_skybox);
	CON_CvarRegister(&r_colorscale);
	CON_CvarRegister(&r_texturecombiner);
	CON_CvarRegister(&hud_disablesecretmessages);
}
