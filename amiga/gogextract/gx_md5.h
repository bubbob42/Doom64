/*
 * gx_md5.h -- GOGExtract: MD5, to check a whole file against the checksum
 * a GOG Galaxy installer names for it (its parts each have a SHA-1).
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */
#ifndef GX_MD5_H
#define GX_MD5_H

#include "gx_sys.h"

struct gx_md5 {
	gx_u32 h[4];
	gx_u32 count_lo, count_hi;	/* bytes hashed */
	unsigned char block[64];
	unsigned fill;			/* bytes in block */
};

void gx_md5_init(struct gx_md5 *s);
void gx_md5_update(struct gx_md5 *s, const unsigned char *data, gx_u32 len);
void gx_md5_final(struct gx_md5 *s, unsigned char digest[16]);

#endif
