/*
 * worldstat_amiga.c -- Doom 64 for AmigaOS: the level's walls and flats kept
 * on the card (a prototype, 2027-01-01; Doom64Tune=u turns it on, =y also
 * checks it).
 *
 * Without it every visible wall and flat is worked out and sent again in
 * every frame: 7.8 of 22.4 ms in the MAP01 tour on the A4000D, 16.6 of 38.2
 * at the start (Doom64Phases, RadeonGL 0.81). Here the vertices of all of
 * them are made once, by the engine's own functions, and stay on the card
 * (GL_RGL_static_arrays: the arrays are keyed by their address and a tag).
 * A frame sends only the indices of what the BSP walk found visible: the same
 * triangles with the same vertices as before.
 *
 * What a vertex depends on is kept beside it: the sector's heights, lights,
 * scroll offsets, pictures and flags (compared once a frame for each sector
 * that is seen), the side's textures and offsets, the line's flags. Where
 * anything differs the wall or flat goes the old way. The block is made
 * anew when enough of what is seen has been still for a while.
 *
 * Only draws without a glow (params 0) go this way. For them unit 1 adds
 * black, so it is off: RadeonGL keeps vertices with a colour array on the
 * card for one texture unit only, with MGL_UBYTE_ARGB colours.
 */
#include <stdlib.h>
#include <string.h>

#include "doomdef.h"
#include "doomstat.h"
#include "i_system.h"
#include "r_local.h"
#include "r_lights.h"
#include "r_sky.h"
#include "r_drawlist.h"
#include "gl_main.h"
#include "gl_texture.h"
#include "dgl.h"
#include "con_cvar.h"
#include "amiga_port.h"

#define HINT_STATIC_ARRAYS  0x52474c01
#define HINT_DYNAMIC_ARRAYS 0x52474c03
#define HINT_ARRAYS_TAG     0x52474c04
#ifndef MGL_UBYTE_ARGB
#define MGL_UBYTE_ARGB      0x7019
#endif

#define WS_MAXVERT  20000       /* 480 KB on the card, in one lock */
#define WS_MAXIDX   30000
#define WS_MAXRUN   512
#define WS_NONE     0xffff
#define WS_STILL    35          /* tics a sector must not change before a build */
#define WS_AGAIN    300         /* tics between two builds */
#define WS_FIRST    60          /* ... and from the level's start to the first */

CVAR_EXTERNAL(i_interpolateframes);
CVAR_EXTERNAL(r_fillmode);

typedef struct {
	fixed_t z1, z2;
	int xo, yo;
	word floorpic, ceilingpic, flags;
	short colors[5];
	byte rgb[5][3];
	int seen;               /* the frame it was compared in */
	int changed;            /* the build number its vertices are good for, -1 none */
	int tic;                /* gametic of its last change */
} wsec_t;

typedef struct {
	fixed_t to, ro;
	short top, bottom, mid;
	int flags;
} wseg_t;

typedef struct {
	int texid, flags, first, count;
} wrun_t;

static int ws_mode = -1;        /* -1 not asked, 0 off, 1 on, 2 on and checked */
static int ws_ok;               /* this context has what it needs */
static int ws_level;            /* the tables are this level's */
static wsec_t *ws_sec;
static wseg_t *ws_seg;
static word *ws_wall;           /* numsegs * 3: first vertex of lower, upper, middle */
static word *ws_flat;           /* numsubsectors * 2: floor, ceiling */
static vtx_t *ws_vert;
static word *ws_idx;
static wrun_t ws_run[WS_MAXRUN];
static int SectorGood(sector_t *s);
static int ws_sweep;            /* the next sector to look at unseen */
static int ws_nvert, ws_build, ws_lasttic, ws_frame, ws_tag;
static unsigned long st_glow, st_switch, st_water, st_moving, st_late, st_side, st_eclass, st_edraw, st_efreq;
static unsigned long st_frames, st_static, st_dynamic, st_runs, st_checked, st_bad, st_builds, st_buildms;

static void Free(void)
{
	free(ws_sec); free(ws_seg); free(ws_wall); free(ws_flat);
	ws_sec = NULL; ws_seg = NULL; ws_wall = NULL; ws_flat = NULL;
}

/* a new level (P_SetupLevel's end) */
void Amiga_WorldStatLevel(void)
{
	int i;

	Free();
	ws_level = 0;
	ws_nvert = 0;
	ws_build = 0;
	ws_lasttic = gametic;
	if (ws_mode < 0)
		ws_mode = Amiga_Tune('y') ? 2 : Amiga_Tune('u') ? 1 : 0;
	if (!ws_mode)
		return;
	if (ws_vert == NULL)
		ws_vert = malloc(WS_MAXVERT * sizeof(vtx_t));
	if (ws_idx == NULL)
		ws_idx = malloc(WS_MAXIDX * sizeof(word));
	ws_sec = calloc(numsectors, sizeof(wsec_t));
	ws_seg = calloc(numsegs, sizeof(wseg_t));
	ws_wall = malloc(numsegs * 3 * sizeof(word));
	ws_flat = malloc(numsubsectors * 2 * sizeof(word));
	if (!ws_vert || !ws_idx || !ws_sec || !ws_seg || !ws_wall || !ws_flat) {
		Free();
		return;
	}
	memset(ws_wall, 0xff, numsegs * 3 * sizeof(word));
	memset(ws_flat, 0xff, numsubsectors * 2 * sizeof(word));
	for (i = 0; i < numsectors; i++) {
		ws_sec[i].changed = -1;
		ws_sec[i].seen = -1;
		ws_sec[i].tic = gametic;
	}
	ws_level = 1;
	for (i = 0; i < numsectors; i++)
		SectorGood(&sectors[i]);
	ws_sweep = 0;
}

/* a new GL context: asked again at the next draw */
void Amiga_WorldStatContext(void)
{
	ws_ok = 0;
}

static void AskContext(void)
{
	const char *ext;

	ws_ok = -1;
	ext = (const char *) dglGetString(GL_EXTENSIONS);
	if (ext)
		ws_ok = (strstr(ext, "GL_RGL_static_arrays") != NULL && strstr(ext, "GL_RGL_arrays_tag") != NULL &&
			strstr(ext, "GL_RGL_dynamic_arrays") != NULL) ? 1 : -1;
}

/* what s looks like now: 1 if its vertices of the last build are still good */
static int SectorGood(sector_t *s)
{
	wsec_t *w = &ws_sec[s - sectors];
	fixed_t z1, z2;
	int i, same;

	if (w->seen == ws_frame)
		return w->changed == ws_build;
	w->seen = ws_frame;
	if (i_interpolateframes.value) {
		z1 = s->frame_z1[1];
		z2 = s->frame_z2[1];
	}
	else {
		z1 = s->floorheight;
		z2 = s->ceilingheight;
	}
	/* (R_SplitLineColor reads the heights without the interpolation; they
	 * are the same whenever the sector stands still) */
	same = w->z1 == z1 && w->z2 == z2 && w->xo == s->xoffset && w->yo == s->yoffset &&
		w->floorpic == s->floorpic && w->ceilingpic == s->ceilingpic && w->flags == s->flags &&
		z1 == s->floorheight && z2 == s->ceilingheight;
	for (i = 0; i < 5; i++) {
		const light_t *l = &lights[s->colors[i]];

		if (w->colors[i] != s->colors[i] || w->rgb[i][0] != (byte) l->active_r ||
		    w->rgb[i][1] != (byte) l->active_g || w->rgb[i][2] != (byte) l->active_b) {
			same = 0;
			w->colors[i] = s->colors[i];
			w->rgb[i][0] = l->active_r;
			w->rgb[i][1] = l->active_g;
			w->rgb[i][2] = l->active_b;
		}
	}
	if (!same) {
		w->z1 = z1;
		w->z2 = z2;
		w->xo = s->xoffset;
		w->yo = s->yoffset;
		w->floorpic = s->floorpic;
		w->ceilingpic = s->ceilingpic;
		w->flags = s->flags;
		w->changed = -1;
		w->tic = gametic;
	}
	return w->changed == ws_build;
}

static void SegState(const seg_t *g, wseg_t *w)
{
	w->to = g->sidedef->textureoffset;
	w->ro = g->sidedef->rowoffset;
	w->top = g->sidedef->toptexture;
	w->bottom = g->sidedef->bottomtexture;
	w->mid = g->sidedef->midtexture;
	w->flags = g->linedef->flags & ~ML_MAPPED;
}

static int SegGood(const seg_t *g)
{
	const wseg_t *w = &ws_seg[g - segs];
	const side_t *d = g->sidedef;

	return w->to == d->textureoffset && w->ro == d->rowoffset && w->top == d->toptexture &&
		w->bottom == d->bottomtexture && w->mid == d->midtexture &&
		w->flags == (g->linedef->flags & ~ML_MAPPED);
}

/* vl's vertices by the engine's own function, at drawVertex[0]: how many */
static int Make(vtxlist_t *vl, boolean (*proc)(vtxlist_t *, int *))
{
	int i0 = Amiga_DglIndexCount(), n = 0;

	if (!proc(vl, &n))
		n = 0;
	Amiga_DglSetIndexCount(i0);
	return n;
}

static word Keep(int n)
{
	const vtx_t *s = drawVertex;
	vtx_t *d = &ws_vert[ws_nvert];
	int i, first = ws_nvert;

	if (n <= 0 || ws_nvert + n > WS_MAXVERT)
		return WS_NONE;
	for (i = 0; i < n; i++, s++, d++) {
		*d = *s;
		d->r = s->a;            /* A R G B in memory */
		d->g = s->r;
		d->b = s->g;
		d->a = s->b;
	}
	ws_nvert += n;
	return (word) first;
}

static vtxlist_callback_t ws_cb[3];     /* R_Generate{Lower,Upper,Middle}SegPlane */
static boolean (*ws_walls)(vtxlist_t *, int *);
static boolean (*ws_flats)(vtxlist_t *, int *);

static void Build(void)
{
	unsigned long t0 = Amiga_Ticks();
	vtxlist_t vl;
	int i, k;

	memset(&vl, 0, sizeof(vl));
	ws_build++;
	ws_nvert = 0;
	ws_lasttic = gametic;
	for (i = 0; i < numsectors; i++) {
		ws_sec[i].seen = -1;
		SectorGood(&sectors[i]);
		ws_sec[i].changed = (gametic - ws_sec[i].tic >= WS_STILL) ? ws_build : -1;
	}
	memset(ws_wall, 0xff, numsegs * 3 * sizeof(word));
	memset(ws_flat, 0xff, numsubsectors * 2 * sizeof(word));
	for (i = 0; i < numsubsectors; i++) {
		subsector_t *ss = &subsectors[i];
		sector_t *s = ss->sector;

		if (ws_sec[s - sectors].changed != ws_build || ss->numleafs < 3)
			continue;
		vl.data = ss;
		for (k = 0; k < 2; k++) {
			if ((k ? s->ceilingpic : s->floorpic) == skyflatnum)
				continue;
			if (!k && (s->flags & MS_LIQUIDFLOOR))
				continue;
			vl.flags = k ? DLF_CEILING : 0;
			ws_flat[i * 2 + k] = Keep(Make(&vl, ws_flats));
		}
	}
	vl.flags = 0;
	for (i = 0; i < numsegs; i++) {
		seg_t *g = &segs[i];
		int t[3];

		if (!g->linedef || !g->sidedef || !g->frontsector || ws_sec[g->frontsector - sectors].changed != ws_build ||
		    (g->backsector && ws_sec[g->backsector - sectors].changed != ws_build))
			continue;
		SegState(g, &ws_seg[i]);
		t[0] = g->backsector ? g->sidedef->bottomtexture : 1;
		t[1] = g->backsector ? g->sidedef->toptexture : 1;
		t[2] = g->sidedef->midtexture;
		vl.data = g;
		for (k = 0; k < 3; k++) {
			if (t[k] == 1 || !ws_cb[k])
				continue;
			vl.callback = ws_cb[k];
			ws_wall[i * 3 + k] = Keep(Make(&vl, ws_walls));
		}
	}
	dglHint(HINT_ARRAYS_TAG, ++ws_tag);
	st_builds++;
	st_buildms += Amiga_Ticks() - t0;
}

static void Check(vtxlist_t *vl, int first, boolean (*proc)(vtxlist_t *, int *))
{
	int i, n = Make(vl, proc);

	st_checked++;
	for (i = 0; i < n; i++) {
		const vtx_t *s = &drawVertex[i], *d = &ws_vert[first + i];

		if (memcmp(s, d, 20) != 0 || d->r != s->a || d->g != s->r || d->b != s->g || d->a != s->b) {
			if (st_bad++ < 8)
				I_Printf("[wstat] MISMATCH %s %d vertex %d of %d\n", proc == ws_walls ? "seg" : "subsector",
					 (int) (proc == ws_walls ? (seg_t *) vl->data - segs : (subsector_t *) vl->data - subsectors), i, n);
			break;
		}
	}
}

/* DL_ProcessDrawList, after the sort: draws what the card has and leaves the
 * rest in the list. cb: the three wall functions (r_bsp.c) */
void Amiga_WorldStatDraw(drawlist_t *dl, int tag, boolean (*proc)(vtxlist_t *, int *))
{
	unsigned long e0, e1;
	int i, j, k, out = 0, nidx = 0, nrun = 0, still = 0, n = dl->index;
	wrun_t *r = NULL;

	if (ws_mode > 0 && ws_ok == 0)
		AskContext();
	if (ws_mode <= 0 || !ws_level || ws_ok <= 0 || n <= 0 || r_fillmode.value <= 0 || !has_GL_ARB_multitexture)
		return;
	if (tag == DLT_WALL) {
		ws_walls = proc;
		ws_frame++;
		st_frames++;
		if (!ws_cb[0])
			Amiga_WallCallbacks(ws_cb);
	}
	else
		ws_flats = proc;
	if (!ws_walls || !ws_flats)
		return;
	if (tag == DLT_WALL)
		/* sectors out of sight, a few a frame: still for how long? */
		for (i = numsectors / 16 + 1; i > 0; i--) {
			SectorGood(&sectors[ws_sweep]);
			if (++ws_sweep >= numsectors)
				ws_sweep = 0;
		}

	e0 = Amiga_EClock(&st_efreq);
	for (i = 0; i < n; i++) {
		vtxlist_t *vl = &dl->list[i];
		int first = WS_NONE, good = 0, cand = 0;

		if (!vl->data)
			break;
		if (vl->params == 0) {
			if (tag == DLT_WALL) {
				seg_t *g = (seg_t *) vl->data;

				for (k = 0; k < 3 && vl->callback != ws_cb[k]; k++)
					;
				if (k < 3) {
					good = SectorGood(g->frontsector);
					cand = gametic - ws_sec[g->frontsector - sectors].tic >= WS_STILL;
					if (g->backsector) {
						good &= SectorGood(g->backsector);
						cand &= gametic - ws_sec[g->backsector - sectors].tic >= WS_STILL;
					}
					if (good && SegGood(g))
						first = ws_wall[(g - segs) * 3 + k];
				}
			}
			else if (!(vl->flags & (DLF_WATER1 | DLF_WATER2))) {
				subsector_t *ss = (subsector_t *) vl->data;

				good = SectorGood(ss->sector);
				cand = gametic - ws_sec[ss->sector - sectors].tic >= WS_STILL;
				if (good)
					first = ws_flat[(ss - subsectors) * 2 + ((vl->flags & DLF_CEILING) ? 1 : 0)];
			}
		}
		if (first != WS_NONE) {
			int nv = tag == DLT_WALL ? 4 : ((subsector_t *) vl->data)->numleafs;
			int ni = (nv - 2) * 3;
			word *d;

			if ((r == NULL || r->texid != (int) vl->texid) && nrun == WS_MAXRUN)
				first = WS_NONE;
			else if (nidx + ni > WS_MAXIDX)
				first = WS_NONE;
			else {
				if (r == NULL || r->texid != (int) vl->texid) {
					r = &ws_run[nrun++];
					r->texid = vl->texid;
					r->flags = vl->flags;
					r->first = nidx;
					r->count = 0;
				}
				if (ws_mode == 2)
					Check(vl, first, proc);
				d = &ws_idx[nidx];
				if (tag == DLT_WALL) {
					d[0] = first; d[1] = first + 1; d[2] = first + 2;
					d[3] = first + 3; d[4] = first + 2; d[5] = first + 1;
				}
				else
					for (j = 0; j < nv - 2; j++, d += 3) {
						d[0] = first; d[1] = first + 1 + j; d[2] = first + 2 + j;
					}
				nidx += ni;
				r->count += ni;
			}
		}
		if (first == WS_NONE) {
			still += cand;
			if (vl->params != 0)
				st_glow++;
			else if (tag == DLT_WALL && vl->callback != ws_cb[0] && vl->callback != ws_cb[1] && vl->callback != ws_cb[2])
				st_switch++;
			else if (vl->flags & (DLF_WATER1 | DLF_WATER2))
				st_water++;
			else if (!cand)
				st_moving++;
			else if (!good)
				st_late++;
			else
				st_side++;
			if (out != i)
				dl->list[out] = *vl;
			out++;
		}
	}
	st_static += i - out;
	st_dynamic += out;
	for (j = out; j < i; j++)
		dl->list[j].data = NULL;
	dl->index = out;

	e1 = Amiga_EClock(NULL);
	st_eclass += e1 - e0;
	if (nrun) {
		dglActiveTextureARB(GL_TEXTURE1_ARB);
		dglDisable(GL_TEXTURE_2D);
		dglActiveTextureARB(GL_TEXTURE0_ARB);
		dglTexCoordPointer(2, GL_FLOAT, sizeof(vtx_t), &ws_vert->tu);
		dglVertexPointer(3, GL_FLOAT, sizeof(vtx_t), ws_vert);
		dglColorPointer(4, MGL_UBYTE_ARGB, sizeof(vtx_t), &ws_vert->r);
		dglHint(HINT_DYNAMIC_ARRAYS, GL_DONT_CARE);
		dglHint(HINT_STATIC_ARRAYS, GL_NICEST);
		glLockArrays(0, ws_nvert);
		for (i = 0; i < nrun; i++) {
			r = &ws_run[i];
			GL_BindWorldTexture(r->texid & 0xffff, 0, 0);
			if (tag == DLT_WALL && !Amiga_WorldWrapFixed()) {
				dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, r->flags & DLF_MIRRORS ? amiga_mirror_wrap : GL_REPEAT);
				dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, r->flags & DLF_MIRRORT ? amiga_mirror_wrap : GL_REPEAT);
			}
			dglDrawElements(GL_TRIANGLES, r->count, GL_UNSIGNED_SHORT, &ws_idx[r->first]);
		}
		glUnlockArrays();
		dglHint(HINT_STATIC_ARRAYS, GL_DONT_CARE);
		dglHint(HINT_DYNAMIC_ARRAYS, GL_NICEST);
		dglActiveTextureARB(GL_TEXTURE1_ARB);
		dglEnable(GL_TEXTURE_2D);
		dglActiveTextureARB(GL_TEXTURE0_ARB);
		Amiga_DglResetPointers();
		dglSetVertex(drawVertex);
		st_runs += nrun;
		st_edraw += Amiga_EClock(NULL) - e1;
	}
	/* after the draws: what they used must stay until the card has read it */
	if (still * 4 > n && gametic - ws_lasttic >= (ws_build ? WS_AGAIN : WS_FIRST)) {
		/* the level's lights fade in over its first 100 tics, and a block
		 * made then has little in it: most sectors must be still */
		for (i = 0, k = 0; i < numsectors; i++)
			k += gametic - ws_sec[i].tic >= WS_STILL;
		if (k * 10 >= numsectors * 8 || gametic - ws_lasttic >= WS_AGAIN)
			Build();
	}
}

void Amiga_WorldStatReport(void)
{
	if (ws_mode <= 0 || !st_frames)
		return;
	I_Printf("[wstat] a frame: %lu from the card in %lu draws, %lu the old way; %lu builds, %lu ms each, %d vertices, the last at tic %d\n",
		 st_static / st_frames, st_runs / st_frames, st_dynamic / st_frames, st_builds,
		 st_builds ? st_buildms / st_builds : 0, ws_nvert, ws_lasttic);
	I_Printf("[wstat] the old way, all frames: glow %lu, switches %lu, water %lu, changing %lu, still since the build %lu, not in it %lu\n",
		 st_glow, st_switch, st_water, st_moving, st_late, st_side);
	if (st_efreq)
		I_Printf("[wstat] a frame: sorting out %lu us, the card's draws %lu us\n",
			 (unsigned long) ((double) st_eclass / st_efreq * 1e6 / st_frames),
			 (unsigned long) ((double) st_edraw / st_efreq * 1e6 / st_frames));
	if (ws_mode == 2)
		I_Printf("[wstat] check: %lu compared, %lu mismatches\n", st_checked, st_bad);
}
