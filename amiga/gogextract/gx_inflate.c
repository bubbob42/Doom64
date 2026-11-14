/*
 * gx_inflate.c -- GOGExtract: a streaming zlib decoder, written for this
 * helper from RFC 1950 (zlib) and RFC 1951 (deflate).
 *
 * Huffman codes are decoded through a 512-entry table for codes of up to 9
 * bits (almost all of them) and, for the longer ones, by walking the
 * canonical code lengths bit by bit. The output goes through a 32 KB
 * window -- the furthest a match reaches back -- that is handed on each
 * time it is full.
 *
 * The bit buffer never reads more than 3 bytes past the last Huffman code,
 * so it stays inside the zlib stream (the Adler-32 that ends it is 4
 * bytes), and the bytes it read ahead are taken back from it for the
 * Adler-32.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include "gx_inflate.h"
#include "gx_inno.h"

#include <string.h>

#define WSIZE 32768U
#define FAST  9

struct huff {
	unsigned short fast[1 << FAST];	/* (length << 9) | symbol; 0: a longer code */
	unsigned short count[16];	/* codes of each length */
	unsigned short symbol[288];	/* symbols in code order */
};

struct gx_inflate {
	struct gx_inbuf *in;
	gx_outfunc out;
	void *ctx;
	gx_u32 bits;			/* bit buffer, the next bit lowest */
	unsigned nbits;
	gx_u32 total;			/* bytes written */
	gx_u32 adler_a, adler_b;
	unsigned wpos;
	int err;
	struct huff lit, dist, fixed_lit, fixed_dist;
	int fixed_ready;
	unsigned char win[WSIZE];
};

static const unsigned short len_base[29] = {
	3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
};
static const unsigned char len_extra[29] = {
	0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
};
static const unsigned short dist_base[30] = {
	1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073,
	4097, 6145, 8193, 12289, 16385, 24577
};
static const unsigned char dist_extra[30] = {
	0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
};
static const unsigned char cl_order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };

struct gx_inflate *gx_inflate_new(void)
{
	struct gx_inflate *z = gx_alloc(sizeof(struct gx_inflate));

	if (z != NULL)
		z->fixed_ready = 0;
	return z;
}

void gx_inflate_free(struct gx_inflate *z)
{
	if (z != NULL)
		gx_free(z);
}

/* at least n bits (n <= 25) in the buffer; 0, or an error */
static int Need(struct gx_inflate *z, unsigned n)
{
	struct gx_inbuf *in = z->in;
	int err;

	while (z->nbits < n) {
		if (in->next == in->end && (err = in->refill(in)) != 0)
			return err;
		z->bits |= (gx_u32) *in->next++ << z->nbits;
		z->nbits += 8;
	}
	return 0;
}

#define NEED(z, n) \
	do { \
		if ((z)->nbits < (n) && (z->err = Need((z), (n))) != 0) \
			return -1; \
	} while (0)

#define DROP(z, n) ((z)->bits >>= (n), (z)->nbits -= (n))

/* the window's bytes so far to the output, through the Adler-32 */
static int Flush(struct gx_inflate *z)
{
	gx_u32 a = z->adler_a, b = z->adler_b, n = z->wpos, k;
	const unsigned char *p = z->win;

	while (n > 0) {
		k = n < 5552 ? n : 5552;
		n -= k;
		while (k >= 8) {
			a += p[0]; b += a;
			a += p[1]; b += a;
			a += p[2]; b += a;
			a += p[3]; b += a;
			a += p[4]; b += a;
			a += p[5]; b += a;
			a += p[6]; b += a;
			a += p[7]; b += a;
			p += 8;
			k -= 8;
		}
		while (k--) {
			a += *p++;
			b += a;
		}
		a %= 65521UL;
		b %= 65521UL;
	}
	z->adler_a = a;
	z->adler_b = b;
	n = z->wpos;
	z->wpos = 0;
	return n > 0 ? z->out(z->ctx, z->win, n) : 0;
}

/* a code table from code lengths; 0, or -1 for an over-full code */
static int Build(struct huff *h, const unsigned char *lengths, unsigned n)
{
	unsigned short offs[16], next[16];
	unsigned sym, len, code, k, r, i;
	int left;

	memset(h->count, 0, sizeof(h->count));
	for (sym = 0; sym < n; sym++)
		h->count[lengths[sym]]++;
	h->count[0] = 0;
	left = 1;
	for (len = 1; len < 16; len++) {
		left <<= 1;
		left -= h->count[len];
		if (left < 0)
			return -1;
	}
	offs[1] = 0;
	for (len = 1; len < 15; len++)
		offs[len + 1] = (unsigned short) (offs[len] + h->count[len]);
	for (sym = 0; sym < n; sym++)
		if (lengths[sym] != 0)
			h->symbol[offs[lengths[sym]]++] = (unsigned short) sym;
	/* the canonical codes, bit-reversed into the fast table (deflate
	 * sends a code's highest bit first) */
	code = 0;
	next[0] = 0;
	for (len = 1; len < 16; len++) {
		code = (code + h->count[len - 1]) << 1;
		next[len] = (unsigned short) code;
	}
	memset(h->fast, 0, sizeof(h->fast));
	for (sym = 0; sym < n; sym++) {
		len = lengths[sym];
		if (len == 0)
			continue;
		code = next[len]++;
		if (len > FAST)
			continue;
		r = 0;
		for (i = 0; i < len; i++)
			r |= ((code >> i) & 1) << (len - 1 - i);
		for (k = r; k < (1U << FAST); k += 1U << len)
			h->fast[k] = (unsigned short) ((len << 9) | sym);
	}
	return 0;
}

/* the next symbol; -1 on an error (z->err set) or an unused code */
static int Decode(struct gx_inflate *z, const struct huff *h)
{
	unsigned e, len;
	int code, first, index, count;
	gx_u32 b;

	NEED(z, FAST);
	e = h->fast[z->bits & ((1U << FAST) - 1)];
	if (e != 0) {
		DROP(z, e >> 9);
		return (int) (e & 511);
	}
	NEED(z, 15);
	b = z->bits;
	code = first = index = 0;
	for (len = 1; len < 16; len++) {
		code |= (int) (b & 1);
		b >>= 1;
		count = h->count[len];
		if (code - count < first) {
			DROP(z, len);
			return h->symbol[index + (code - first)];
		}
		index += count;
		first += count;
		first <<= 1;
		code <<= 1;
	}
	z->err = GX_E_DAMAGED;
	return -1;
}

/* n bits as a number; -1 on an error */
static long Bits(struct gx_inflate *z, unsigned n)
{
	long v;

	NEED(z, n);
	v = (long) (z->bits & ((1UL << n) - 1));
	DROP(z, n);
	return v;
}

/* a block's codes up to its end code */
static int Codes(struct gx_inflate *z, const struct huff *lit, const struct huff *dist)
{
	unsigned e;
	int sym, err;
	long len, d, x;

	for (;;) {
		/* Decode()'s table step here, without the call: most symbols
		 * are literals and lengths, almost all of them 9 bits or less */
		if (z->nbits < FAST && (z->err = Need(z, FAST)) != 0)
			return z->err;
		e = lit->fast[z->bits & ((1U << FAST) - 1)];
		if (e != 0) {
			DROP(z, e >> 9);
			sym = (int) (e & 511);
		} else {
			sym = Decode(z, lit);
			if (sym < 0)
				return z->err;
		}
		if (sym < 256) {
			z->win[z->wpos++] = (unsigned char) sym;
			z->total++;
			if (z->wpos == WSIZE && (err = Flush(z)) != 0)
				return err;
			continue;
		}
		if (sym == 256)
			return 0;
		sym -= 257;
		if (sym >= 29)
			return GX_E_DAMAGED;
		x = Bits(z, len_extra[sym]);
		if (x < 0)
			return z->err;
		len = len_base[sym] + x;
		sym = Decode(z, dist);
		if (sym < 0)
			return z->err;
		if (sym >= 30)
			return GX_E_DAMAGED;
		x = Bits(z, dist_extra[sym]);
		if (x < 0)
			return z->err;
		d = dist_base[sym] + x;
		if ((gx_u32) d > z->total)
			return GX_E_DAMAGED;
		z->total += (gx_u32) len;
		while (len-- > 0) {
			z->win[z->wpos] = z->win[(z->wpos - (unsigned) d) & (WSIZE - 1)];
			if (++z->wpos == WSIZE && (err = Flush(z)) != 0)
				return err;
		}
	}
}

static int Stored(struct gx_inflate *z)
{
	struct gx_inbuf *in = z->in;
	long len, nlen;
	int err;

	DROP(z, z->nbits & 7);
	if ((len = Bits(z, 16)) < 0 || (nlen = Bits(z, 16)) < 0)
		return z->err;
	if ((len ^ 0xffff) != nlen)
		return GX_E_DAMAGED;
	/* the bit buffer is empty now: the bytes come straight from the input,
	 * as many at a time as the input and the window allow */
	while (len > 0) {
		gx_u32 n;

		if (in->next == in->end && (err = in->refill(in)) != 0)
			return err;
		n = (gx_u32) (in->end - in->next);
		if (n > (gx_u32) len)
			n = (gx_u32) len;
		if (n > WSIZE - z->wpos)
			n = WSIZE - z->wpos;
		memcpy(z->win + z->wpos, in->next, n);
		in->next += n;
		z->wpos += (unsigned) n;
		z->total += n;
		len -= (long) n;
		if (z->wpos == WSIZE && (err = Flush(z)) != 0)
			return err;
	}
	return 0;
}

static int Dynamic(struct gx_inflate *z)
{
	unsigned char lengths[288 + 32];
	struct huff *cl = &z->dist;	/* free until the distance codes are built */
	long hlit, hdist, hclen, v;
	unsigned i, n, prev;
	int sym;

	if ((hlit = Bits(z, 5)) < 0 || (hdist = Bits(z, 5)) < 0 || (hclen = Bits(z, 4)) < 0)
		return z->err;
	hlit += 257;
	hdist += 1;
	hclen += 4;
	if (hlit > 286 || hdist > 30)
		return GX_E_DAMAGED;
	memset(lengths, 0, 19);
	for (i = 0; i < (unsigned) hclen; i++) {
		if ((v = Bits(z, 3)) < 0)
			return z->err;
		lengths[cl_order[i]] = (unsigned char) v;
	}
	if (Build(cl, lengths, 19) != 0)
		return GX_E_DAMAGED;
	n = (unsigned) (hlit + hdist);
	for (i = 0; i < n;) {
		sym = Decode(z, cl);
		if (sym < 0)
			return z->err;
		if (sym < 16) {
			lengths[i++] = (unsigned char) sym;
			continue;
		}
		prev = 0;
		if (sym == 16) {
			if (i == 0)
				return GX_E_DAMAGED;
			prev = lengths[i - 1];
			v = Bits(z, 2);
			if (v >= 0)
				v += 3;
		} else if (sym == 17) {
			v = Bits(z, 3);
			if (v >= 0)
				v += 3;
		} else {
			v = Bits(z, 7);
			if (v >= 0)
				v += 11;
		}
		if (v < 0)
			return z->err;
		if (i + (unsigned) v > n)
			return GX_E_DAMAGED;
		while (v-- > 0)
			lengths[i++] = (unsigned char) prev;
	}
	if (lengths[256] == 0)
		return GX_E_DAMAGED;
	if (Build(&z->lit, lengths, (unsigned) hlit) != 0 || Build(&z->dist, lengths + hlit, (unsigned) hdist) != 0)
		return GX_E_DAMAGED;
	return Codes(z, &z->lit, &z->dist);
}

static void FixedTables(struct gx_inflate *z)
{
	unsigned char lengths[288];
	unsigned i;

	for (i = 0; i < 144; i++)
		lengths[i] = 8;
	for (; i < 256; i++)
		lengths[i] = 9;
	for (; i < 280; i++)
		lengths[i] = 7;
	for (; i < 288; i++)
		lengths[i] = 8;
	Build(&z->fixed_lit, lengths, 288);
	for (i = 0; i < 30; i++)
		lengths[i] = 5;
	Build(&z->fixed_dist, lengths, 30);
	z->fixed_ready = 1;
}

int gx_inflate(struct gx_inflate *z, struct gx_inbuf *in, gx_outfunc out, void *ctx, gx_u32 *size)
{
	long cmf, flg, final, type, v;
	gx_u32 adler;
	int i, err;

	z->in = in;
	z->out = out;
	z->ctx = ctx;
	z->bits = 0;
	z->nbits = 0;
	z->total = 0;
	z->adler_a = 1;
	z->adler_b = 0;
	z->wpos = 0;
	z->err = 0;
	*size = 0;
	if (!z->fixed_ready)
		FixedTables(z);

	/* the zlib header: deflate, a window of up to 32 KB, no dictionary */
	if ((cmf = Bits(z, 8)) < 0 || (flg = Bits(z, 8)) < 0)
		return z->err;
	if ((cmf & 15) != 8 || (cmf >> 4) > 7 || ((cmf << 8) | flg) % 31 != 0 || (flg & 0x20))
		return GX_E_DAMAGED;
	do {
		if ((final = Bits(z, 1)) < 0 || (type = Bits(z, 2)) < 0)
			return z->err;
		if (type == 0)
			err = Stored(z);
		else if (type == 1)
			err = Codes(z, &z->fixed_lit, &z->fixed_dist);
		else if (type == 2)
			err = Dynamic(z);
		else
			err = GX_E_DAMAGED;
		if (err != 0)
			return err;
	} while (!final);
	if ((err = Flush(z)) != 0)
		return err;

	/* the Adler-32, big-endian, after the last whole byte */
	DROP(z, z->nbits & 7);
	adler = 0;
	for (i = 0; i < 4; i++) {
		if ((v = Bits(z, 8)) < 0)
			return z->err;
		adler = (adler << 8) | (gx_u32) v;
	}
	if (adler != ((z->adler_b << 16) | z->adler_a))
		return GX_E_DAMAGED;
	*size = z->total;
	return GX_OK;
}
