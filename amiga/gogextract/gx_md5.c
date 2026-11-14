/*
 * gx_md5.c -- GOGExtract: MD5 (RFC 1321), written for this helper.
 *
 * 32-bit words assembled from bytes: the same code on any byte order.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include "gx_md5.h"

#include <string.h>

/* the four rounds' functions (F2 is G, F4 is I of the RFC), and one step:
 * the 64 steps written out, each with its message word, its constant
 * floor(abs(sin(i + 1)) * 2^32) and its rotation -- a loop that picks
 * them per step took about 30 instructions a step on the 68k, these 8 */
#define F1(x, y, z) ((z) ^ ((x) & ((y) ^ (z))))
#define F2(x, y, z) F1(z, x, y)
#define F3(x, y, z) ((x) ^ (y) ^ (z))
#define F4(x, y, z) ((y) ^ ((x) | ~(z)))
#define STEP(f, a, b, c, d, xk, t, s) \
	do { \
		(a) += f((b), (c), (d)) + (xk) + (gx_u32) (t); \
		(a) = ((a) << (s)) | ((a) >> (32 - (s))); \
		(a) += (b); \
	} while (0)

static void Md5Block(gx_u32 h[4], const unsigned char *p)
{
	gx_u32 x[16], a, b, c, d;
	unsigned i;

	for (i = 0; i < 16; i++, p += 4)
		x[i] = (gx_u32) p[0] | ((gx_u32) p[1] << 8) | ((gx_u32) p[2] << 16) | ((gx_u32) p[3] << 24);
	a = h[0];
	b = h[1];
	c = h[2];
	d = h[3];
	STEP(F1, a, b, c, d, x[0], 0xd76aa478UL, 7);
	STEP(F1, d, a, b, c, x[1], 0xe8c7b756UL, 12);
	STEP(F1, c, d, a, b, x[2], 0x242070dbUL, 17);
	STEP(F1, b, c, d, a, x[3], 0xc1bdceeeUL, 22);
	STEP(F1, a, b, c, d, x[4], 0xf57c0fafUL, 7);
	STEP(F1, d, a, b, c, x[5], 0x4787c62aUL, 12);
	STEP(F1, c, d, a, b, x[6], 0xa8304613UL, 17);
	STEP(F1, b, c, d, a, x[7], 0xfd469501UL, 22);
	STEP(F1, a, b, c, d, x[8], 0x698098d8UL, 7);
	STEP(F1, d, a, b, c, x[9], 0x8b44f7afUL, 12);
	STEP(F1, c, d, a, b, x[10], 0xffff5bb1UL, 17);
	STEP(F1, b, c, d, a, x[11], 0x895cd7beUL, 22);
	STEP(F1, a, b, c, d, x[12], 0x6b901122UL, 7);
	STEP(F1, d, a, b, c, x[13], 0xfd987193UL, 12);
	STEP(F1, c, d, a, b, x[14], 0xa679438eUL, 17);
	STEP(F1, b, c, d, a, x[15], 0x49b40821UL, 22);
	STEP(F2, a, b, c, d, x[1], 0xf61e2562UL, 5);
	STEP(F2, d, a, b, c, x[6], 0xc040b340UL, 9);
	STEP(F2, c, d, a, b, x[11], 0x265e5a51UL, 14);
	STEP(F2, b, c, d, a, x[0], 0xe9b6c7aaUL, 20);
	STEP(F2, a, b, c, d, x[5], 0xd62f105dUL, 5);
	STEP(F2, d, a, b, c, x[10], 0x02441453UL, 9);
	STEP(F2, c, d, a, b, x[15], 0xd8a1e681UL, 14);
	STEP(F2, b, c, d, a, x[4], 0xe7d3fbc8UL, 20);
	STEP(F2, a, b, c, d, x[9], 0x21e1cde6UL, 5);
	STEP(F2, d, a, b, c, x[14], 0xc33707d6UL, 9);
	STEP(F2, c, d, a, b, x[3], 0xf4d50d87UL, 14);
	STEP(F2, b, c, d, a, x[8], 0x455a14edUL, 20);
	STEP(F2, a, b, c, d, x[13], 0xa9e3e905UL, 5);
	STEP(F2, d, a, b, c, x[2], 0xfcefa3f8UL, 9);
	STEP(F2, c, d, a, b, x[7], 0x676f02d9UL, 14);
	STEP(F2, b, c, d, a, x[12], 0x8d2a4c8aUL, 20);
	STEP(F3, a, b, c, d, x[5], 0xfffa3942UL, 4);
	STEP(F3, d, a, b, c, x[8], 0x8771f681UL, 11);
	STEP(F3, c, d, a, b, x[11], 0x6d9d6122UL, 16);
	STEP(F3, b, c, d, a, x[14], 0xfde5380cUL, 23);
	STEP(F3, a, b, c, d, x[1], 0xa4beea44UL, 4);
	STEP(F3, d, a, b, c, x[4], 0x4bdecfa9UL, 11);
	STEP(F3, c, d, a, b, x[7], 0xf6bb4b60UL, 16);
	STEP(F3, b, c, d, a, x[10], 0xbebfbc70UL, 23);
	STEP(F3, a, b, c, d, x[13], 0x289b7ec6UL, 4);
	STEP(F3, d, a, b, c, x[0], 0xeaa127faUL, 11);
	STEP(F3, c, d, a, b, x[3], 0xd4ef3085UL, 16);
	STEP(F3, b, c, d, a, x[6], 0x04881d05UL, 23);
	STEP(F3, a, b, c, d, x[9], 0xd9d4d039UL, 4);
	STEP(F3, d, a, b, c, x[12], 0xe6db99e5UL, 11);
	STEP(F3, c, d, a, b, x[15], 0x1fa27cf8UL, 16);
	STEP(F3, b, c, d, a, x[2], 0xc4ac5665UL, 23);
	STEP(F4, a, b, c, d, x[0], 0xf4292244UL, 6);
	STEP(F4, d, a, b, c, x[7], 0x432aff97UL, 10);
	STEP(F4, c, d, a, b, x[14], 0xab9423a7UL, 15);
	STEP(F4, b, c, d, a, x[5], 0xfc93a039UL, 21);
	STEP(F4, a, b, c, d, x[12], 0x655b59c3UL, 6);
	STEP(F4, d, a, b, c, x[3], 0x8f0ccc92UL, 10);
	STEP(F4, c, d, a, b, x[10], 0xffeff47dUL, 15);
	STEP(F4, b, c, d, a, x[1], 0x85845dd1UL, 21);
	STEP(F4, a, b, c, d, x[8], 0x6fa87e4fUL, 6);
	STEP(F4, d, a, b, c, x[15], 0xfe2ce6e0UL, 10);
	STEP(F4, c, d, a, b, x[6], 0xa3014314UL, 15);
	STEP(F4, b, c, d, a, x[13], 0x4e0811a1UL, 21);
	STEP(F4, a, b, c, d, x[4], 0xf7537e82UL, 6);
	STEP(F4, d, a, b, c, x[11], 0xbd3af235UL, 10);
	STEP(F4, c, d, a, b, x[2], 0x2ad7d2bbUL, 15);
	STEP(F4, b, c, d, a, x[9], 0xeb86d391UL, 21);
	h[0] += a;
	h[1] += b;
	h[2] += c;
	h[3] += d;
}

void gx_md5_init(struct gx_md5 *s)
{
	s->h[0] = 0x67452301UL;
	s->h[1] = 0xefcdab89UL;
	s->h[2] = 0x98badcfeUL;
	s->h[3] = 0x10325476UL;
	s->count_lo = 0;
	s->count_hi = 0;
	s->fill = 0;
}

void gx_md5_update(struct gx_md5 *s, const unsigned char *data, gx_u32 len)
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
		Md5Block(s->h, s->block);
		s->fill = 0;
	}
	while (len >= 64) {
		Md5Block(s->h, data);
		data += 64;
		len -= 64;
	}
	if (len > 0) {
		memcpy(s->block, data, len);
		s->fill = (unsigned) len;
	}
}

void gx_md5_final(struct gx_md5 *s, unsigned char digest[16])
{
	unsigned char tail[8];
	gx_u32 bits_hi, bits_lo;
	int i;

	/* the length in bits, little-endian */
	bits_hi = (s->count_hi << 3) | (s->count_lo >> 29);
	bits_lo = s->count_lo << 3;
	for (i = 0; i < 4; i++) {
		tail[i] = (unsigned char) (bits_lo >> (8 * i));
		tail[4 + i] = (unsigned char) (bits_hi >> (8 * i));
	}
	gx_md5_update(s, (const unsigned char *) "\x80", 1);
	while (s->fill != 56)
		gx_md5_update(s, (const unsigned char *) "", 1);
	gx_md5_update(s, tail, 8);
	for (i = 0; i < 16; i++)
		digest[i] = (unsigned char) (s->h[i / 4] >> (8 * (i % 4)));
}
