/*
 * fixed_amiga.h -- Doom 64 for AmigaOS: exact 16.16 multiply and divide
 * without 64-bit hardware instructions.
 *
 * Upstream's FixedMul is ((int64_t)a * b) >> 16 and FixedDiv2 is
 * ((int64_t)a << 16) / b. On a 68060 a 64-bit product or a 64/32 quotient
 * is either an unimplemented instruction (68060.library trap, hundreds of
 * cycles) or, under -m68060, a libgcc call (memory bluewaters-sibling-
 * project). Both functions here give BIT-IDENTICAL results to upstream's
 * for every input pair (test/host/fixed_test.c checks it), so the game's
 * logic -- and the WAD's demos -- stay the same:
 *
 * Amiga_FixedMul: the unsigned 32x32 product from four 16x16 products,
 * corrected to the signed product, then bits 16..47.
 * Amiga_FixedDiv2: |a| / |b| by the hardware's 32/32 DIVU.L, the 16
 * fraction bits by restoring division on the remainder, the sign last;
 * truncation toward zero and the low 32 bits of the quotient, as C's
 * int64 division and the cast give. b == 0 returns INT_MAX instead of a
 * division-by-zero trap (upstream only reaches it through FixedDiv, whose
 * guard already saturates).
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#ifndef DOOM64_AMIGA_FIXED_H
#define DOOM64_AMIGA_FIXED_H

#include <stdint.h>

static inline int32_t Amiga_FixedMul(int32_t a, int32_t b)
{
	uint32_t ua = (uint32_t) a, ub = (uint32_t) b;
	uint32_t al = ua & 0xffffu, ah = ua >> 16, bl = ub & 0xffffu, bh = ub >> 16;
	uint32_t lo = al * bl, m1 = ah * bl, m2 = al * bh, hi = ah * bh;
	uint32_t mid = m1 + m2;
	uint32_t plo = lo + (mid << 16);
	uint32_t phi = hi + (mid >> 16) + ((mid < m1) ? 0x10000u : 0u) + ((plo < lo) ? 1u : 0u);

	if (a < 0)
		phi -= ub;
	if (b < 0)
		phi -= ua;
	return (int32_t) ((phi << 16) | (plo >> 16));
}

/* FixedMul(i, d) for a whole number i in -32768..32767 (an F2INT, as
 * R_PointOnSide multiplies by): with d = dh * 65536 + dl (dl 0..65535),
 * i * d >> 16 = i * dh + (i * dl >> 16) -- the first term a multiple of
 * 65536 before the shift, so the floor splits exactly; |i * dl| < 2^31
 * and |i * dh| <= 2^30, and the true result fits 32 bits (|i * d| <
 * 2^46). Two 32-bit products instead of four 16-bit ones and the sign
 * corrections, bit for bit Amiga_FixedMul's (test/host/fixed_test.c). */
static inline int32_t Amiga_FixedMulInt(int32_t i, int32_t d)
{
	return i * (d >> 16) + ((i * (int32_t) (d & 0xffff)) >> 16);
}

static inline int32_t Amiga_FixedDiv2(int32_t a, int32_t b)
{
	uint32_t n, d, q, r;
	int neg, i;

	if (b == 0)
		return INT32_MAX;
	neg = (a < 0) != (b < 0);
	n = (a < 0) ? 0u - (uint32_t) a : (uint32_t) a;
	d = (b < 0) ? 0u - (uint32_t) b : (uint32_t) b;
	q = n / d;
	r = n - q * d;
	for (i = 0; i < 16; i++) {
		/* r < d <= 2^31, so r << 1 still fits 32 bits */
		r <<= 1;
		q <<= 1;
		if (r >= d) {
			r -= d;
			q |= 1u;
		}
	}
	return neg ? (int32_t) (0u - q) : (int32_t) q;
}

#endif /* DOOM64_AMIGA_FIXED_H */
