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
unsigned long amiga_stat_tagdraws[4];   /* draws by list, Amiga_DglReport */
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
		}
		else if (dl->index >= 2) {
			qsort(dl->list, dl->index, sizeof(vtxlist_t), SortSprites);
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
