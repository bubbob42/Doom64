/*
 * i_png_amiga.c -- Doom 64 for AmigaOS: PNG lumps without libpng.
 *
 * Replaces src/engine/i_png.c. The remaster's DOOM64.WAD holds 1,475 PNG
 * lumps of exactly three kinds (surveyed 2026-11-12): 4-bit palette (850),
 * 8-bit palette (619), 8-bit RGBA (6); none interlaced, the largest
 * 320 x 240. This decoder reads the chunks itself (IHDR, PLTE, tRNS, grAb,
 * IDAT), inflates with stb_image's zlib decoder, undoes the five row
 * filters and produces what upstream's libpng setup produced:
 *
 *   palette == true   the palette indices: 4-bit rows packed, or one byte
 *                     a pixel with nopack; 8-bit as they are
 *   palette == false  RGB bytes, or RGBA with alpha (or with tRNS, which
 *                     libpng's palette expansion turns into alpha); the
 *                     palette row chosen by palindex (16-colour rows for
 *                     4-bit textures, an external PALxxxxN lump or a row
 *                     for 8-bit ones) and brightened by i_gamma first
 *
 * Every pixel is written byte by byte in R, G, B, A order. Upstream got
 * that order by reading libpng's ARGB as a little-endian int and
 * repacking it, which gives garbage on a 68k.
 *
 * Also gray (0) and RGB (2) images and 16-bit samples (high byte kept) are
 * handled, for PWADs; interlaced PNGs are refused with an error.
 *
 * I_PNGCreate (screenshots) writes an RGB PNG with stored (uncompressed)
 * deflate blocks: no compressor needed, any viewer reads it.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include <math.h>
#include <string.h>
#include <stdlib.h>

#include "doomdef.h"
#include "doomtype.h"
#include "i_system.h"
#include "z_zone.h"
#include "w_wad.h"
#include "gl_texture.h"
#include "gl_main.h"
#include "con_console.h"
#include "con_cvar.h"
#include "i_png.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_SIMD
#define STBI_NO_THREAD_LOCALS
#define STBI_ASSERT(x) ((void) 0)
#include "thirdparty/stb_image.h"

CVAR_CMD(i_gamma, 0) {
	GL_DumpTextures();
}

static unsigned long BE32(const byte *p)
{
	return ((unsigned long) p[0] << 24) | ((unsigned long) p[1] << 16) |
	       ((unsigned long) p[2] << 8) | (unsigned long) p[3];
}

/* The remaster's tone curve: a picture of its MAP01 start (the user,
 * 2026-11-12, fade-in finished) fits (texture x light x 3.7)^0.92,
 * 255-normalised -- the darks lifted, as a display gamma. (t x l)^g = t^g x l^g, so the curve goes on
 * the texture colours here and on the light colours (r_lights.c), which
 * minigl.library can do without any shader. Doom64Tune=C turns it off. */
byte Amiga_ToneCurve(int c)
{
	static byte table[256];
	static int state;   /* 0 unset, 1 on, 2 off */
	int i;

	if (state == 0) {
		state = Amiga_Tune('C') ? 2 : 1;
		for (i = 0; i < 256; i++) {
			/* through an int, clamped: libm's pow(1.0, 0.85) on the 68k
			 * is a hair over 1, and (byte) 256.x wrapped table[255] to 0
			 * -- every light at full value lost that channel (MAP01's
			 * start light turned the weapon green, MEASURED 2026-11-12) */
			int t = (int) (255.0 * pow(i / 255.0, 0.92) + 0.5);

			table[i] = (byte) (t < 0 ? 0 : t > 255 ? 255 : t);
		}
	}
	if (c < 0)
		c = 0;
	if (c > 255)
		c = 255;
	return state == 1 ? table[c] : (byte) c;
}

static byte GammaByte(int c)
{
	float v = (float) pow((float) c, (1.0f + (0.01f * i_gamma.value)));

	return (byte) (v > 255.0f ? 255 : (int) v);
}

static size_t RowSize(int width, int bits)
{
	if (bits >= 8)
		return ((size_t) width * bits) >> 3;
	return (((size_t) width * bits) + 7) >> 3;
}

static int Paeth(int a, int b, int c)
{
	int p = a + b - c;
	int pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);

	if (pa <= pb && pa <= pc)
		return a;
	if (pb <= pc)
		return b;
	return c;
}

/* raw: h rows of (1 filter byte + stride); out: h * stride */
static int Unfilter(const byte *raw, size_t rawlen, byte *out, int h, size_t stride, int bpp)
{
	int y;
	size_t x;

	if (rawlen < (size_t) h * (stride + 1))
		return 0;
	for (y = 0; y < h; y++) {
		const byte *src = raw + (size_t) y * (stride + 1);
		byte *dst = out + (size_t) y * stride;
		const byte *up = y ? dst - stride : NULL;
		int f = src[0];

		src++;
		for (x = 0; x < stride; x++) {
			int a = x >= (size_t) bpp ? dst[x - bpp] : 0;
			int b = up ? up[x] : 0;
			int c = (up && x >= (size_t) bpp) ? up[x - bpp] : 0;
			int v = src[x];

			switch (f) {
			case 0: break;
			case 1: v += a; break;
			case 2: v += b; break;
			case 3: v += (a + b) >> 1; break;
			case 4: v += Paeth(a, b, c); break;
			default: return 0;
			}
			dst[x] = (byte) v;
		}
	}
	return 1;
}

/* sample i of a row of n-bit samples (n = 1, 2, 4, 8, 16: high byte) */
static int Sample(const byte *row, int i, int bits)
{
	switch (bits) {
	case 8: return row[i];
	case 16: return row[i * 2];
	case 4: return (row[i >> 1] >> ((i & 1) ? 0 : 4)) & 15;
	case 2: return (row[i >> 2] >> (6 - 2 * (i & 3))) & 3;
	case 1: return (row[i >> 3] >> (7 - (i & 7))) & 1;
	}
	return 0;
}

byte *I_PNGReadData(int lump, bool palette, bool nopack, bool alpha,
	int *w, int *h, int *offset, int palindex)
{
	byte *png, *p, *end;
	byte *idat = NULL, *raw = NULL, *img = NULL, *out = NULL;
	size_t idatlen = 0, idatcap = 0, stride, rowsize;
	int rawlen = 0;
	unsigned long width = 0, height = 0;
	int depth = 0, ctype = -1, interlace = 0, channels, bits, bpp;
	byte pal[256][3];
	byte trns[256];
	int npal = 0, ntrns = 0;
	int i, x, y, outch;

	memset(pal, 0, sizeof(pal));
	memset(trns, 0xff, sizeof(trns));
	if (offset) {
		offset[0] = 0;
		offset[1] = 0;
	}

	png = W_CacheLumpNum(lump, PU_STATIC);
	p = png;
	end = png + W_LumpLength(lump);
	if (end - p < 8 || memcmp(p, "\x89PNG\r\n\x1a\n", 8) != 0)
		I_Error("I_PNGReadData: %s is no PNG", lumpinfo[lump].name);
	p += 8;

	while (end - p >= 12) {
		unsigned long len = BE32(p);
		const byte *type = p + 4, *data = p + 8;

		if (len > (unsigned long) (end - p - 12))
			break;
		if (!memcmp(type, "IHDR", 4) && len >= 13) {
			width = BE32(data);
			height = BE32(data + 4);
			depth = data[8];
			ctype = data[9];
			interlace = data[12];
		} else if (!memcmp(type, "PLTE", 4)) {
			npal = (int) (len / 3);
			if (npal > 256)
				npal = 256;
			for (i = 0; i < npal; i++) {
				pal[i][0] = data[i * 3];
				pal[i][1] = data[i * 3 + 1];
				pal[i][2] = data[i * 3 + 2];
			}
		} else if (!memcmp(type, "tRNS", 4)) {
			if (ctype == 3) {
				ntrns = (int) (len > 256 ? 256 : len);
				for (i = 0; i < ntrns; i++)
					trns[i] = data[i];
			} else {
				ntrns = 1;      /* a colour key: upstream only cares that it exists */
			}
		} else if (!memcmp(type, "grAb", 4) && len >= 8) {
			if (offset) {
				offset[0] = (int) BE32(data);
				offset[1] = (int) BE32(data + 4);
			}
		} else if (!memcmp(type, "IDAT", 4)) {
			if (idatlen + len > idatcap) {
				idatcap = (idatlen + len) * 2;
				idat = realloc(idat, idatcap);
				if (idat == NULL)
					I_Error("I_PNGReadData: no memory for %s", lumpinfo[lump].name);
			}
			memcpy(idat + idatlen, data, len);
			idatlen += len;
		} else if (!memcmp(type, "IEND", 4)) {
			break;
		}
		p += 12 + len;
	}

	if (ctype < 0 || width == 0 || height == 0 || width > 8192 || height > 8192)
		I_Error("I_PNGReadData: %s has no usable IHDR", lumpinfo[lump].name);
	if (interlace)
		I_Error("I_PNGReadData: %s is interlaced", lumpinfo[lump].name);

	if (usingGL && !alpha && ntrns)
		I_Error("I_PNGReadData: RGB8 PNG image (%s) has transparency", lumpinfo[lump].name);

	switch (ctype) {
	case 0: channels = 1; break;
	case 2: channels = 3; break;
	case 3: channels = 1; break;
	case 4: channels = 2; break;
	case 6: channels = 4; break;
	default:
		I_Error("I_PNGReadData: %s has colour type %d", lumpinfo[lump].name, ctype);
		return NULL;
	}
	bits = depth * channels;
	bpp = bits >= 8 ? bits / 8 : 1;
	stride = RowSize((int) width, bits);

	raw = (byte *) stbi_zlib_decode_malloc((const char *) idat, (int) idatlen, &rawlen);
	free(idat);
	if (raw == NULL)
		I_Error("I_PNGReadData: %s does not inflate", lumpinfo[lump].name);
	img = malloc(stride * height);
	if (img == NULL || !Unfilter(raw, (size_t) rawlen, img, (int) height, stride, bpp))
		I_Error("I_PNGReadData: %s is damaged", lumpinfo[lump].name);
	free(raw);

	if (w)
		*w = (int) width;
	if (h)
		*h = (int) height;

	if (palette && ctype == 3) {
		/* the indices themselves */
		if (depth == 4 && nopack) {
			rowsize = width;
			out = (byte *) Z_Calloc(rowsize * height, PU_STATIC, 0);
			for (y = 0; y < (int) height; y++)
				for (x = 0; x < (int) width; x++)
					out[y * rowsize + x] = (byte) Sample(img + y * stride, x, 4);
		} else {
			rowsize = stride;
			out = (byte *) Z_Calloc(rowsize * height, PU_STATIC, 0);
			memcpy(out, img, rowsize * height);
		}
		free(img);
		Z_Free(png);
		return out;
	}

	if (ctype == 3) {
		/* upstream's palette row selection, then gamma */
		if (palindex > 0 && palindex < 16) {
			if (depth == 4) {
				for (i = 0; i < 16; i++)
					memcpy(pal[i], pal[16 * palindex + i], 3);
			} else if (depth >= 8) {
				char palname[9];

				sprintf(palname, "PAL");
				dstrncpy(palname + 3, lumpinfo[lump].name, 4);
				sprintf(palname + 7, "%i", palindex);
				if (W_CheckNumForName(palname) != -1) {
					/* 256 RGB triples (768 bytes in the remaster's WAD) */
					byte *pallump = W_CacheLumpName(palname, PU_STATIC);

					for (i = 0; i < 256; i++) {
						pal[i][0] = pallump[i * 3];
						pal[i][1] = pallump[i * 3 + 1];
						pal[i][2] = pallump[i * 3 + 2];
					}
					Z_Free(pallump);
				} else {
					for (i = 0; i < 16; i++)
						memcpy(pal[i], pal[16 * palindex + i], 3);
				}
			}
		}
		for (i = 0; i < 256; i++) {
			pal[i][0] = GammaByte(pal[i][0]);
			pal[i][1] = GammaByte(pal[i][1]);
			pal[i][2] = GammaByte(pal[i][2]);
		}
		outch = (alpha || ntrns) ? 4 : 3;
	} else if (ctype == 4 || ctype == 6) {
		outch = 4;
	} else {
		outch = alpha ? 4 : 3;
	}

	rowsize = width * outch;
	out = (byte *) Z_Calloc(rowsize * height, PU_STATIC, 0);
	for (y = 0; y < (int) height; y++) {
		const byte *src = img + y * stride;
		byte *dst = out + y * rowsize;

		for (x = 0; x < (int) width; x++, dst += outch) {
			int r, g, b, a = 255;

			switch (ctype) {
			case 3:
				i = Sample(src, x, depth);
				r = pal[i][0];
				g = pal[i][1];
				b = pal[i][2];
				a = trns[i];
				break;
			case 0:
				r = g = b = Sample(src, x, depth) * (depth < 8 ? 255 / ((1 << depth) - 1) : 1);
				break;
			case 4:
				r = g = b = Sample(src, x * 2, depth);
				a = Sample(src, x * 2 + 1, depth);
				break;
			case 2:
				r = Sample(src, x * 3, depth);
				g = Sample(src, x * 3 + 1, depth);
				b = Sample(src, x * 3 + 2, depth);
				break;
			default:    /* 6 */
				r = Sample(src, x * 4, depth);
				g = Sample(src, x * 4 + 1, depth);
				b = Sample(src, x * 4 + 2, depth);
				a = Sample(src, x * 4 + 3, depth);
				break;
			}
			dst[0] = Amiga_ToneCurve(r);
			dst[1] = Amiga_ToneCurve(g);
			dst[2] = Amiga_ToneCurve(b);
			if (outch == 4)
				dst[3] = (byte) a;
		}
	}
	free(img);
	Z_Free(png);
	return out;
}

/* ------------------------------------------------------------------ */
/* screenshots */

static unsigned long crc_table[256];

static void CrcInit(void)
{
	unsigned long c;
	int n, k;

	for (n = 0; n < 256; n++) {
		c = (unsigned long) n;
		for (k = 0; k < 8; k++)
			c = (c & 1) ? 0xedb88320UL ^ (c >> 1) : c >> 1;
		crc_table[n] = c;
	}
}

static unsigned long Crc(unsigned long crc, const byte *p, size_t n)
{
	while (n--)
		crc = crc_table[(crc ^ *p++) & 0xff] ^ (crc >> 8);
	return crc;
}

static byte *PutBE32(byte *p, unsigned long v)
{
	p[0] = (byte) (v >> 24);
	p[1] = (byte) (v >> 16);
	p[2] = (byte) (v >> 8);
	p[3] = (byte) v;
	return p + 4;
}

/* one chunk: length, type, data, CRC over type + data */
static byte *PutChunk(byte *p, const char *type, const byte *data, size_t len)
{
	byte *crcstart;

	p = PutBE32(p, (unsigned long) len);
	crcstart = p;
	memcpy(p, type, 4);
	p += 4;
	if (len)
		memcpy(p, data, len);
	p += len;
	return PutBE32(p, Crc(0xffffffffUL, crcstart, len + 4) ^ 0xffffffffUL);
}

byte *I_PNGCreate(int width, int height, byte *data, int *size)
{
	size_t row = (size_t) width * 3, rawlen = (row + 1) * height;
	size_t blocks = (rawlen + 65534) / 65535;
	size_t zlen = 2 + rawlen + blocks * 5 + 4;
	byte *z, *zp, *out, *op;
	byte ihdr[13];
	unsigned long s1 = 1, s2 = 0;
	size_t done = 0, i;
	int y;

	CrcInit();
	z = malloc(zlen);
	out = (byte *) Z_Malloc(8 + 25 + 12 + zlen + 12, PU_STATIC, 0);
	if (z == NULL)
		I_Error("I_PNGCreate: no memory");

	/* zlib stream of stored blocks over the filtered rows (filter 0) */
	zp = z;
	*zp++ = 0x78;
	*zp++ = 0x01;
	y = 0;
	i = 0;          /* position inside the current row, -1 = filter byte */
	while (done < rawlen) {
		size_t n = rawlen - done > 65535 ? 65535 : rawlen - done;
		size_t k;

		*zp++ = (done + n == rawlen) ? 1 : 0;
		*zp++ = (byte) n;
		*zp++ = (byte) (n >> 8);
		*zp++ = (byte) ~n;
		*zp++ = (byte) (~n >> 8);
		for (k = 0; k < n; k++) {
			size_t pos = done + k;
			size_t r = pos / (row + 1), c = pos % (row + 1);
			byte v = c == 0 ? 0 : data[r * row + (c - 1)];

			*zp++ = v;
			s1 = (s1 + v) % 65521UL;
			s2 = (s2 + s1) % 65521UL;
		}
		done += n;
	}
	zp = PutBE32(zp, (s2 << 16) | s1);
	(void) y;
	(void) i;

	op = out;
	memcpy(op, "\x89PNG\r\n\x1a\n", 8);
	op += 8;
	PutBE32(ihdr, (unsigned long) width);
	PutBE32(ihdr + 4, (unsigned long) height);
	ihdr[8] = 8;        /* bit depth */
	ihdr[9] = 2;        /* RGB */
	ihdr[10] = 0;
	ihdr[11] = 0;
	ihdr[12] = 0;
	op = PutChunk(op, "IHDR", ihdr, 13);
	op = PutChunk(op, "IDAT", z, (size_t) (zp - z));
	op = PutChunk(op, "IEND", NULL, 0);
	free(z);
	Z_Free(data);       /* as upstream: the caller's buffer is consumed */
	*size = (int) (op - out);
	return out;
}
