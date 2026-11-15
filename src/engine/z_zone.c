// Emacs style mode select   -*- C -*-
//-----------------------------------------------------------------------------
//
// Copyright(C) 1993-1997 Id Software, Inc.
// Copyright(C) 2005 Simon Howard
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
//      Zone Memory Allocation. Neat.
//
//-----------------------------------------------------------------------------

#include <stdlib.h>

#include "z_zone.h"
#include "i_system.h"
#include "doomdef.h"
#include "doomstat.h"

#define ZONEID    0x1d4a11
//#define ZONEFILE

#ifdef ZONEFILE

static FILE* zonelog;

static void Z_OpenLogFile(void) {
	zonelog = fopen("zonelog.txt", "w");
}

static void Z_CloseLogFile(void) {
	if (zonelog) {
		fputs("Closing zone log", zonelog);
		fclose(zonelog);
		zonelog = NULL;
	}
}

static void Z_LogPrintf(const char* msg, ...) {
	if (zonelog) {
		va_list ap;

		fprintf(zonelog, "%i: ", gametic);
		va_start(ap, msg);
		vfprintf(zonelog, msg, ap);
		va_end(ap);

		// flush after every message
		fflush(zonelog);
	}
}

static void Z_LogPuts(const char* msg) {
	if (zonelog) {
		fputs(msg, zonelog);
	}
}

#endif

// Linked list of allocated blocks for each tag type

static memblock_t* allocated_blocks[PU_MAX];

//
// Z_InsertBlock
// Add a block into the linked list for its type.
//

static void Z_InsertBlock(memblock_t* block) {
	block->prev = NULL;
	block->next = allocated_blocks[block->tag];
	allocated_blocks[block->tag] = block;

	if (block->next != NULL) {
		block->next->prev = block;
	}
}

//
// Z_RemoveBlock
// Remove a block from its linked list.
//

static void Z_RemoveBlock(memblock_t* block) {
	// Unlink from list
	if (block->prev == NULL) {
		allocated_blocks[block->tag] = block->next;    // Start of list
	}
	else {
		block->prev->next = block->next;
	}

	if (block->next != NULL) {
		block->next->prev = block->prev;
	}
}

//
// Z_Init
//

void Z_Init(void) {
	dmemset(allocated_blocks, 0, sizeof(allocated_blocks));

#ifdef ZONEFILE
	atexit(Z_CloseLogFile); // exit handler
	Z_OpenLogFile();

	Z_LogPrintf("* Z_Init\n");
#endif
}

#ifdef DOOM64_AMIGA
/* Small blocks kept for the next Z_Malloc of the same size. Every block
 * is a libnix malloc, and libnix's malloc tries exec's Allocate on each
 * of its memory headers in turn (a semaphore around it) while free looks
 * for the header that holds the block: with a level's ~38 MB in blocks,
 * the things spawned and removed in play (missiles, puffs, blood, smoke:
 * a mobj each) cost 12% of the game logic in MAP33, the intro, on the
 * A4000D (MEASURED 2026-11-15: malloc, free and exec under them, 69 of
 * 567 samples under P_Ticker). A freed block of a size seen before goes
 * onto that size's list instead, and a Z_Malloc of the size takes it back
 * -- the same memory a malloc would give, only found sooner: the game
 * logic does not see which block it gets (the world hash, Doom64WorldHash,
 * stays the same). Up to AMIGA_ZC_SIZES sizes of at most AMIGA_ZC_MAX
 * bytes, AMIGA_ZC_KEEP blocks each; a size gets its list from a block of
 * play (PU_LEVEL, PU_LEVSPEC, the frame's PU_AUTO -- Z_FreeAlloca's
 * blocks are kept too), not from the start's strings, which took all
 * eight lists before the first mobj was freed (MEASURED 2026-11-15:
 * 174 of 5810 Z_Mallocs). A failed malloc frees them all.
 * Doom64Tune=Z: every block malloc'd and freed, as upstream. */
#define AMIGA_ZC_SIZES  8
#define AMIGA_ZC_MAX    512
#define AMIGA_ZC_KEEP   256

typedef struct {
	int         size;       /* the user's size, 0: a free slot */
	int         count;
	memblock_t* head;       /* through ->next */
} amiga_zc_t;

static amiga_zc_t amiga_zc[AMIGA_ZC_SIZES];
static int amiga_zc_on = -1;
static unsigned long amiga_zc_mallocs, amiga_zc_hits, amiga_zc_puts;

static amiga_zc_t* Amiga_ZCacheFind(int size, boolean claim) {
	int i;

	if (amiga_zc_on < 0) {
		amiga_zc_on = !Amiga_Tune('Z');
	}
	if (!amiga_zc_on || size > AMIGA_ZC_MAX) {
		return NULL;
	}
	for (i = 0; i < AMIGA_ZC_SIZES; i++) {
		if (amiga_zc[i].size == size) {
			return &amiga_zc[i];
		}
	}
	if (claim) {
		for (i = 0; i < AMIGA_ZC_SIZES; i++) {
			if (amiga_zc[i].size == 0) {
				amiga_zc[i].size = size;
				return &amiga_zc[i];
			}
		}
	}
	return NULL;
}

/* a block already out of its tag's list: kept (true) or not */
static boolean Amiga_ZCachePut(memblock_t* block) {
	amiga_zc_t* zc = Amiga_ZCacheFind(block->size, block->tag == PU_LEVEL
		|| block->tag == PU_LEVSPEC || block->tag == PU_AUTO);

	if (zc == NULL || zc->count >= AMIGA_ZC_KEEP) {
		return false;
	}
	block->id = 0;          /* a second Z_Free of it fails as upstream's */
	block->next = zc->head;
	zc->head = block;
	zc->count++;
	amiga_zc_puts++;
	return true;
}

static memblock_t* Amiga_ZCacheGet(int size) {
	amiga_zc_t* zc = Amiga_ZCacheFind(size, false);
	memblock_t* block;

	amiga_zc_mallocs++;
	if (zc == NULL || zc->head == NULL) {
		return NULL;
	}
	block = zc->head;
	zc->head = block->next;
	zc->count--;
	amiga_zc_hits++;
	return block;
}

/* every kept block back to libnix (a malloc failed) */
static boolean Amiga_ZCacheFlush(void) {
	boolean any = false;
	int i;

	for (i = 0; i < AMIGA_ZC_SIZES; i++) {
		while (amiga_zc[i].head != NULL) {
			memblock_t* block = amiga_zc[i].head;

			amiga_zc[i].head = block->next;
			free(block);
			any = true;
		}
		amiga_zc[i].count = 0;
	}
	return any;
}

/* with Doom64Phases: how often a Z_Malloc found its block kept */
void Amiga_ZoneReport(void) {
	int i;

	if (amiga_phases <= 0 || amiga_zc_mallocs == 0) {
		return;
	}
	I_Printf("[zone] %lu Z_Mallocs, %lu from the kept blocks, %lu blocks kept on Z_Free\n",
		amiga_zc_mallocs, amiga_zc_hits, amiga_zc_puts);
	for (i = 0; i < AMIGA_ZC_SIZES; i++) {
		if (amiga_zc[i].size) {
			I_Printf("[zone]   %4d bytes: %d kept now\n", amiga_zc[i].size, amiga_zc[i].count);
		}
	}
}
#endif

//
// Z_Free
//

void (Z_Free)(void* ptr, const char* file, int line) {
	memblock_t* block;

	block = (memblock_t*)((byte*)ptr - sizeof(memblock_t));

	if (block->id != ZONEID) {
		I_Error("Z_Free: freed a pointer without ZONEID (%s:%d)", file, line);
	}

	// clear the user's mark
	if (block->user != NULL) {
		*block->user = NULL;
	}

	Z_RemoveBlock(block);

#ifdef DOOM64_AMIGA
	if (!Amiga_ZCachePut(block))
#endif
	// Free back to system
	free(block);

#ifdef ZONEFILE
	Z_LogPrintf("* Z_Free(ptr=%p, file=%s:%d)\n", ptr, file, line);
#endif
}

//
// Z_ClearCache
//
// Empty data from the cache list to allocate enough data of the size
// required.
//
// Returns true if any blocks were freed.
//

static boolean Z_ClearCache(int size) {
	memblock_t* block;
	memblock_t* next_block;
	int remaining;

	block = allocated_blocks[PU_CACHE];

	if (block == NULL) {
		// Cache is already empty.
		return false;
	}

	//
	// Search to the end of the PU_CACHE list.  The blocks at the end
	// of the list are the ones that have been free for longer and
	// are more likely to be unneeded now.
	//
	while (block->next != NULL) {
		block = block->next;
	}

	//
	// Search backwards through the list freeing blocks until we have
	// freed the amount of memory required.
	//
	remaining = size;

	while (remaining > 0) {
		if (block == NULL) {
			// No blocks left to free; we've done our best.
			break;
		}

		next_block = block->prev;

		Z_RemoveBlock(block);

		remaining -= block->size;

		if (block->user) {
			*block->user = NULL;
		}

		free(block);

		block = next_block;
	}

	return true;
}

//
// Z_Malloc
// You can pass a NULL user if the tag is < PU_PURGELEVEL.
//

void* (Z_Malloc)(int size, int tag, void* user, const char* file, int line) {
	memblock_t* newblock;
	unsigned char* data;
	void* result;

	if (tag < 0 || tag >= PU_MAX) {
		I_Error("Z_Malloc: tag out of range: %i (%s:%d)", tag, file, line);
	}

	if (user == NULL && tag >= PU_PURGELEVEL) {
		I_Error("Z_Malloc: an owner is required for purgable blocks (%s:%d)", file, line);
	}

	// Malloc a block of the required size

	newblock = NULL;

#ifdef DOOM64_AMIGA
	newblock = Amiga_ZCacheGet(size);
	if (newblock == NULL && !(newblock = (memblock_t*)malloc(sizeof(memblock_t) + size))) {
		if (Amiga_ZCacheFlush()) {
			newblock = (memblock_t*)malloc(sizeof(memblock_t) + size);
		}
	}
	if (newblock == NULL)
#endif
	if (!(newblock = (memblock_t*)malloc(sizeof(memblock_t) + size))) {
		if (Z_ClearCache(sizeof(memblock_t) + size)) {
			newblock = (memblock_t*)malloc(sizeof(memblock_t) + size);
		}
	}

	if (!newblock) {
		I_Error("Z_Malloc: failed on allocation of %u bytes (%s:%d)", size, file, line);
	}

	// Hook into the linked list for this tag type

	newblock->tag = tag;
	newblock->id = ZONEID;
	newblock->user = user;
	newblock->size = size;

	Z_InsertBlock(newblock);

	data = (unsigned char*)newblock;
	result = data + sizeof(memblock_t);

	if (user != NULL) {
		*newblock->user = result;
	}

#ifdef ZONEFILE
	Z_LogPrintf("* %p = Z_Malloc(size=%lu, tag=%d, user=%p, source=%s:%d)\n",
		result, size, tag, user, file, line);
#endif

	return result;
}

//
// Z_Realloc
//

void* (Z_Realloc)(void* ptr, int size, int tag, void* user, const char* file, int line) {
	memblock_t* block;
	memblock_t* newblock;
	unsigned char* data;
	void* result;

	if (!ptr) {
		return (Z_Malloc)(size, tag, user, file, line);
	}

	if (size == 0) {
		(Z_Free)(ptr, file, line);
		return NULL;
	}

	if (tag < 0 || tag >= PU_MAX) {
		I_Error("Z_Realloc: tag out of range: %i (%s:%d)", tag, file, line);
	}

	if (user == NULL && tag >= PU_PURGELEVEL) {
		I_Error("Z_Realloc: an owner is required for purgable blocks (%s:%d)", file, line);
	}

	block = (memblock_t*)((byte*)ptr - sizeof(memblock_t));

	newblock = NULL;

	if (block->id != ZONEID) {
		I_Error("Z_Realloc: Reallocated a pointer without ZONEID (%s:%d)", file, line);
	}

	Z_RemoveBlock(block);

	block->next = NULL;
	block->prev = NULL;

	if (block->user) {
		*block->user = NULL;
	}

	if (!(newblock = (memblock_t*)realloc(block, sizeof(memblock_t) + size))) {
		if (Z_ClearCache(sizeof(memblock_t) + size)) {
			newblock = (memblock_t*)realloc(block, sizeof(memblock_t) + size);
		}
	}

	if (!newblock) {
		I_Error("Z_Realloc: failed on allocation of %u bytes (%s:%d)", size, file, line);
	}

	newblock->tag = tag;
	newblock->id = ZONEID;
	newblock->user = user;
	newblock->size = size;

	Z_InsertBlock(newblock);

	data = (unsigned char*)newblock;
	result = data + sizeof(memblock_t);

	if (user != NULL) {
		*newblock->user = result;
	}

#ifdef ZONEFILE
	Z_LogPrintf("* %p = Z_Realloc(ptr=%p, n=%lu, tag=%d, user=%p, source=%s:%d)\n",
		result, ptr, size, tag, user, file, line);
#endif

	return result;
}

//
// Z_FreeTags
//

void (Z_FreeTags)(int lowtag, int hightag, const char* file, int line) {
	int i;

	for (i = lowtag; i <= hightag; ++i) {
		memblock_t* block;
		memblock_t* next;

		// Free all in this chain

		for (block = allocated_blocks[i]; block != NULL;) {
			next = block->next;

			if (block->id != ZONEID) {
				I_Error("Z_FreeTags: Changed a tag without ZONEID (%s:%d)", file, line);
			}

			// Free this block

			if (block->user != NULL) {
				*block->user = NULL;
			}

#ifdef DOOM64_AMIGA
			if (i != PU_AUTO || !Amiga_ZCachePut(block))
#endif
			free(block);

			// Jump to the next in the chain

			block = next;
		}

		// This chain is empty now
		allocated_blocks[i] = NULL;
	}

#ifdef ZONEFILE
	Z_LogPrintf("* Z_FreeTags(lowtag=%d, hightag=%d, file=%s:%d)\n",
		lowtag, hightag, file, line);
#endif
}

//
// Z_Calloc
//

void* (Z_Calloc)(int n1, int tag, void* user, const char* file, int line) {
#ifdef ZONEFILE
	Z_LogPrintf("* Z_Calloc(file=%s:%d)\n", file, line);
#endif
	return dmemset((Z_Malloc)(n1, tag, user, file, line), 0, n1);
}

//
// Z_Strdup
//

char* (Z_Strdup)(const char* s, int tag, void* user, const char* file, int line) {
#ifdef ZONEFILE
	Z_LogPrintf("* Z_Strdup(file=%s:%d)\n", file, line);
#endif
	return dstrcpy((Z_Malloc)(dstrlen(s) + 1, tag, user, file, line), s);
}

int Z_PointerValidation(void* ptr) {
	if (ptr == NULL) {
		return 0;
	}
	memblock_t* block = (memblock_t*)((byte*)ptr - sizeof(memblock_t));
	if (block->id != ZONEID) {
		return 0;
	}
	return 1;
}

//
// Z_Touch
//

void (Z_Touch)(void* ptr, const char* file, int line) {
	memblock_t* block;

	block = (memblock_t*)((byte*)ptr - sizeof(memblock_t));

	if (block->id != ZONEID) {
		fprintf(stderr, "Z_Touch: Invalid ZONEID! Expected %d, got %d. (ptr=%p, file=%s, line=%d)\n",
			ZONEID, block->id, ptr, file, line);
		I_Error("Z_Touch: touched a pointer without ZONEID (%s:%d)", file, line);
	}

#ifdef ZONEFILE
	Z_LogPrintf("* Z_Touch(ptr=%p, file=%s:%d)\n", ptr, file, line);
#endif
}

//
// Z_FreeAlloca
//

void (Z_FreeAlloca)(const char* file, int line) {
#ifdef ZONEFILE
	Z_LogPrintf("* Z_FreeAlloca(file=%s:%d)\n", file, line);
#endif
	(Z_FreeTags)(PU_AUTO, PU_AUTO, file, line);
}

//
// Z_Alloca
//

void* (Z_Alloca)(int n, const char* file, int line) {
#ifdef ZONEFILE
	Z_LogPrintf("* Z_Alloca(file=%s:%d)\n", file, line);
#endif
	return n == 0 ? NULL : (Z_Calloc)(n, PU_AUTO, NULL, file, line);
}

//
// Z_CheckHeap
//

void (Z_CheckHeap)(const char* file, int line) {
	memblock_t* block;
	memblock_t* prev;
	int i;

	//
	// Check all chains
	//
	for (i = 0; i < PU_MAX; ++i) {
		prev = NULL;

		for (block = allocated_blocks[i]; block != NULL; block = block->next) {
			if (block->id != ZONEID) {
				I_Error("Z_CheckHeap: Block without a ZONEID! (%s:%d)", file, line);
			}

			if (block->prev != prev) {
				I_Error("Z_CheckHeap: Doubly-linked list corrupted! (%s:%d)", file, line);
			}

			prev = block;
		}
	}

#ifdef ZONEFILE
	Z_LogPrintf("* Z_CheckHeap(file=%s:%d)\n", file, line);
#endif
}

//
// Z_CheckTag
//

int (Z_CheckTag)(void* ptr, const char* file, int line) {
	memblock_t* block;

	block = (memblock_t*)((byte*)ptr - sizeof(memblock_t));

#ifdef DOOM64_AMIGA
	/* Upstream walks every block of the zone here (Z_CheckHeap), and
	 * W_CacheLumpNum calls this for each lump it finds cached -- sprites in
	 * play: 3.8% of MAP33's time on the A4000D (MEASURED 2026-11-14, the
	 * intro the user found "very slow"). The walk only stops the program on
	 * a corrupt zone; this block's own id is still checked below.
	 * Doom64Tune=J: upstream's walk. */
	{
		static int walk = -1;

		if (walk < 0) {
			walk = Amiga_Tune('J');
		}
		if (walk) {
			(Z_CheckHeap)(file, line);
		}
	}
#else
	(Z_CheckHeap)(file, line);
#endif

	if (block->id != ZONEID) {
		I_Error("Z_CheckTag: block doesn't have ZONEID (%s:%d)", file, line);
	}

	return block->tag;
}

//
// Z_ChangeTag
//

void (Z_ChangeTag)(void* ptr, int tag, const char* file, int line) {
	memblock_t* block;

	block = (memblock_t*)((byte*)ptr - sizeof(memblock_t));

	if (block->id != ZONEID)
		I_Error("Z_ChangeTag: block without a ZONEID! (%s:%d)",
			file, line);

	if (tag >= PU_PURGELEVEL && block->user == NULL) {
		I_Error("Z_ChangeTag: an owner is required for purgable blocks (%s:%d)", file, line);
	}

	//
	// Remove the block from its current list, and rehook it into
	// its new list.
	//
	Z_RemoveBlock(block);
	block->tag = tag;
	Z_InsertBlock(block);

#ifdef ZONEFILE
	Z_LogPrintf("* Z_ChangeTag(ptr=%p, tag=%d, file=%s:%d)\n",
		ptr, tag, file, line);
#endif
}

//
// Z_TagUsage
//

int Z_TagUsage(int tag) {
	int bytes = 0;
	memblock_t* block;

	if (tag < 0 || tag >= PU_MAX) {
		I_Error("Z_TagUsage: tag out of range: %i", tag);
	}

	for (block = allocated_blocks[tag]; block != NULL; block = block->next) {
		bytes += block->size;
	}

	return bytes;
}

//
// Z_FreeMemory
//

int Z_FreeMemory(void) {
	int bytes = 0;
	int i;
	memblock_t* block;

	for (i = 0; i < PU_MAX; i++) {
		for (block = allocated_blocks[i]; block != NULL; block = block->next) {
			bytes += block->size;
		}
	}

	return bytes;
}
