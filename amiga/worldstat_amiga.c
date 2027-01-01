/*
 * worldstat_amiga.c -- Doom 64 for AmigaOS: the level's walls and flats kept
 * on the card (RadeonGL; r_cardworld 0 or Doom64Tune=u turns it off,
 * Doom64Tune=y checks it).
 *
 * Without it every visible wall and flat is worked out and sent again in
 * every frame: 7.8 of 22.4 ms in the MAP01 tour on the A4000D, 16.6 of 38.2
 * at the start (Doom64Phases, RadeonGL 0.81, 2027-01-01). Here the vertices
 * of all of them are made once, by the engine's own functions, and stay on
 * the card (GL_RGL_static_arrays: the arrays are keyed by their address and
 * a tag). A frame sends only the indices of what the BSP walk found visible:
 * the same triangles with the same vertices as before.
 *
 * What the vertices depend on is kept as it was when they were made: a
 * sector's heights, lights, scroll offsets, pictures and flags (compared once
 * a frame for each sector seen), a side's textures and offsets, a line's
 * flags. Where anything differs now, the wall or flat goes the old way; a
 * door or a light that is back where it was comes from the card again.
 *
 * They are made while the level loads, with the lights as the fade-in will
 * leave them. If much of what is seen has been still but different for a
 * while (the brightness setting, the infrared goggles, a loaded game) they
 * are made anew, a few in each frame, beside the ones in use.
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

#define WS_BLOCK    16384       /* vertices in one lock: 384 KB on the card */
#define WS_BLOCKS   12
#define WS_MAXIDX   30000
#define WS_MAXRUN   512
#define WS_MAXITEM  4096
#define WS_NONE     0xffffffffUL
#define WS_STILL    35          /* tics a sector must have been still to count for a new build */
#define WS_WANT     70          /* tics in a row that a new build must be worth it */
#define WS_AGAIN    300         /* tics between two builds */
#define WS_STEP     48          /* subsectors or segs made in a frame */

CVAR_EXTERNAL(i_interpolateframes);
CVAR_EXTERNAL(i_brightness);
CVAR_EXTERNAL(r_fillmode);
CVAR(r_cardworld, 1);

/* what a sector's vertices depend on */
typedef struct {
	fixed_t z1, z2;
	int xo, yo;
	word floorpic, ceilingpic, flags;
	short colors[5];
	byte rgb[5][3];
	byte pad;
} wlook_t;

typedef struct {
	int seen;               /* the frame it was compared in */
	int good;               /* ... and what came out */
	int tic;                /* gametic since when it has looked as it does */
	unsigned long sum;      /* of that look, kept only while it is not good */
} wsec_t;

typedef struct {
	fixed_t to, ro;
	short top, bottom, mid;
	int flags;
} wseg_t;

/* one set of vertices: the one drawn from, and the one being made */
typedef struct {
	wlook_t *look;          /* numsectors */
	wseg_t *seg;            /* numsegs */
	unsigned long *wall;    /* numsegs * 3: first vertex of lower, upper, middle */
	unsigned long *flat;    /* numsubsectors * 2: floor, ceiling */
	vtx_t *vert;
	int nvert, maxvert;
	int fill[WS_BLOCKS];    /* vertices used in each block */
	int tag;
} wset_t;

typedef struct {
	int texid, flags, first, count;
} wrun_t;

typedef struct {
	unsigned long first;
	int nv, texid, flags;
} witem_t;

static int ws_mode = -1;        /* -1 not asked, 0 off, 1 on, 2 on and checked */
static int ws_ok;               /* this context: 0 not asked, 1 it can, -1 it cannot */
static wset_t ws_cur, ws_new;   /* vert NULL: none */
static wsec_t *ws_sec;
static int ws_at = -1;          /* the next item of ws_new to make, -1: none in the making */
static word *ws_idx;
static witem_t *ws_item;
static wrun_t ws_run[WS_MAXRUN];
static int ws_frame, ws_tag, ws_lasttic, ws_wanttic;
static vtxlist_callback_t ws_cb[3];     /* R_Generate{Lower,Upper,Middle}SegPlane */
static boolean (*ws_walls)(vtxlist_t *, int *);
static boolean (*ws_flats)(vtxlist_t *, int *);
static unsigned long st_frames, st_static, st_dynamic, st_runs, st_checked, st_bad, st_builds;

static int AskContext(void);

static void FreeSet(wset_t *w)
{
	free(w->look); free(w->seg); free(w->wall); free(w->flat); free(w->vert);
	memset(w, 0, sizeof(*w));
}

static int NewSet(wset_t *w)
{
	int i, n = 0;

	memset(w, 0, sizeof(*w));
	/* room for all there can be: most walls have one or two parts */
	for (i = 0; i < numsubsectors; i++)
		n += 2 * subsectors[i].numleafs;
	for (i = 0; i < numsegs; i++) {
		seg_t *g = &segs[i];

		if (g->linedef && g->sidedef)
			n += 4 * ((g->sidedef->midtexture != 1) + (g->backsector ? (g->sidedef->bottomtexture != 1) +
				(g->sidedef->toptexture != 1) : 0));
	}
	n += WS_BLOCKS * 64;            /* what the blocks' ends leave */
	if (n > WS_BLOCK * WS_BLOCKS)
		n = WS_BLOCK * WS_BLOCKS;
	w->maxvert = n;
	w->look = calloc(numsectors, sizeof(wlook_t));
	w->seg = calloc(numsegs, sizeof(wseg_t));
	w->wall = malloc(numsegs * 3 * sizeof(unsigned long));
	w->flat = malloc(numsubsectors * 2 * sizeof(unsigned long));
	w->vert = malloc(n * sizeof(vtx_t));
	if (!w->look || !w->seg || !w->wall || !w->flat || !w->vert) {
		FreeSet(w);
		return 0;
	}
	memset(w->wall, 0xff, numsegs * 3 * sizeof(unsigned long));
	memset(w->flat, 0xff, numsubsectors * 2 * sizeof(unsigned long));
	return 1;
}

static void Look(const sector_t *s, wlook_t *w)
{
	int i;

	memset(w, 0, sizeof(*w));
	if (i_interpolateframes.value) {
		w->z1 = s->frame_z1[1];
		w->z2 = s->frame_z2[1];
	}
	else {
		w->z1 = s->floorheight;
		w->z2 = s->ceilingheight;
	}
	w->xo = s->xoffset;
	w->yo = s->yoffset;
	w->floorpic = s->floorpic;
	w->ceilingpic = s->ceilingpic;
	w->flags = s->flags;
	for (i = 0; i < 5; i++) {
		const light_t *l = &lights[s->colors[i]];

		w->colors[i] = s->colors[i];
		w->rgb[i][0] = l->active_r;
		w->rgb[i][1] = l->active_g;
		w->rgb[i][2] = l->active_b;
	}
}

/* does s look as it did when w was made? R_SplitLineColor reads the heights
 * without the interpolation: both must be the same, a moving sector is not */
static int SameLook(const sector_t *s, const wlook_t *w)
{
	int i;

	if (w->z1 != s->floorheight || w->z2 != s->ceilingheight || w->xo != s->xoffset || w->yo != s->yoffset ||
	    w->floorpic != s->floorpic || w->ceilingpic != s->ceilingpic || w->flags != s->flags)
		return 0;
	if (i_interpolateframes.value && (w->z1 != s->frame_z1[1] || w->z2 != s->frame_z2[1]))
		return 0;
	for (i = 0; i < 5; i++) {
		const light_t *l = &lights[s->colors[i]];

		if (w->colors[i] != s->colors[i] || w->rgb[i][0] != (byte) l->active_r ||
		    w->rgb[i][1] != (byte) l->active_g || w->rgb[i][2] != (byte) l->active_b)
			return 0;
	}
	return 1;
}

static int SectorGood(const sector_t *s)
{
	int n = s - sectors;
	wsec_t *w = &ws_sec[n];

	if (w->seen == ws_frame)
		return w->good;
	w->seen = ws_frame;
	w->good = SameLook(s, &ws_cur.look[n]);
	if (w->good) {
		w->sum = 0;
		w->tic = gametic;
	}
	else {
		/* since when has it looked like this? */
		wlook_t l;
		const unsigned long *p = (const unsigned long *) &l;
		unsigned long sum = 1;
		int i;

		Look(s, &l);
		for (i = 0; i < (int) (sizeof(l) / sizeof(long)); i++)
			sum = ((sum << 5) | (sum >> 27)) * 9 + p[i];
		if (sum != w->sum) {
			w->sum = sum;
			w->tic = gametic;
		}
	}
	return w->good;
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

static int SegGood(const seg_t *g, const wseg_t *w)
{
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

static unsigned long Keep(wset_t *w, int n)
{
	const vtx_t *s = drawVertex;
	vtx_t *d;
	int i, first = w->nvert, b = first / WS_BLOCK;

	if (n <= 0 || n > WS_BLOCK)
		return WS_NONE;
	if (first % WS_BLOCK + n > WS_BLOCK)
		first = ++b * WS_BLOCK;         /* a piece lies in one block */
	if (first + n > w->maxvert)
		return WS_NONE;
	d = &w->vert[first];
	for (i = 0; i < n; i++, s++, d++) {
		*d = *s;
		d->r = s->a;            /* A R G B in memory */
		d->g = s->r;
		d->b = s->g;
		d->a = s->b;
	}
	w->nvert = first + n;
	w->fill[b] = w->nvert - b * WS_BLOCK;
	return (unsigned long) first;
}

/* the next n subsectors, then segs, of w; 0 when all are made. What changed
 * since w's looks were taken is left out */
static int Step(wset_t *w, int n)
{
	vtxlist_t vl;
	int k;

	memset(&vl, 0, sizeof(vl));
	for (; n > 0 && ws_at < numsubsectors; n--, ws_at++) {
		subsector_t *ss = &subsectors[ws_at];
		sector_t *s = ss->sector;

		if (ss->numleafs < 3 || !SameLook(s, &w->look[s - sectors]))
			continue;
		vl.data = ss;
		for (k = 0; k < 2; k++) {
			if ((k ? s->ceilingpic : s->floorpic) == skyflatnum || (!k && (s->flags & MS_LIQUIDFLOOR)))
				continue;
			vl.flags = k ? DLF_CEILING : 0;
			w->flat[ws_at * 2 + k] = Keep(w, Make(&vl, ws_flats));
		}
	}
	vl.flags = 0;
	for (; n > 0 && ws_at < numsubsectors + numsegs; n--, ws_at++) {
		int i = ws_at - numsubsectors, t[3];
		seg_t *g = &segs[i];

		if (!g->linedef || !g->sidedef || !g->frontsector || !SameLook(g->frontsector, &w->look[g->frontsector - sectors]) ||
		    (g->backsector && !SameLook(g->backsector, &w->look[g->backsector - sectors])))
			continue;
		SegState(g, &w->seg[i]);
		t[0] = g->backsector ? g->sidedef->bottomtexture : 1;
		t[1] = g->backsector ? g->sidedef->toptexture : 1;
		t[2] = g->sidedef->midtexture;
		vl.data = g;
		for (k = 0; k < 3; k++) {
			if (t[k] == 1)
				continue;
			vl.callback = ws_cb[k];
			w->wall[i * 3 + k] = Keep(w, Make(&vl, ws_walls));
		}
	}
	return ws_at < numsubsectors + numsegs;
}

static int Begin(void)
{
	int i;

	FreeSet(&ws_new);
	ws_at = -1;
	ws_lasttic = gametic;
	if (!NewSet(&ws_new))
		return 0;
	for (i = 0; i < numsectors; i++)
		Look(&sectors[i], &ws_new.look[i]);
	ws_at = 0;
	return 1;
}

static void Finish(void)
{
	int i;

	FreeSet(&ws_cur);
	ws_cur = ws_new;
	ws_cur.tag = ++ws_tag;
	memset(&ws_new, 0, sizeof(ws_new));
	ws_at = -1;
	ws_wanttic = -1;
	for (i = 0; i < numsectors; i++)
		ws_sec[i].seen = -1;
	st_builds++;
}

/* the level before this one goes: its vertices, too (P_SetupLevel's start) */
void Amiga_WorldStatFree(void)
{
	FreeSet(&ws_cur);
	FreeSet(&ws_new);
	free(ws_sec);
	ws_sec = NULL;
	ws_at = -1;
}

/* a new level, at P_SetupLevel's end */
void Amiga_WorldStatLevel(void)
{
	unsigned long t0 = Amiga_Ticks();
	float limit = i_brightness.value + 100.0f, f = 2.0f;
	light_t *save;
	int i;

	if (ws_mode < 0)
		ws_mode = Amiga_Tune('y') ? 2 : Amiga_Tune('u') ? 0 : 1;
	if (ws_ok == 0)
		AskContext();
	if (!ws_mode || !r_cardworld.value || ws_ok < 0)
		return;
	Amiga_WallCallbacks(ws_cb);
	Amiga_WorldProcs(&ws_walls, &ws_flats);
	if (ws_idx == NULL)
		ws_idx = malloc(WS_MAXIDX * sizeof(word));
	if (ws_item == NULL)
		ws_item = malloc(WS_MAXITEM * sizeof(witem_t));
	ws_sec = calloc(numsectors, sizeof(wsec_t));
	save = malloc(numlights * sizeof(light_t));
	if (!ws_idx || !ws_item || !ws_sec || !save) {
		free(save);
		Amiga_WorldStatFree();
		return;
	}
	for (i = 0; i < numsectors; i++) {
		ws_sec[i].seen = -1;
		ws_sec[i].tic = gametic;
	}
	/* the lights as T_FadeInBrightness's last step leaves them */
	memcpy(save, lights, numlights * sizeof(light_t));
	while (f + 2.0f < limit)
		f += 2.0f;
	R_SetLightFactor(f);
	if (Begin()) {
		while (Step(&ws_new, 1000))
			;
		Finish();
		I_Printf("[world] %d vertices for the card, made in %lu ms\n", ws_cur.nvert, Amiga_Ticks() - t0);
	}
	else
		Amiga_WorldStatFree();
	memcpy(lights, save, numlights * sizeof(light_t));
	free(save);
}

/* a new GL context: what it can is asked again, its card has nothing yet */
void Amiga_WorldStatContext(void)
{
	ws_ok = 0;
}

static int AskContext(void)
{
	const char *ext = (const char *) dglGetString(GL_EXTENSIONS);

	if (ext)
		ws_ok = (strstr(ext, "GL_RGL_static_arrays") != NULL && strstr(ext, "GL_RGL_arrays_tag") != NULL &&
			 strstr(ext, "GL_RGL_dynamic_arrays") != NULL) ? 1 : -1;
	return ws_ok;
}

static void Check(vtxlist_t *vl, unsigned long first, boolean (*proc)(vtxlist_t *, int *))
{
	const vtx_t *made = drawVertex;
	int i, n = Make(vl, proc);

	/* a pointer in a register: no (bd.l,An) address with drawVertex as its
	 * base, a form Emu68 froze on (2026-11-13) */
	__asm__ ("" : "+a" (made));
	st_checked++;
	for (i = 0; i < n; i++) {
		const vtx_t *s = &made[i], *d = &ws_cur.vert[first + i];

		if (memcmp(s, d, 20) != 0 || d->r != s->a || d->g != s->r || d->b != s->g || d->a != s->b) {
			if (st_bad++ < 8)
				I_Printf("[world] MISMATCH %s %d vertex %d of %d\n", proc == ws_walls ? "seg" : "subsector",
					 (int) (proc == ws_walls ? (seg_t *) vl->data - segs : (subsector_t *) vl->data - subsectors), i, n);
			break;
		}
	}
}

/* the items of block b */
static void DrawBlock(int b, int nitem, int tag)
{
	unsigned long lo = (unsigned long) b * WS_BLOCK;
	vtx_t *base = &ws_cur.vert[lo];
	wrun_t *r = NULL;
	int i, j, nrun = 0, nidx = 0;

	for (i = 0; i < nitem; i++) {
		const witem_t *t = &ws_item[i];
		unsigned long first = t->first - lo;
		word *d;

		if (first >= WS_BLOCK)
			continue;
		if (r == NULL || r->texid != t->texid) {
			r = &ws_run[nrun++];
			r->texid = t->texid;
			r->flags = t->flags;
			r->first = nidx;
			r->count = 0;
		}
		d = &ws_idx[nidx];
		if (tag == DLT_WALL) {
			d[0] = first; d[1] = first + 1; d[2] = first + 2;
			d[3] = first + 3; d[4] = first + 2; d[5] = first + 1;
		}
		else
			for (j = 0; j < t->nv - 2; j++, d += 3) {
				d[0] = first; d[1] = first + 1 + j; d[2] = first + 2 + j;
			}
		j = (t->nv - 2) * 3;
		nidx += j;
		r->count += j;
	}
	if (!nrun)
		return;
	dglTexCoordPointer(2, GL_FLOAT, sizeof(vtx_t), &base->tu);
	dglVertexPointer(3, GL_FLOAT, sizeof(vtx_t), base);
	dglColorPointer(4, MGL_UBYTE_ARGB, sizeof(vtx_t), &base->r);
	glLockArrays(0, ws_cur.fill[b]);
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
	st_runs += nrun;
}

/* DL_ProcessDrawList, after the sort: draws what the card has and leaves the
 * rest in the list */
void Amiga_WorldStatDraw(drawlist_t *dl, int tag, boolean (*proc)(vtxlist_t *, int *))
{
	int i, j, k, out = 0, nitem = 0, nidx = 0, ntex = 0, lasttex = -1, still = 0, n = dl->index;
	int blocks[WS_BLOCKS];

	if (ws_cur.vert == NULL || !r_cardworld.value || r_fillmode.value <= 0 || n <= 0 || !has_GL_ARB_multitexture ||
	    (ws_ok == 0 ? AskContext() : ws_ok) < 0)
		return;
	if (tag == DLT_WALL) {
		/* test aid, Doom64Tune=f: another brightness 200 tics into a run,
		 * so that a new set is made while the level is played */
		static int aid = -1;

		if (aid < 0)
			aid = Amiga_Tune('f');
		if (aid > 0 && gametic >= 200) {
			aid = 0;
			CON_CvarSetValue("i_brightness", i_brightness.value + 40.0f);
			R_RefreshBrightness();
		}
		ws_frame++;
		st_frames++;
	}
	memset(blocks, 0, sizeof(blocks));

	for (i = 0; i < n; i++) {
		vtxlist_t *vl = &dl->list[i];
		unsigned long first = WS_NONE;
		int nv = 4;

		if (!vl->data)
			break;
		if (vl->params == 0) {
			if (tag == DLT_WALL) {
				seg_t *g = (seg_t *) vl->data;

				for (k = 0; k < 3 && vl->callback != ws_cb[k]; k++)
					;
				if (k < 3) {
					int good = SectorGood(g->frontsector);

					if (g->backsector && !SectorGood(g->backsector))
						good = 0;
					if (good && SegGood(g, &ws_cur.seg[g - segs]))
						first = ws_cur.wall[(g - segs) * 3 + k];
					else if (gametic - ws_sec[g->frontsector - sectors].tic >= WS_STILL &&
						 (!g->backsector || ws_sec[g->backsector - sectors].good ||
						  gametic - ws_sec[g->backsector - sectors].tic >= WS_STILL))
						still++;
				}
			}
			else if (!(vl->flags & (DLF_WATER1 | DLF_WATER2))) {
				subsector_t *ss = (subsector_t *) vl->data;

				nv = ss->numleafs;
				if (SectorGood(ss->sector))
					first = ws_cur.flat[(ss - subsectors) * 2 + ((vl->flags & DLF_CEILING) ? 1 : 0)];
				else if (gametic - ws_sec[ss->sector - sectors].tic >= WS_STILL)
					still++;
			}
		}
		if (first != WS_NONE && nitem < WS_MAXITEM && nidx + (nv - 2) * 3 <= WS_MAXIDX &&
		    ((int) vl->texid == lasttex || ntex < WS_MAXRUN)) {
			witem_t *t = &ws_item[nitem++];

			if ((int) vl->texid != lasttex) {
				lasttex = vl->texid;
				ntex++;
			}
			t->first = first;
			t->nv = nv;
			t->texid = vl->texid;
			t->flags = vl->flags;
			nidx += (nv - 2) * 3;
			blocks[first / WS_BLOCK] = 1;
			if (ws_mode == 2)
				Check(vl, first, proc);
		}
		else {
			if (out != i)
				dl->list[out] = *vl;
			out++;
		}
	}
	st_static += nitem;
	st_dynamic += out;
	for (j = out; j < i; j++)
		dl->list[j].data = NULL;
	dl->index = out;

	if (nitem) {
		dglActiveTextureARB(GL_TEXTURE1_ARB);
		dglDisable(GL_TEXTURE_2D);
		dglActiveTextureARB(GL_TEXTURE0_ARB);
		dglHint(HINT_DYNAMIC_ARRAYS, GL_DONT_CARE);
		dglHint(HINT_STATIC_ARRAYS, GL_NICEST);
		dglHint(HINT_ARRAYS_TAG, ws_cur.tag);
		for (i = 0; i < WS_BLOCKS; i++)
			if (blocks[i])
				DrawBlock(i, nitem, tag);
		dglHint(HINT_ARRAYS_TAG, 0);
		dglHint(HINT_STATIC_ARRAYS, GL_DONT_CARE);
		dglHint(HINT_DYNAMIC_ARRAYS, GL_NICEST);
		dglActiveTextureARB(GL_TEXTURE1_ARB);
		dglEnable(GL_TEXTURE_2D);
		dglActiveTextureARB(GL_TEXTURE0_ARB);
		Amiga_DglResetPointers();
		dglSetVertex(drawVertex);
	}

	/* a new set? Made beside this one, a few pieces a frame */
	if (tag != DLT_WALL)
		return;
	if (ws_at >= 0) {
		if (!Step(&ws_new, WS_STEP))
			Finish();
	}
	else if (still * 3 > n) {
		if (ws_wanttic < 0)
			ws_wanttic = gametic;
		else if (gametic - ws_wanttic >= WS_WANT && gametic - ws_lasttic >= WS_AGAIN)
			Begin();
	}
	else
		ws_wanttic = -1;
}

void Amiga_WorldStatReport(void)
{
	if (!st_frames)
		return;
	I_Printf("[world] a frame: %lu walls and flats from the card in %lu draws, %lu the old way; "
		 "%d vertices, %lu times made\n", st_static / st_frames, st_runs / st_frames, st_dynamic / st_frames,
		 ws_cur.nvert, st_builds);
	if (ws_mode == 2)
		I_Printf("[world] check: %lu compared, %lu mismatches\n", st_checked, st_bad);
}
