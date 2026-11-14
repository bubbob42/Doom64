/*
 * gx_sha1.h -- GOGExtract: SHA-1, to check each unpacked file against the
 * checksum the installer stores for it (Inno Setup 5.3.9 and later).
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */
#ifndef GX_SHA1_H
#define GX_SHA1_H

#include "gx_sys.h"

struct gx_sha1 {
	gx_u32 h[5];
	gx_u32 count_lo, count_hi;	/* bytes hashed */
	unsigned char block[64];
	unsigned fill;			/* bytes in block */
};

void gx_sha1_init(struct gx_sha1 *s);
void gx_sha1_update(struct gx_sha1 *s, const unsigned char *data, gx_u32 len);
void gx_sha1_final(struct gx_sha1 *s, unsigned char digest[20]);

#endif
