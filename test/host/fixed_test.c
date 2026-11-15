/*
 * fixed_test.c -- host test: amiga/include/fixed_amiga.h against upstream's
 * 64-bit formulas, bit for bit.
 *
 *   cc -O2 -Iamiga/include -o build/fixed_test test/host/fixed_test.c && build/fixed_test
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "fixed_amiga.h"

static int32_t RefMul(int32_t a, int32_t b)
{
	return (int32_t) (((int64_t) a * (int64_t) b) >> 16);
}

/* upstream: (((int64_t)a) << 16) / b, written as * 65536 (a left shift of
 * a negative value is undefined in C) */
static int32_t RefDiv2(int32_t a, int32_t b)
{
	return (int32_t) (((int64_t) a * 65536) / b);
}

static uint64_t rng = 0x9E3779B97F4A7C15ull;

static uint32_t Rand32(void)
{
	rng ^= rng << 13;
	rng ^= rng >> 7;
	rng ^= rng << 17;
	return (uint32_t) (rng >> 16);
}

static int32_t Pick(void)
{
	static const int32_t edge[] = {
		0, 1, -1, 2, -2, 0xffff, -0xffff, 0x10000, -0x10000, 0x10001, -0x10001,
		0x7fff, 0x8000, -0x8000, INT32_MAX, INT32_MIN, INT32_MAX - 1, INT32_MIN + 1,
		0x7fff0000, (int32_t) 0x80010000u, 12345678, -12345678
	};
	uint32_t r = Rand32();

	switch (r & 7) {
	case 0:
		return edge[Rand32() % (sizeof(edge) / sizeof(edge[0]))];
	case 1:
		return (int32_t) (Rand32() & 0x1ffff) - 0x10000;   /* small */
	case 2:
		return (int32_t) (Rand32() << (Rand32() & 15));
	default:
		return (int32_t) Rand32();
	}
}

int main(void)
{
	long i, n = 50000000L, badm = 0, badd = 0, dchecked = 0;

	for (i = 0; i < n; i++) {
		int32_t a = Pick(), b = Pick();

		if (Amiga_FixedMul(a, b) != RefMul(a, b)) {
			if (badm++ < 10)
				printf("MUL a=%08x b=%08x got %08x want %08x\n", (unsigned) a, (unsigned) b,
				       (unsigned) Amiga_FixedMul(a, b), (unsigned) RefMul(a, b));
		}
		/* the reference itself is undefined for b == 0 and for the one
		 * quotient that overflows int64 (never: |a*65536| < 2^47) */
		if (b != 0) {
			dchecked++;
			if (Amiga_FixedDiv2(a, b) != RefDiv2(a, b)) {
				if (badd++ < 10)
					printf("DIV a=%08x b=%08x got %08x want %08x\n", (unsigned) a, (unsigned) b,
					       (unsigned) Amiga_FixedDiv2(a, b), (unsigned) RefDiv2(a, b));
			}
		}
	}
	printf("FixedMul: %ld cases, %ld wrong; FixedDiv2: %ld cases, %ld wrong\n", n, badm, dchecked, badd);

	/* Amiga_FixedMulInt: every whole number i of -32768..32767 against
	 * 2000 values d each (edges, small, shifted, random) */
	{
		long badi = 0, ichecked = 0;
		int32_t wi;
		int k;

		for (wi = -32768; wi <= 32767; wi++) {
			for (k = 0; k < 2000; k++) {
				int32_t d = Pick();

				ichecked++;
				if (Amiga_FixedMulInt(wi, d) != RefMul(wi, d)) {
					if (badi++ < 10)
						printf("MULINT i=%d d=%08x got %08x want %08x\n", (int) wi, (unsigned) d,
						       (unsigned) Amiga_FixedMulInt(wi, d), (unsigned) RefMul(wi, d));
				}
			}
		}
		printf("FixedMulInt: %ld cases, %ld wrong\n", ichecked, badi);
		badm += badi;
	}
	return (badm || badd) ? 1 : 0;
}
