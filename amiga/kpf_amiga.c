/*
 * kpf_amiga.c -- Doom 64 for AmigaOS: the remaster's own strings.
 *
 * The remaster's MAPINFO names maps and story texts by key ("$map_name_01",
 * "$cluster_text_1"); the strings are in its package Doom64.kpf (a zip),
 * localization/loc_<language>.txt, lines of the form
 *
 *     key = "text with \n escapes"
 *
 * Amiga_Localize("$key") returns the player's own string from that file:
 * English, or the language the variable Doom64Lang names (english, german,
 * french, italian, spanish). Without the KPF, or for an unknown key, it
 * returns the key without the '$'.
 *
 * The file is read once: the zip's central directory from its end, the one
 * entry, inflated with stb_image's raw-deflate decoder. UTF-8 becomes
 * Latin-1 and is then reduced to ASCII for the game's fonts (umlauts as
 * ae/oe/ue, accents dropped); "\n" escapes become newlines (the story
 * screens split lines on them, in_stuff.c).
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include "doomdef.h"
#include "i_system.h"

#include <exec/types.h>
#include <dos/var.h>
#include <proto/dos.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

char *stbi_zlib_decode_noheader_malloc(const char *buffer, int len, int *outlen);

struct LocString {
	char *key;
	char *text;
};

static struct LocString *strings;
static int num_strings;
static int loaded;

static unsigned long Z32(const unsigned char *p)
{
	return (unsigned long) p[0] | ((unsigned long) p[1] << 8) | ((unsigned long) p[2] << 16) |
	       ((unsigned long) p[3] << 24);
}

static unsigned Z16(const unsigned char *p)
{
	return (unsigned) (p[0] | (p[1] << 8));
}

/* one file of the zip, inflated; NULL when absent */
static char *ZipRead(const char *zip, const char *name, int *outlen)
{
	FILE *f;
	long size, tail_at, cd_at;
	unsigned char *tail = NULL, *cd = NULL, lh[30];
	char *packed = NULL, *out = NULL;
	unsigned long cd_size, count, i, pos;
	int tail_len;

	f = fopen(zip, "rb");
	if (f == NULL)
		return NULL;
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	tail_len = size > 65557 ? 65557 : (int) size;
	tail_at = size - tail_len;
	tail = malloc(tail_len);
	if (tail == NULL || fseek(f, tail_at, SEEK_SET) != 0 ||
	    fread(tail, 1, tail_len, f) != (size_t) tail_len)
		goto out;
	/* the end-of-central-directory record, searched from the end */
	for (pos = tail_len - 22; (long) pos >= 0; pos--)
		if (Z32(tail + pos) == 0x06054b50UL)
			break;
	if ((long) pos < 0)
		goto out;
	count = Z16(tail + pos + 10);
	cd_size = Z32(tail + pos + 12);
	cd_at = (long) Z32(tail + pos + 16);
	cd = malloc(cd_size);
	if (cd == NULL || fseek(f, cd_at, SEEK_SET) != 0 || fread(cd, 1, cd_size, f) != cd_size)
		goto out;
	for (i = 0, pos = 0; i < count && pos + 46 <= cd_size; i++) {
		unsigned method = Z16(cd + pos + 10);
		unsigned long csize = Z32(cd + pos + 20), usize = Z32(cd + pos + 24);
		unsigned nlen = Z16(cd + pos + 28), xlen = Z16(cd + pos + 30), clen = Z16(cd + pos + 32);
		unsigned long lhoff = Z32(cd + pos + 42);

		if (nlen == strlen(name) && pos + 46 + nlen <= cd_size &&
		    memcmp(cd + pos + 46, name, nlen) == 0) {
			if (fseek(f, (long) lhoff, SEEK_SET) != 0 || fread(lh, 1, 30, f) != 30 ||
			    Z32(lh) != 0x04034b50UL)
				goto out;
			if (fseek(f, (long) (lhoff + 30 + Z16(lh + 26) + Z16(lh + 28)), SEEK_SET) != 0)
				goto out;
			packed = malloc(csize ? csize : 1);
			if (packed == NULL || fread(packed, 1, csize, f) != csize)
				goto out;
			if (method == 0) {
				out = packed;
				packed = NULL;
				*outlen = (int) csize;
			} else if (method == 8) {
				out = stbi_zlib_decode_noheader_malloc(packed, (int) csize, outlen);
			}
			(void) usize;
			goto out;
		}
		pos += 46 + nlen + xlen + clen;
	}
out:
	free(tail);
	free(cd);
	free(packed);
	fclose(f);
	return out;
}

/* UTF-8 -> what the game's fonts can show (ASCII) */
static void PutChar(char **d, unsigned long c)
{
	static const struct {
		unsigned long c;
		const char *s;
	} map[] = {
		{ 0xE4, "ae" }, { 0xF6, "oe" }, { 0xFC, "ue" }, { 0xC4, "Ae" }, { 0xD6, "Oe" },
		{ 0xDC, "Ue" }, { 0xDF, "ss" }, { 0x2018, "'" }, { 0x2019, "'" }, { 0x201A, "'" },
		{ 0x201C, "\"" }, { 0x201D, "\"" }, { 0x201E, "\"" }, { 0x2013, "-" }, { 0x2014, "-" },
		{ 0x2026, "..." }, { 0xA0, " " }
	};
	unsigned i;

	if (c < 0x80) {
		*(*d)++ = (char) c;
		return;
	}
	for (i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
		if (map[i].c == c) {
			const char *s = map[i].s;
			while (*s)
				*(*d)++ = *s++;
			return;
		}
	}
	/* Latin-1 letters with accents: the base letter */
	if (c >= 0xC0 && c <= 0xFF) {
		static const char base[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
		*(*d)++ = base[c - 0xC0];
		return;
	}
	*(*d)++ = '?';
}

static char *Unquote(const char *s, const char *end)
{
	char *out = malloc((end - s) * 3 + 1), *d = out;

	if (out == NULL)
		return NULL;
	while (s < end) {
		unsigned char c = (unsigned char) *s;

		if (c == '\\' && s + 1 < end) {
			s++;
			if (*s == 'n')
				*d++ = '\n';
			else
				*d++ = *s;
			s++;
		} else if (c < 0x80) {
			*d++ = (char) c;
			s++;
		} else {
			unsigned long u;
			int n;

			if ((c & 0xE0) == 0xC0) { u = c & 0x1F; n = 1; }
			else if ((c & 0xF0) == 0xE0) { u = c & 0x0F; n = 2; }
			else if ((c & 0xF8) == 0xF0) { u = c & 0x07; n = 3; }
			else { u = '?'; n = 0; }
			s++;
			while (n-- > 0 && s < end && ((unsigned char) *s & 0xC0) == 0x80)
				u = (u << 6) | ((unsigned char) *s++ & 0x3F);
			PutChar(&d, u);
		}
	}
	*d = 0;
	return out;
}

static void Load(void)
{
	char lang[32], file[64], *kpf, *text, *p, *end;
	int len = 0, cap = 0;

	loaded = 1;
	if (GetVar((CONST_STRPTR) "Doom64Lang", (STRPTR) lang, sizeof(lang), 0) <= 0)
		strcpy(lang, "english");
	kpf = I_FindDataFile("Doom64.kpf");
	if (kpf == NULL) {
		I_Printf("[kpf] no Doom64.kpf: map names and texts stay keys\n");
		return;
	}
	sprintf(file, "localization/loc_%s.txt", lang);
	text = ZipRead(kpf, file, &len);
	if (text == NULL && strcmp(lang, "english") != 0)
		text = ZipRead(kpf, "localization/loc_english.txt", &len);
	free(kpf);
	if (text == NULL) {
		I_Printf("[kpf] no %s in Doom64.kpf\n", file);
		return;
	}
	for (p = text, end = text + len; p < end;) {
		char *eol = memchr(p, '\n', end - p), *k, *ke, *q1, *q2;

		if (eol == NULL)
			eol = end;
		k = p;
		while (k < eol && (*k == ' ' || *k == '\t'))
			k++;
		ke = k;
		while (ke < eol && *ke != ' ' && *ke != '\t' && *ke != '=')
			ke++;
		q1 = memchr(ke, '"', eol - ke);
		q2 = NULL;
		if (q1 != NULL && ke > k && k[0] != '/') {
			for (q2 = q1 + 1; q2 < eol; q2++) {
				if (*q2 == '\\') {
					q2++;
					continue;
				}
				if (*q2 == '"')
					break;
			}
		}
		if (q1 != NULL && q2 != NULL && q2 < eol) {
			if (num_strings == cap) {
				cap = cap ? cap * 2 : 256;
				strings = realloc(strings, cap * sizeof(*strings));
				if (strings == NULL) {
					num_strings = 0;
					break;
				}
			}
			strings[num_strings].key = malloc(ke - k + 1);
			if (strings[num_strings].key != NULL) {
				memcpy(strings[num_strings].key, k, ke - k);
				strings[num_strings].key[ke - k] = 0;
				strings[num_strings].text = Unquote(q1 + 1, q2);
				if (strings[num_strings].text != NULL)
					num_strings++;
				else
					free(strings[num_strings].key);
			}
		}
		p = eol + 1;
	}
	free(text);
	I_Printf("[kpf] %d strings from Doom64.kpf (%s)\n", num_strings, lang);
}

const char *Amiga_Localize(const char *s)
{
	int i;

	if (s == NULL || s[0] != '$')
		return s;
	if (!loaded)
		Load();
	for (i = 0; i < num_strings; i++)
		if (!strcmp(strings[i].key, s + 1))
			return strings[i].text;
	return s + 1;
}
