/*
 * libgcc64.c -- Doom 64 for AmigaOS: the 64-bit integer helpers GCC calls
 * under -m68060, which this toolchain's libgcc lacks.
 *
 * The 68060 has no 32x32->64 MULS.L/MULU.L and no 64/32 DIVS.L/DIVU.L in
 * hardware (68060.library emulates them through a trap), so GCC builds
 * 64-bit products and quotients from library calls: __muldi3, __divdi3,
 * __udivdi3, __moddi3, __umoddi3. The engine's hot fixed-point paths do not
 * come here (src/engine/m_fixed.c has exact 32-bit versions under
 * DOOM64_AMIGA); these serve the few cold uses (timer arithmetic).
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

typedef unsigned long long u64;
typedef long long s64;
typedef unsigned long u32;

/* 32x32 -> 64 from four 16x16 products (mulu.w-sized, all in hardware) */
static u64 MulU32(u32 a, u32 b)
{
	u32 al = a & 0xffff, ah = a >> 16, bl = b & 0xffff, bh = b >> 16;
	u32 lo = al * bl, m1 = ah * bl, m2 = al * bh, hi = ah * bh;
	u32 mid = m1 + m2;
	u32 midc = (mid < m1) ? 0x10000UL : 0;
	u32 plo = lo + (mid << 16);
	u32 phi = hi + (mid >> 16) + midc + ((plo < lo) ? 1 : 0);

	return ((u64) phi << 32) | plo;
}

u64 __muldi3(u64 a, u64 b)
{
	u32 alo = (u32) a, ahi = (u32) (a >> 32), blo = (u32) b, bhi = (u32) (b >> 32);
	u64 p = MulU32(alo, blo);

	return p + ((u64) (ahi * blo + alo * bhi) << 32);
}

/* restoring division, one quotient bit per step, on 32-bit halves (no
 * variable 64-bit shift: that would be another libgcc call) */
static u64 DivModU64(u64 n, u64 d, u64 *rem)
{
	u32 nh = (u32) (n >> 32), nl = (u32) n;
	u32 dh = (u32) (d >> 32), dl = (u32) d;
	u32 rh = 0, rl = 0, qh = 0, ql = 0;
	int i;

	if (dh == 0 && dl == 0) {
		if (rem)
			*rem = 0;
		return 0;
	}
	if (nh == 0 && dh == 0) {
		/* both fit 32 bits: the hardware's 32/32 DIVU.L */
		if (rem)
			*rem = nl % dl;
		return nl / dl;
	}
	for (i = 0; i < 64; i++) {
		rh = (rh << 1) | (rl >> 31);
		rl = (rl << 1) | (nh >> 31);
		nh = (nh << 1) | (nl >> 31);
		nl <<= 1;
		qh = (qh << 1) | (ql >> 31);
		ql <<= 1;
		if (rh > dh || (rh == dh && rl >= dl)) {
			u32 borrow = (rl < dl) ? 1 : 0;
			rl -= dl;
			rh -= dh + borrow;
			ql |= 1;
		}
	}
	if (rem)
		*rem = ((u64) rh << 32) | rl;
	return ((u64) qh << 32) | ql;
}

u64 __udivdi3(u64 n, u64 d)
{
	return DivModU64(n, d, 0);
}

u64 __umoddi3(u64 n, u64 d)
{
	u64 r;

	DivModU64(n, d, &r);
	return r;
}

s64 __divdi3(s64 n, s64 d)
{
	int neg = 0;
	u64 q;

	if (n < 0) {
		n = -n;
		neg ^= 1;
	}
	if (d < 0) {
		d = -d;
		neg ^= 1;
	}
	q = DivModU64((u64) n, (u64) d, 0);
	return neg ? -(s64) q : (s64) q;
}

s64 __moddi3(s64 n, s64 d)
{
	int neg = 0;
	u64 r;

	if (n < 0) {
		n = -n;
		neg = 1;
	}
	if (d < 0)
		d = -d;
	DivModU64((u64) n, (u64) d, &r);
	return neg ? -(s64) r : (s64) r;
}
