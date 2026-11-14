/*
 * gx_intern.h -- GOGExtract: what gx_inno.c (the format, gx_scan) and
 * gx_unpack.c (gx_extract) share.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */
#ifndef GX_INTERN_H
#define GX_INTERN_H

#include "gx_inno.h"
#include "lzma/7zTypes.h"

/* the data entry's flags (5.5.0 and later) */
#define DF_INSTRUCTION_FILTER 0x0010
#define DF_ENCRYPTED          0x0040
#define DF_COMPRESSED         0x0080

/* len bytes of the installer at pos (GX_OK, GX_E_READ) */
int gx_read_at(gx_u32 pos, void *buf, long len);

/* the LZMA SDK's allocator: gx_alloc, gx_free */
extern const ISzAlloc gx_sz_alloc;

/* every wanted part in the chunk at chunk_offset, in the chunk's order, as
 * file * GX_PARTS + part; their count, and in *end the end of the last */
int gx_chunk_parts(const struct gx_info *info, gx_u32 chunk_offset, int *list, gx_u32 *end);

#endif
