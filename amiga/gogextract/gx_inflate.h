/*
 * gx_inflate.h -- GOGExtract: a streaming zlib (RFC 1950/1951) decoder.
 *
 * A GOG Galaxy installer stores each file in parts of up to 8 MB, each part
 * deflated (zlib) before Inno Setup packs it again with LZMA. The decoder
 * pulls its input from a buffer the caller refills and hands its output on
 * in pieces of up to 32 KB, so neither side is ever held whole in memory.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */
#ifndef GX_INFLATE_H
#define GX_INFLATE_H

#include "gx_sys.h"

/* the input: bytes next..end; refill() makes more available there and
 * answers 0, or answers an error code (GX_E_...) */
struct gx_inbuf {
	const unsigned char *next, *end;
	int (*refill)(struct gx_inbuf *in);
};

/* the output: write() takes n bytes and answers 0, or an error code */
typedef int (*gx_outfunc)(void *ctx, const unsigned char *p, gx_u32 n);

struct gx_inflate;

/* the decoder's state (about 36 KB), allocated with gx_alloc */
struct gx_inflate *gx_inflate_new(void);
void gx_inflate_free(struct gx_inflate *z);

/* one zlib stream from in to out, its Adler-32 checked; *size = the bytes
 * written. GX_OK, GX_E_DAMAGED, or the code refill() or out() answered. */
int gx_inflate(struct gx_inflate *z, struct gx_inbuf *in, gx_outfunc out, void *ctx, gx_u32 *size);

#endif
