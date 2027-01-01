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
// DESCRIPTION: Vertex draw lists.
// Stores geometry info produced by R_RenderBSPNode into a list for optimal rendering
//
//-----------------------------------------------------------------------------

#include "doomdef.h"
#include "doomstat.h"
#include "d_devstat.h"
#include "r_local.h"
#include "gl_texture.h"
#include "gl_main.h"
#include "r_drawlist.h"
#include "i_system.h"
#include "z_zone.h"

vtx_t drawVertex[MAXDLDRAWCOUNT];

static float envcolor[4] = { 0, 0, 0, 0 };

drawlist_t drawlist[NUMDRAWLISTS];

CVAR_EXTERNAL(r_texturecombiner);

//
// DL_AddVertexList
//

vtxlist_t* DL_AddVertexList(drawlist_t* dl) {
	vtxlist_t* list;

	list = &dl->list[dl->index];

	if (list == &dl->list[dl->max - 1]) {
		// add a new list to the array
		dl->max++;

		// allocate array
		dl->list =
			(vtxlist_t*)Z_Realloc(dl->list,
				dl->max * sizeof(vtxlist_t), PU_LEVEL, NULL);

		dmemset(&dl->list[dl->max - 1], 0, sizeof(vtxlist_t));

		list = &dl->list[dl->index];
	}

	list->flags = 0;
	list->texid = 0;
	list->params = 0;

	return &dl->list[dl->index++];
}

//
// SortDrawList
//

static int SortDrawList(const void* a, const void* b) {
	vtxlist_t* xa = (vtxlist_t*)a;
	vtxlist_t* xb = (vtxlist_t*)b;

	return xb->texid - xa->texid;
}

//
// SortSprites
//

static int SortSprites(const void* a, const void* b) {
	visspritelist_t* xa = (visspritelist_t*)((const vtxlist_t*)a)->data;
	visspritelist_t* xb = (visspritelist_t*)((const vtxlist_t*)b)->data;

	return xb->dist - xa->dist;
}

#ifdef DOOM64_AMIGA
//
// Amiga_SortDrawList
//
// qsort with a comparison callback over the wall and flat lists, every
// frame, was ~6% of a frame on the A4000D (PC profile, 2026-11-12). Three
// stable counting passes give the order upstream's qsort gives -- texid
// (flags << 16 | texture) descending, so empty entries (texid 0) stay at
// the end where the draw loop stops -- and, within one texid, the entries
// grouped by params, so batches that may merge (same texid AND params)
// lie side by side; upstream left equal texids in any params order. The
// draw order inside a texture group changes; the depth test makes that
// invisible for the opaque walls and flats.
//
// Returns false when a key is out of range (then qsort as upstream).
//

static vtxlist_t* amiga_sortbuf;
static int amiga_sortcap;
static int* amiga_counts;
static int amiga_countcap;

static boolean Amiga_CountPass(vtxlist_t* src, vtxlist_t* dst, int n, int pass, int buckets) {
	int i, k, sum;

	for (k = 0; k < buckets; k++) {
		amiga_counts[k] = 0;
	}
	for (i = 0; i < n; i++) {
		k = pass == 0 ? src[i].params : pass == 1 ? (int)(src[i].texid & 0xffff) : (int)(src[i].texid >> 16);
		amiga_counts[k]++;
	}
	// descending keys, each bucket keeping its input order (stable)
	sum = 0;
	for (k = buckets - 1; k >= 0; k--) {
		int c = amiga_counts[k];

		amiga_counts[k] = sum;
		sum += c;
	}
	for (i = 0; i < n; i++) {
		k = pass == 0 ? src[i].params : pass == 1 ? (int)(src[i].texid & 0xffff) : (int)(src[i].texid >> 16);
		dst[amiga_counts[k]++] = src[i];
	}
	return true;
}

static boolean Amiga_SortDrawList(drawlist_t* dl) {
	int n = dl->index;
	int i;
	int maxp = 0, maxt = 0, maxf = 0, need;
	vtxlist_t* list = dl->list;

	if (n < 2) {
		return true;
	}
	for (i = 0; i < n; i++) {
		int p = list[i].params;
		unsigned int t = (unsigned int)list[i].texid;

		if (p < 0 || p > 255 || (t >> 16) > 255) {
			return false;
		}
		if (p > maxp) maxp = p;
		if ((int)(t & 0xffff) > maxt) maxt = (int)(t & 0xffff);
		if ((int)(t >> 16) > maxf) maxf = (int)(t >> 16);
	}
	need = maxt + 1;
	if (need < 256) {
		need = 256;
	}
	if (n > amiga_sortcap) {
		vtxlist_t* b = (vtxlist_t*)realloc(amiga_sortbuf, n * sizeof(vtxlist_t));

		if (b == NULL) {
			return false;
		}
		amiga_sortbuf = b;
		amiga_sortcap = n;
	}
	if (need > amiga_countcap) {
		int* c = (int*)realloc(amiga_counts, need * sizeof(int));

		if (c == NULL) {
			return false;
		}
		amiga_counts = c;
		amiga_countcap = need;
	}
	// least significant first: params, texture, flags
	Amiga_CountPass(list, amiga_sortbuf, n, 0, maxp + 1);
	Amiga_CountPass(amiga_sortbuf, list, n, 1, maxt + 1);
	if (maxf > 0) {
		Amiga_CountPass(list, amiga_sortbuf, n, 2, maxf + 1);
		memcpy(list, amiga_sortbuf, n * sizeof(vtxlist_t));
	}
	return true;
}
#endif

//
// DL_ProcessDrawList
//

#ifdef DOOM64_AMIGA
/* Sprites in batches. Upstream gives every sprite a draw of its own -- on
 * the A4000D some 166 us each, 12.5 of MAP33's 67 ms frame for its 75
 * sprites (MEASURED 2026-11-14 with Doom64Phases), of which they use only
 * 40 different textures. The sprites are drawn far to near, blended, with
 * the depth test but no depth writes: two sprites whose pixels do not meet
 * give the same picture in either order. So a sprite joins the last batch
 * of the same texture, palette, light (params), nightmare blend and culling
 * when it overlaps none of the sprites drawn after that batch began, else
 * it begins a batch of its own; the batches are drawn in order, each with
 * upstream's state calls once and its sprites in their order as one draw.
 * The overlap test uses each quad's screen rectangle (projected by the
 * frame's matrix, rounded out by two pixels; a quad near or behind the eye
 * counts as the whole screen), so it can only say "overlap" too often.
 * MEASURED on the A4000D, MAP33, palettes precached (2026-11-15, ABBA):
 * 75 sprite draws a frame -> 43, 14.4 / 14.4 -> 14.9 / 14.6 fps; the
 * sprites' time is mostly their CPU preparation (~5.4 ms) and RadeonGL's
 * work per vertex (its flush copies ~40 KB a frame), not the draw count.
 * Frozen frames (Doom64FreezeAt) byte-identical to a draw a sprite.
 * Doom64Tune=s: a draw a sprite, as upstream. */
#define AMIGA_SPR_MAX 384
extern float amiga_clipm[16];
int Amiga_DglImmediateLimit(int n);
static vtx_t spr_v[AMIGA_SPR_MAX][4];
static int spr_tex[AMIGA_SPR_MAX], spr_par[AMIGA_SPR_MAX], spr_flg[AMIGA_SPR_MAX];
static float spr_box[AMIGA_SPR_MAX][4];
static short spr_next[AMIGA_SPR_MAX], bat_head[AMIGA_SPR_MAX], bat_tail[AMIGA_SPR_MAX];
static char spr_boxed[AMIGA_SPR_MAX];      /* spr_box worked out (only when a test needs it) */
unsigned long amiga_stat_sprite_draws;

static void Amiga_SpriteBox(int s) {
	const float* m = amiga_clipm;
	float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
	int k;

	for (k = 0; k < 4; k++) {
		const vtx_t* v = &spr_v[s][k];
		float xc = m[0] * v->x + m[4] * v->y + m[8] * v->z + m[12];
		float yc = m[1] * v->x + m[5] * v->y + m[9] * v->z + m[13];
		float wc = m[3] * v->x + m[7] * v->y + m[11] * v->z + m[15];
		float sx, sy;

		if (wc < 0.01f) {
			x0 = y0 = -1e30f;
			x1 = y1 = 1e30f;
			break;
		}
		sx = (xc / wc + 1.0f) * 0.5f * (float)video_width;
		sy = (yc / wc + 1.0f) * 0.5f * (float)video_height;
		if (sx < x0) x0 = sx;
		if (sx > x1) x1 = sx;
		if (sy < y0) y0 = sy;
		if (sy > y1) y1 = sy;
	}
	spr_box[s][0] = x0 - 2.0f;
	spr_box[s][1] = y0 - 2.0f;
	spr_box[s][2] = x1 + 2.0f;
	spr_box[s][3] = y1 + 2.0f;
}

static boolean Amiga_SpritesMeet(int a, int b) {
	if (!spr_boxed[a]) {
		Amiga_SpriteBox(a);
		spr_boxed[a] = 1;
	}
	if (!spr_boxed[b]) {
		Amiga_SpriteBox(b);
		spr_boxed[b] = 1;
	}
	return !(spr_box[a][2] < spr_box[b][0] || spr_box[b][2] < spr_box[a][0] ||
		spr_box[a][3] < spr_box[b][1] || spr_box[b][3] < spr_box[a][1]);
}

static boolean Amiga_SpriteBatches(drawlist_t* dl) {
	static int off = -1;
	boolean checkNightmare = false;
	int n = 0, nb = 0, i, b, c, m, ok, limit;

	if (off < 0) {
		off = Amiga_Tune('s');
	}
	if (off || dl->index > AMIGA_SPR_MAX) {
		return false;
	}
	for (i = 0; i < dl->index; i++) {
		vtxlist_t* head = &dl->list[i];
		visspritelist_t* vis;
		mobj_t* mo;

		if (!head->data) {
			break;
		}
		vis = (visspritelist_t*)head->data;
		mo = vis->spr;
		if (!mo || !head->callback(vis, spr_v[n])) {
			continue;       /* as ProcessSprites: not drawn */
		}
		head->data = NULL;
		spr_tex[n] = head->texid;
		spr_par[n] = head->params;
		spr_flg[n] = mo->flags & (MF_NIGHTMARE | MF_RENDERLASER);
		spr_next[n] = -1;
		spr_boxed[n] = 0;
		for (b = nb - 1; b >= 0; b--) {
			int k = bat_head[b];

			if (spr_tex[k] == spr_tex[n] && spr_par[k] == spr_par[n] && spr_flg[k] == spr_flg[n]) {
				break;
			}
		}
		ok = (b >= 0);
		for (c = b + 1; ok && c < nb; c++) {
			for (m = bat_head[c]; m >= 0; m = spr_next[m]) {
				if (Amiga_SpritesMeet(n, m)) {
					ok = 0;
					break;
				}
			}
		}
		if (ok) {
			spr_next[bat_tail[b]] = (short)n;
			bat_tail[b] = (short)n;
		}
		else {
			bat_head[nb] = bat_tail[nb] = (short)n;
			nb++;
		}
		n++;
	}

	/* a batch of up to 16 quads through glBegin/glEnd as triangles
	 * (MEASURED on the A4000D: as fast as or faster than the array path
	 * for these) */
	limit = Amiga_DglImmediateLimit(96);
	for (b = 0; b < nb; b++) {
		int k = bat_head[b];
		int cnt = 0;

		/* upstream's calls for a sprite, once for its batch */
		GL_SetState(GLSTATE_CULL, !(spr_flg[k] & MF_RENDERLASER));
		GL_BindSpriteTexture(spr_tex[k] & 0xffff, spr_tex[k] >> 24);
		if ((checkNightmare ^ ((spr_flg[k] & MF_NIGHTMARE) != 0))) {
			if (!checkNightmare && (spr_flg[k] & MF_NIGHTMARE)) {
				dglBlendFunc(GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR);
				checkNightmare ^= 1;
			}
			else if (checkNightmare && !(spr_flg[k] & MF_NIGHTMARE)) {
				dglBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
				checkNightmare ^= 1;
			}
		}
		if (r_texturecombiner.value > 0) {
			envcolor[0] = envcolor[1] = envcolor[2] = ((float)spr_par[k] / 255.0f);
			GL_SetEnvColor(envcolor);
		}
		else {
			int l = (spr_par[k] >> 1);

			GL_UpdateEnvTexture(D_RGBA(l, l, l, 0xff));
		}
		for (m = k; m >= 0 && cnt + 4 <= MAXDLDRAWCOUNT; m = spr_next[m]) {
			dmemcpy(&drawVertex[cnt], spr_v[m], 4 * sizeof(vtx_t));
			dglTriangle(cnt + 0, cnt + 1, cnt + 2);
			dglTriangle(cnt + 3, cnt + 2, cnt + 1);
			cnt += 4;
		}
		dglDrawGeometry(cnt, drawVertex);
		amiga_stat_sprite_draws++;
	}
	Amiga_DglImmediateLimit(limit);
	return true;
}
#endif

#ifdef DOOM64_AMIGA
unsigned long amiga_stat_tagdraws[4];   /* draws by list, Amiga_DglReport */
unsigned long amiga_stat_sprites, amiga_stat_sprite_same, amiga_stat_sprite_keys;
#endif

void DL_ProcessDrawList(int tag, boolean(*procfunc)(vtxlist_t*, int*)) {
	drawlist_t* dl;
	int i;
	int drawcount = 0;
	vtxlist_t* head;
	vtxlist_t* tail;
	boolean checkNightmare = false;

	if (tag < 0 && tag >= NUMDRAWLISTS) {
		return;
	}

	dl = &drawlist[tag];

	if (dl->max > 0) {
		int palette = 0;

		if (tag != DLT_SPRITE) {
#ifdef DOOM64_AMIGA
			/* Doom64Tune=q: upstream's qsort (A/B) */
			static int oldsort = -1;

			if (oldsort < 0)
				oldsort = Amiga_Tune('q');
			if (oldsort || !Amiga_SortDrawList(dl))
#endif
			qsort(dl->list, dl->index, sizeof(vtxlist_t), SortDrawList);
#ifdef DOOM64_AMIGA
			if (tag == DLT_WALL || tag == DLT_FLAT) {
				Amiga_WorldStatDraw(dl, tag, procfunc);
			}
#endif
		}
		else if (dl->index >= 2) {
			qsort(dl->list, dl->index, sizeof(vtxlist_t), SortSprites);
#ifdef DOOM64_AMIGA
			/* the sprites that could share their neighbour's draw: the same
			 * texture and palette, light, nightmare blend and culling (a
			 * count for Amiga_DglReport; only with Doom64Phases, a test
			 * aid: the key count compares every sprite with each before) */
			if (amiga_phases > 0) {
				int k;

				/* distinct texture+state keys this frame: the fewest draws a
				 * reordering could reach */
				{
					int u, v, n = 0;

					for (u = 0; u < dl->index && dl->list[u].data; u++) {
						mobj_t* mu = ((visspritelist_t*)dl->list[u].data)->spr;

						for (v = 0; v < u; v++) {
							mobj_t* mv = ((visspritelist_t*)dl->list[v].data)->spr;

							if (dl->list[v].texid == dl->list[u].texid && dl->list[v].params == dl->list[u].params &&
								mu && mv && !((mu->flags ^ mv->flags) & (MF_NIGHTMARE | MF_RENDERLASER)))
								break;
						}
						if (v == u)
							n++;
					}
					amiga_stat_sprite_keys += n;
				}
				for (k = 1; k < dl->index && dl->list[k].data; k++) {
					vtxlist_t* a = &dl->list[k - 1];
					vtxlist_t* b = &dl->list[k];
					mobj_t* ma = ((visspritelist_t*)a->data)->spr;
					mobj_t* mb = ((visspritelist_t*)b->data)->spr;

					amiga_stat_sprites++;
					if (a->texid == b->texid && a->params == b->params && ma && mb &&
						!((ma->flags ^ mb->flags) & (MF_NIGHTMARE | MF_RENDERLASER))) {
						amiga_stat_sprite_same++;
					}
				}
			}
			if (Amiga_SpriteBatches(dl)) {
				return;
			}
#endif
		}

		tail = &dl->list[dl->index];

		for (i = 0; i < dl->index; i++) {
			vtxlist_t* rover;

			head = &dl->list[i];

			// break if no data found in list
			if (!head->data) {
				break;
			}

			if (drawcount >= MAXDLDRAWCOUNT) {
				I_Error("DL_ProcessDrawList: Draw overflow by %i, tag=%i", dl->index, tag);
			}

			if (procfunc) {
				if (!procfunc(head, &drawcount)) {
					continue;
				}
			}

			rover = head + 1;

			if (tag != DLT_SPRITE) {
				if (rover != tail) {
					if (head->texid == rover->texid && head->params == rover->params) {
						continue;
					}
				}
			}

			// setup texture ID
			if (tag == DLT_SPRITE) {
				unsigned int flags = ((visspritelist_t*)head->data)->spr->flags;

				// textid in sprites contains hack that stores palette index data
				palette = head->texid >> 24;
				head->texid = head->texid & 0xffff;
				GL_BindSpriteTexture(head->texid, palette);

				// villsa 12152013 - change blend states for nightmare things
				if ((checkNightmare ^ (flags & MF_NIGHTMARE))) {
					if (!checkNightmare && (flags & MF_NIGHTMARE)) {
						dglBlendFunc(GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR);
						checkNightmare ^= 1;
					}
					else if (checkNightmare && !(flags & MF_NIGHTMARE)) {
						dglBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
						checkNightmare ^= 1;
					}
				}
			}
			else {
				head->texid = (head->texid & 0xffff);
				GL_BindWorldTexture(head->texid, 0, 0);
			}

			// non sprite textures must repeat or mirrored-repeat
#ifdef DOOM64_AMIGA
			/* without mirroring in the library a world texture is always
			 * GL_REPEAT already (Amiga_WorldWrapFixed, gl_texture.c) */
			if (tag == DLT_WALL && !Amiga_WorldWrapFixed()) {
#else
			if (tag == DLT_WALL) {
#endif
#ifdef DOOM64_AMIGA
				/* GL_REPEAT where the library refuses mirroring (RadeonGL 0.11) */
				dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S,
					head->flags & DLF_MIRRORS ? amiga_mirror_wrap : GL_REPEAT);
#else
				dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S,
					head->flags & DLF_MIRRORS ? GL_MIRRORED_REPEAT : GL_REPEAT);
#endif
				dglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T,
#ifdef DOOM64_AMIGA
					head->flags & DLF_MIRRORT ? amiga_mirror_wrap : GL_REPEAT);
#else
					head->flags & DLF_MIRRORT ? GL_MIRRORED_REPEAT : GL_REPEAT);
#endif
			}
			
            if(r_texturecombiner.value > 0) {
                envcolor[0] = envcolor[1] = envcolor[2] = ((float)head->params / 255.0f);
                GL_SetEnvColor(envcolor);
            }
            else {
                int l = (head->params >> 1);

                GL_UpdateEnvTexture(D_RGBA(l, l, l, 0xff));
            }

            dglDrawGeometry(drawcount, drawVertex);
#ifdef DOOM64_AMIGA
			if (tag >= 0 && tag < 4) {
				amiga_stat_tagdraws[tag]++;
			}
#endif

			// count vertex size
			if (devparm) {
				vertCount += drawcount;
			}

			drawcount = 0;
			head->data = NULL;
		}
	}
}

//
// DL_GetDrawListSize
//

int DL_GetDrawListSize(int tag) {
	int i;

	for (i = 0; i < NUMDRAWLISTS; i++) {
		drawlist_t* dl;

		if (i != tag) {
			continue;
		}

		dl = &drawlist[i];
		return dl->max * sizeof(vtxlist_t);
	}

	return 0;
}

//
// DL_BeginDrawList
//

void DL_BeginDrawList(boolean t, boolean a) {
    dglSetVertex(drawVertex);

    GL_SetTextureUnit(0, t);

    if(a) {
        dglTexCombColorf(GL_TEXTURE0_ARB, envcolor, GL_ADD);
    }
}

//
// DL_Init
// Intialize draw lists
//

void DL_Init(void) {
	drawlist_t* dl;
	int i;

	for (i = 0; i < NUMDRAWLISTS; i++) {
		dl = &drawlist[i];

		dl->index = 0;
		dl->max = 1;
		dl->list = Z_Calloc(sizeof(vtxlist_t) * dl->max, PU_LEVEL, 0);
	}
}
