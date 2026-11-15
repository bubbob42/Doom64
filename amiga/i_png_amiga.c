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

#include <exec/memory.h>
#include <proto/exec.h>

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
#define Z_SOLO          /* as amiga/thirdparty/zlib is built (the Makefile) */
#include "thirdparty/zlib/zlib.h"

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
static byte tone_table[256];
static byte tone_ident[256];
static int tone_state;      /* 0 unset, 1 on, 2 off */

/* the curve as a table (the identity with Doom64Tune=C): the decoder and
 * R_SetLightFactor look their bytes up directly instead of calling
 * Amiga_ToneCurve for each */
const byte *Amiga_ToneTable(void)
{
	int i;

	if (tone_state == 0) {
		tone_state = Amiga_Tune('C') ? 2 : 1;
		for (i = 0; i < 256; i++) {
			/* through an int, clamped: libm's pow(1.0, 0.85) on the 68k
			 * is a hair over 1, and (byte) 256.x wrapped table[255] to 0
			 * -- every light at full value lost that channel (MAP01's
			 * start light turned the weapon green, MEASURED 2026-11-12) */
			int t = (int) (255.0 * pow(i / 255.0, 0.92) + 0.5);

			tone_table[i] = (byte) (t < 0 ? 0 : t > 255 ? 255 : t);
			tone_ident[i] = (byte) i;
		}
	}
	return tone_state == 1 ? tone_table : tone_ident;
}

byte Amiga_ToneCurve(int c)
{
	if (c < 0)
		c = 0;
	if (c > 255)
		c = 255;
	return Amiga_ToneTable()[c];
}

/* i_gamma on a palette byte: upstream's pow, once per value and gamma
 * setting instead of for all 768 palette bytes of every paletted picture
 * (pow was 0.8% of the profile after a screen change) */
static const byte *GammaTable(void)
{
	static float table_gamma;
	static int table_set;
	static byte table[256];
	int i;

	if (!table_set || table_gamma != i_gamma.value) {
		table_set = 1;
		table_gamma = i_gamma.value;
		for (i = 0; i < 256; i++) {
			float v = (float) pow((float) i, (1.0f + (0.01f * i_gamma.value)));

			table[i] = (byte) (v > 255.0f ? 255 : (int) v);
		}
	}
	return table;
}

/* The PNG lump after decoding: kept in memory (PU_CACHE: the zone may
 * purge it when memory runs out) while more than 32 MB of fast RAM is free,
 * so a second decode -- after a live screen change, or a texture shared by
 * the next level -- reads nothing from disk: the A4000D's profile of a
 * level's texture upload (2026-11-13) had the WAD reads (read, lseek and
 * their copies) at 34% of it. Below that, freed as upstream does. */
static void PngLumpDone(byte *png, int keep)
{
	if (keep && AvailMem(MEMF_FAST) > 32UL * 1024UL * 1024UL)
		Z_ChangeTag(png, PU_CACHE);
	else
		Z_Free(png);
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

/* Decoding is most of what a texture costs to load: R_PrecacheLevel at a
 * level's start, and after a live screen change (Options > Video) every
 * texture again -- in the frame, before the precache was added there: the
 * A4000D's profile after a restart had I_PNGReadData 9.7%, Amiga_ToneCurve
 * 6.4%, Sample 3.5% (2026-11-13). So: the filter chosen once per row
 * (Unfilter), the tone curve looked up in its table, and 8-bit pictures
 * converted without Sample (the paletted ones through a palette toned
 * once). Byte for byte as before: Doom64Tune=K also decodes each picture
 * the old way (UnfilterRef, the generic loop with Amiga_ToneCurve) and
 * counts the pictures that differ (printed at -quitafter); Doom64Tune=O
 * decodes the old way only (A/B). */

/* raw: h rows of (1 filter byte + stride); out: h * stride */
static int Unfilter(const byte *raw, size_t rawlen, byte *out, int h, size_t stride, int bpp)
{
	int y;
	size_t x, b = (size_t) bpp;

	if (rawlen < (size_t) h * (stride + 1))
		return 0;
	if (b > stride)
		b = stride;
	for (y = 0; y < h; y++) {
		const byte *src = raw + (size_t) y * (stride + 1) + 1;
		byte *dst = out + (size_t) y * stride;
		const byte *up = y ? dst - stride : NULL;

		switch (src[-1]) {
		case 0:
			memcpy(dst, src, stride);
			break;
		case 1:
			for (x = 0; x < b; x++)
				dst[x] = src[x];
			for (; x < stride; x++)
				dst[x] = (byte) (src[x] + dst[x - bpp]);
			break;
		case 2:
			if (up) {
				for (x = 0; x < stride; x++)
					dst[x] = (byte) (src[x] + up[x]);
			} else {
				memcpy(dst, src, stride);
			}
			break;
		case 3:
			if (up) {
				for (x = 0; x < b; x++)
					dst[x] = (byte) (src[x] + (up[x] >> 1));
				for (; x < stride; x++)
					dst[x] = (byte) (src[x] + ((dst[x - bpp] + up[x]) >> 1));
			} else {
				for (x = 0; x < b; x++)
					dst[x] = src[x];
				for (; x < stride; x++)
					dst[x] = (byte) (src[x] + (dst[x - bpp] >> 1));
			}
			break;
		case 4:
			if (up) {
				for (x = 0; x < b; x++)
					dst[x] = (byte) (src[x] + Paeth(0, up[x], 0));
				for (; x < stride; x++)
					dst[x] = (byte) (src[x] + Paeth(dst[x - bpp], up[x], up[x - bpp]));
			} else {
				for (x = 0; x < b; x++)
					dst[x] = (byte) (src[x] + Paeth(0, 0, 0));
				for (; x < stride; x++)
					dst[x] = (byte) (src[x] + Paeth(dst[x - bpp], 0, 0));
			}
			break;
		default:
			return 0;
		}
	}
	return 1;
}

/* upstream's form of the above (the Doom64Tune=K reference) */
static int UnfilterRef(const byte *raw, size_t rawlen, byte *out, int h, size_t stride, int bpp)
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

/* Scratch buffers kept from picture to picture: the IDAT data, the
 * inflated rows (their size is known: height x (row + 1), so stb inflates
 * into a buffer of that size instead of growing one by realloc) and the
 * unfiltered picture. MEASURED on the A4000D, 2026-11-14 (the intro's
 * texture load, 9.3 s): malloc and free 9.4% of it. Doom64Tune=m: a
 * buffer of each per picture, as before. */
static byte *sc_idat, *sc_raw, *sc_img;
static size_t sc_idat_cap, sc_raw_cap, sc_img_cap;
static int png_alloc = -1;      /* Doom64Tune=m */

/* The inflating: zlib 1.3.1 (amiga/thirdparty/zlib) instead of stb's
 * decoder -- inflating was 38% of the intro's texture load on the A4000D
 * after the buffers (MEASURED 2026-11-14). One stream, reset for each
 * picture, into the buffer of the known size; a stream zlib refuses, or one
 * of another size, goes to stb as before. Doom64Tune=z: stb only;
 * Doom64Tune=K: both, compared (Amiga_PNGReport). */
static z_stream png_zs;
static int png_zs_ready = -1;   /* -1 not tried, 0 off (Doom64Tune=z or no memory), 1 ready */
static unsigned long zlib_checked, zlib_bad;

static voidpf ZAlloc(voidpf opaque, uInt items, uInt size)
{
	return calloc(items, size);
}

static void ZFree(voidpf opaque, voidpf address)
{
	free(address);
}

static int ZlibInflate(const byte *in, size_t inlen, byte *out, size_t outlen)
{
	if (png_zs_ready < 0) {
		memset(&png_zs, 0, sizeof(png_zs));
		png_zs.zalloc = ZAlloc;
		png_zs.zfree = ZFree;
		png_zs_ready = (!Amiga_Tune('z') && inflateInit(&png_zs) == Z_OK) ? 1 : 0;
	}
	if (!png_zs_ready || inflateReset(&png_zs) != Z_OK)
		return 0;
	png_zs.next_in = (Bytef *) in;
	png_zs.avail_in = (uInt) inlen;
	png_zs.next_out = out;
	png_zs.avail_out = (uInt) outlen;
	return inflate(&png_zs, Z_FINISH) == Z_STREAM_END && png_zs.total_out == outlen;
}

static byte *Scratch(byte **buf, size_t *cap, size_t n)
{
	if (n > *cap) {
		free(*buf);
		*buf = malloc(n);
		*cap = *buf ? n : 0;
	}
	return *buf;
}

static int png_check = -1;      /* Doom64Tune=K */
static int png_old;             /* Doom64Tune=O */
static unsigned long png_checked, png_bad;
static void PixelsRef(byte *out, const byte *img, size_t stride, size_t rowsize, int width, int height,
		      int ctype, int depth, int outch, byte pal[256][3], const byte *trns);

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
	const byte *tc;
	const byte *gt;

	memset(pal, 0, sizeof(pal));
	memset(trns, 0xff, sizeof(trns));
	if (offset) {
		offset[0] = 0;
		offset[1] = 0;
	}
	if (png_check < 0) {
		png_check = Amiga_Tune('K');
		png_old = Amiga_Tune('O');
	}
	if (png_alloc < 0)
		png_alloc = Amiga_Tune('m');
	if (!png_alloc) {
		idat = sc_idat;
		idatcap = sc_idat_cap;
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
				if (!png_alloc) {
					sc_idat = idat;
					sc_idat_cap = idatcap;
				}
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

	raw = NULL;
	if (!png_alloc) {
		size_t want = height * (stride + 1);

		if (Scratch(&sc_raw, &sc_raw_cap, want) != NULL) {
			if (ZlibInflate(idat, idatlen, sc_raw, want)) {
				raw = sc_raw;
				rawlen = (int) want;
				if (png_check > 0) {
					int l2;
					byte *ref = (byte *) stbi_zlib_decode_malloc((const char *) idat, (int) idatlen, &l2);

					zlib_checked++;
					if (ref == NULL || l2 != rawlen || memcmp(ref, raw, want) != 0)
						zlib_bad++;
					free(ref);
				}
			} else {
				rawlen = stbi_zlib_decode_buffer((char *) sc_raw, (int) want, (const char *) idat, (int) idatlen);
				if (rawlen == (int) want)
					raw = sc_raw;
			}
		}
	}
	if (raw == NULL)        /* as upstream: also a stream of another size */
		raw = (byte *) stbi_zlib_decode_malloc((const char *) idat, (int) idatlen, &rawlen);
	if (png_alloc)
		free(idat);
	if (raw == NULL)
		I_Error("I_PNGReadData: %s does not inflate", lumpinfo[lump].name);
	img = png_alloc ? malloc(stride * height) : Scratch(&sc_img, &sc_img_cap, stride * height);
	if (img == NULL || !(png_old ? UnfilterRef : Unfilter)(raw, (size_t) rawlen, img, (int) height, stride, bpp))
		I_Error("I_PNGReadData: %s is damaged", lumpinfo[lump].name);
	if (png_check) {
		byte *img2 = malloc(stride * height);

		if (img2 != NULL) {
			UnfilterRef(raw, (size_t) rawlen, img2, (int) height, stride, bpp);
			png_checked++;
			if (memcmp(img, img2, stride * height) != 0)
				png_bad++;
			free(img2);
		}
	}
	if (raw != sc_raw)
		free(raw);

	if (w)
		*w = (int) width;
	if (h)
		*h = (int) height;

	if (palette && ctype == 3) {
		/* the indices themselves */
		if (depth == 4 && nopack) {
			rowsize = width;
			out = (byte *) (png_old ? Z_Calloc(rowsize * height, PU_STATIC, 0) : Z_Malloc(rowsize * height, PU_STATIC, 0));
			for (y = 0; y < (int) height; y++)
				for (x = 0; x < (int) width; x++)
					out[y * rowsize + x] = (byte) Sample(img + y * stride, x, 4);
		} else {
			rowsize = stride;
			out = (byte *) (png_old ? Z_Calloc(rowsize * height, PU_STATIC, 0) : Z_Malloc(rowsize * height, PU_STATIC, 0));
			memcpy(out, img, rowsize * height);
		}
		if (img != sc_img)
			free(img);
		PngLumpDone(png, !png_old);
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
		gt = GammaTable();
		for (i = 0; i < 256; i++) {
			pal[i][0] = gt[pal[i][0]];
			pal[i][1] = gt[pal[i][1]];
			pal[i][2] = gt[pal[i][2]];
		}
		outch = (alpha || ntrns) ? 4 : 3;
	} else if (ctype == 4 || ctype == 6) {
		outch = 4;
	} else {
		outch = alpha ? 4 : 3;
	}

	rowsize = width * outch;
	out = (byte *) (png_old ? Z_Calloc(rowsize * height, PU_STATIC, 0) : Z_Malloc(rowsize * height, PU_STATIC, 0));
	tc = Amiga_ToneTable();
	if (png_old) {      /* Doom64Tune=O: upstream's loop (A/B) */
		PixelsRef(out, img, stride, rowsize, (int) width, (int) height, ctype, depth, outch, pal, trns);
		if (img != sc_img)
			free(img);
		PngLumpDone(png, !png_old);
		return out;
	}
	if ((depth == 8 && (ctype == 3 || ctype == 2 || ctype == 6)) || (depth == 4 && ctype == 3)) {
		byte tp[256][4];

		if (ctype == 3) {
			for (i = 0; i < 256; i++) {
				tp[i][0] = tc[pal[i][0]];
				tp[i][1] = tc[pal[i][1]];
				tp[i][2] = tc[pal[i][2]];
				tp[i][3] = trns[i];
			}
		}
		ULONG tp32[256];

		if (ctype == 3 && outch == 4) {
			/* a palette picture with alpha: one longword a pixel, the
			 * same four bytes (Doom64Tune=K checks them against
			 * PixelsRef below) */
			memcpy(tp32, tp, sizeof(tp32));
			for (y = 0; y < (int) height; y++) {
				const byte *src = img + y * stride;
				ULONG *dst = (ULONG *) (out + y * rowsize);

				if (depth == 4) {
					for (x = 0; x + 1 < (int) width; x += 2) {
						byte b = src[x >> 1];

						dst[x] = tp32[b >> 4];
						dst[x + 1] = tp32[b & 15];
					}
					if (x < (int) width)
						dst[x] = tp32[src[x >> 1] >> 4];
				} else {
					for (x = 0; x < (int) width; x++)
						dst[x] = tp32[src[x]];
				}
			}
		}
		else
		for (y = 0; y < (int) height; y++) {
			const byte *src = img + y * stride;
			byte *dst = out + y * rowsize;

			if (ctype == 3 && depth == 4) {
				for (x = 0; x < (int) width; x++, dst += outch) {
					const byte *c = tp[(src[x >> 1] >> ((x & 1) ? 0 : 4)) & 15];

					dst[0] = c[0];
					dst[1] = c[1];
					dst[2] = c[2];
					if (outch == 4)
						dst[3] = c[3];
				}
			} else if (ctype == 3) {
				for (x = 0; x < (int) width; x++, dst += outch) {
					const byte *c = tp[src[x]];

					dst[0] = c[0];
					dst[1] = c[1];
					dst[2] = c[2];
					if (outch == 4)
						dst[3] = c[3];
				}
			} else if (ctype == 2) {
				for (x = 0; x < (int) width; x++, src += 3, dst += outch) {
					dst[0] = tc[src[0]];
					dst[1] = tc[src[1]];
					dst[2] = tc[src[2]];
					if (outch == 4)
						dst[3] = 255;
				}
			} else {
				for (x = 0; x < (int) width; x++, src += 4, dst += outch) {
					dst[0] = tc[src[0]];
					dst[1] = tc[src[1]];
					dst[2] = tc[src[2]];
					dst[3] = src[3];
				}
			}
		}
		if (png_check) {
			byte *ref = (byte *) Z_Calloc(rowsize * height, PU_STATIC, 0);

			PixelsRef(ref, img, stride, rowsize, (int) width, (int) height, ctype, depth, outch,
				  pal, trns);
			png_checked++;
			if (memcmp(ref, out, rowsize * height) != 0)
				png_bad++;
			Z_Free(ref);
		}
		if (img != sc_img)
			free(img);
		PngLumpDone(png, !png_old);
		return out;
	}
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
			dst[0] = tc[r];     /* r, g, b are 0..255 here */
			dst[1] = tc[g];
			dst[2] = tc[b];
			if (outch == 4)
				dst[3] = (byte) a;
		}
	}
	if (img != sc_img)
		free(img);
	PngLumpDone(png, !png_old);
	return out;
}

/* upstream's pixel loop (the Doom64Tune=K reference) */
static void PixelsRef(byte *out, const byte *img, size_t stride, size_t rowsize, int width, int height,
		      int ctype, int depth, int outch, byte pal[256][3], const byte *trns)
{
	int x, y, i;

	for (y = 0; y < height; y++) {
		const byte *src = img + y * stride;
		byte *dst = out + y * rowsize;

		for (x = 0; x < width; x++, dst += outch) {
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
}

/* Lumps first..last read from the WAD in a few large reads instead of one
 * fseek and fread each, into the zone's cache (PU_CACHE, owned by the
 * lump: the same bytes W_ReadLump would read; a purged one is read again
 * as before), for GL_InitTextures, which reads every texture, picture and
 * sprite at the start. MEASURED on the A4000D, 2026-11-14 (0.5's loading
 * screen): sprites 7.7 s and textures 3.7 s of the start's 12.8 s, the
 * pictures no longer decoded -- 1471 seeks and reads on its disk. Stops
 * where PngLumpDone stops keeping lumps (32 MB of fast memory free); the
 * rest is read lump by lump as before. Doom64Tune=r: lump by lump. */
#define PREFETCH_WINDOW (512UL * 1024UL)
static unsigned long prefetch_checked, prefetch_bad;

void Amiga_WadPrefetch(int first, int last)
{
	static int upstream = -1;
	byte *win = NULL;
	unsigned long win_size = 0, win_pos = 0, win_len = 0;
	wad_file_t *win_file = NULL;
	unsigned long t0, bytes = 0, reads = 0, cached = 0;
	int i;

	if (upstream < 0)
		upstream = Amiga_Tune('r');
	if (png_check < 0) {
		png_check = Amiga_Tune('K');
		png_old = Amiga_Tune('O');
	}
	if (upstream || first < 0 || last < first)
		return;
	t0 = Amiga_Ticks();
	for (i = first; i <= last && i < numlumps; i++) {
		lumpinfo_t *l = &lumpinfo[i];
		unsigned long pos = (unsigned long) l->position, size = (unsigned long) l->size;

		if (l->cache != NULL || l->size <= 0)
			continue;
		if (AvailMem(MEMF_FAST) < 32UL * 1024UL * 1024UL + size + PREFETCH_WINDOW)
			break;
		if (win_file != l->wadfile || pos < win_pos || pos + size > win_pos + win_len) {
			unsigned long want = size > PREFETCH_WINDOW ? size : PREFETCH_WINDOW;

			if (want > win_size) {
				free(win);
				win = malloc(want);
				win_size = win ? want : 0;
				if (win == NULL)
					break;
			}
			win_len = W_Read(l->wadfile, (unsigned int) pos, win, (unsigned int) want);
			win_pos = pos;
			win_file = l->wadfile;
			reads++;
			bytes += win_len;
			if (win_len < size)
				break;          /* the lump by itself later, with W_ReadLump's error */
			Amiga_LoadProgress(i - first, last - first + 1);
		}
		Z_Malloc(l->size, PU_CACHE, &l->cache);
		memcpy(l->cache, win + (pos - win_pos), size);
		cached++;
		if (png_check > 0) {
			/* Doom64Tune=K: the lump read by itself, as upstream, compared */
			byte *one = malloc(size);

			if (one != NULL) {
				W_ReadLump(i, one);
				prefetch_checked++;
				if (memcmp(one, l->cache, size) != 0)
					prefetch_bad++;
				free(one);
			}
		}
	}
	free(win);
	I_Printf("[wad] lumps %d-%d: %lu cached from %lu reads (%lu KB) in %lu ms\n", first, last,
		 cached, reads, bytes >> 10, Amiga_Ticks() - t0);
}

/* A picture's size and offsets without decoding it, for GL_InitTextures,
 * which wants only those of every texture, picture and sprite at the start
 * and throws the decoded picture away: the width and height are IHDR's,
 * the offsets grAb's, as I_PNGReadData returns them. The lump is read and
 * kept cached as there (PngLumpDone), and the same checks stop on a bad
 * header; only damaged pixel data is no longer found here (it is when the
 * picture is drawn). MEASURED on the PiStorm, 2026-11-14 (the loading
 * screen's steps): decoding all of them took 2.1 of the start's 2.3 s --
 * textures 714 ms, sprites some 1.3 s. Doom64Tune=d: the full decode;
 * Doom64Tune=K: both, differences counted (Amiga_PNGReport). */
static unsigned long info_checked, info_bad;

void Amiga_PNGInfo(int lump, int alpha, int *w, int *h, int *offset)
{
	static int decode = -1;
	byte *png, *p, *end;
	unsigned long width = 0, height = 0;
	int ctype = -1, interlace = 0, ntrns = 0;
	int off0 = 0, off1 = 0;

	if (png_check < 0) {
		png_check = Amiga_Tune('K');
		png_old = Amiga_Tune('O');
	}
	if (decode < 0)
		decode = Amiga_Tune('d');
	if (decode) {
		Z_Free(I_PNGReadData(lump, true, true, alpha, w, h, offset, 0));
		return;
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
			ctype = data[9];
			interlace = data[12];
		} else if (!memcmp(type, "tRNS", 4)) {
			ntrns = (ctype == 3) ? (int) (len > 256 ? 256 : len) : 1;
		} else if (!memcmp(type, "grAb", 4) && len >= 8) {
			off0 = (int) BE32(data);
			off1 = (int) BE32(data + 4);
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
	if (ctype != 0 && ctype != 2 && ctype != 3 && ctype != 4 && ctype != 6)
		I_Error("I_PNGReadData: %s has colour type %d", lumpinfo[lump].name, ctype);
	if (w)
		*w = (int) width;
	if (h)
		*h = (int) height;
	if (offset) {
		offset[0] = off0;
		offset[1] = off1;
	}
	PngLumpDone(png, !png_old);

	if (png_check) {
		int w2, h2, o2[2];

		Z_Free(I_PNGReadData(lump, true, true, alpha, &w2, &h2, o2, 0));
		info_checked++;
		if (w2 != (int) width || h2 != (int) height || (offset && (o2[0] != off0 || o2[1] != off1)))
			info_bad++;
	}
}

void Amiga_PNGReport(void)
{
	if (png_checked)
		I_Printf("[png] Doom64Tune=K: %lu pictures against upstream's decode, %lu different\n",
			 png_checked, png_bad);
	if (info_checked)
		I_Printf("[png] Doom64Tune=K: %lu sizes from the header against the decode, %lu different\n",
			 info_checked, info_bad);
	if (prefetch_checked)
		I_Printf("[wad] Doom64Tune=K: %lu lumps from the large reads against W_ReadLump, %lu different\n",
			 prefetch_checked, prefetch_bad);
	if (zlib_checked)
		I_Printf("[png] Doom64Tune=K: %lu streams inflated by zlib against stb, %lu different\n",
			 zlib_checked, zlib_bad);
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
