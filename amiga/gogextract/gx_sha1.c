/*
 * gx_sha1.c -- GOGExtract: SHA-1 (FIPS 180-4), written for this helper.
 *
 * Plain C on 32-bit words: the same code on the host (where long is 64 bits)
 * and on the Amiga, big- or little-endian, because every word is assembled
 * from bytes.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include "gx_sha1.h"

#include <string.h>

#define ROL(x, n) (((x) << (n)) | ((x) >> (32 - (n))))

static void Sha1Block(gx_u32 h[5], const unsigned char *p)
{
	gx_u32 w[80];
	gx_u32 a, b, c, d, e, t;
	int i;

	for (i = 0; i < 16; i++, p += 4)
		w[i] = ((gx_u32) p[0] << 24) | ((gx_u32) p[1] << 16) | ((gx_u32) p[2] << 8) | (gx_u32) p[3];
	for (i = 16; i < 80; i++) {
		t = w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16];
		w[i] = ROL(t, 1);
	}
	a = h[0];
	b = h[1];
	c = h[2];
	d = h[3];
	e = h[4];
	for (i = 0; i < 20; i++) {
		t = ROL(a, 5) + ((b & c) | (~b & d)) + e + w[i] + 0x5a827999UL;
		e = d; d = c; c = ROL(b, 30); b = a; a = t;
	}
	for (; i < 40; i++) {
		t = ROL(a, 5) + (b ^ c ^ d) + e + w[i] + 0x6ed9eba1UL;
		e = d; d = c; c = ROL(b, 30); b = a; a = t;
	}
	for (; i < 60; i++) {
		t = ROL(a, 5) + ((b & c) | (b & d) | (c & d)) + e + w[i] + 0x8f1bbcdcUL;
		e = d; d = c; c = ROL(b, 30); b = a; a = t;
	}
	for (; i < 80; i++) {
		t = ROL(a, 5) + (b ^ c ^ d) + e + w[i] + 0xca62c1d6UL;
		e = d; d = c; c = ROL(b, 30); b = a; a = t;
	}
	h[0] += a;
	h[1] += b;
	h[2] += c;
	h[3] += d;
	h[4] += e;
}

void gx_sha1_init(struct gx_sha1 *s)
{
	s->h[0] = 0x67452301UL;
	s->h[1] = 0xefcdab89UL;
	s->h[2] = 0x98badcfeUL;
	s->h[3] = 0x10325476UL;
	s->h[4] = 0xc3d2e1f0UL;
	s->count_lo = 0;
	s->count_hi = 0;
	s->fill = 0;
}

void gx_sha1_update(struct gx_sha1 *s, const unsigned char *data, gx_u32 len)
{
	gx_u32 n;

	s->count_lo += len;
	if (s->count_lo < len)
		s->count_hi++;
	if (s->fill > 0) {
		n = 64 - s->fill;
		if (n > len)
			n = len;
		memcpy(s->block + s->fill, data, n);
		s->fill += (unsigned) n;
		data += n;
		len -= n;
		if (s->fill < 64)
			return;
		Sha1Block(s->h, s->block);
		s->fill = 0;
	}
	while (len >= 64) {
		Sha1Block(s->h, data);
		data += 64;
		len -= 64;
	}
	if (len > 0) {
		memcpy(s->block, data, len);
		s->fill = (unsigned) len;
	}
}

void gx_sha1_final(struct gx_sha1 *s, unsigned char digest[20])
{
	unsigned char tail[8];
	gx_u32 bits_hi, bits_lo;
	int i;

	/* the length in bits, big-endian */
	bits_hi = (s->count_hi << 3) | (s->count_lo >> 29);
	bits_lo = s->count_lo << 3;
	for (i = 0; i < 4; i++) {
		tail[i] = (unsigned char) (bits_hi >> (24 - 8 * i));
		tail[4 + i] = (unsigned char) (bits_lo >> (24 - 8 * i));
	}
	gx_sha1_update(s, (const unsigned char *) "\x80", 1);
	while (s->fill != 56)
		gx_sha1_update(s, (const unsigned char *) "", 1);
	gx_sha1_update(s, tail, 8);
	for (i = 0; i < 20; i++)
		digest[i] = (unsigned char) (s->h[i / 4] >> (24 - 8 * (i % 4)));
}
