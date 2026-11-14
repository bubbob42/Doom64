/*
 * gx_inno.c -- GOGExtract: the Inno Setup format, as far as Doom 64's three
 * files need it (see gx_inno.h): where they are. gx_unpack.c takes them
 * out.
 *
 * The installer is a Windows program with the setup data appended:
 *
 *   PE resource RCDATA 11111   the setup loader's offset table: where the
 *                              headers and the files' data start (CRC32)
 *   header offset              a 64-byte version string, then two blocks:
 *     block 1                  the setup header and the entries (languages,
 *                              messages ... files: a file's name, its
 *                              BeforeInstall/AfterInstall calls and the
 *                              index of its data entry)
 *     block 2                  the data entries: chunk, offset in the
 *                              unpacked chunk, size, SHA-1, flags
 *   data offset + chunk offset "zlb\x1a", then the chunk: LZMA or LZMA2
 *                              (with solid compression, many files in one
 *                              chunk, one after the other)
 *
 * A block is a 9-byte head (CRC32, stored size, compressed?) and its data in
 * pieces of 4096 bytes, each after its CRC32; compressed blocks are LZMA
 * (5 bytes of properties, then the raw stream).
 *
 * Only the data versions 5.5.0 to 6.1.0 in their Unicode build are read --
 * the GOG installers of the remaster are 5.6.2 (u). Each entry's layout is
 * the one innoextract 1.9 reads for these versions; the checksums (SHA-1 of
 * every part, Adler-32 of every inflated part, MD5 of every whole file)
 * catch anything this reading would get wrong.
 *
 * No 64-bit arithmetic: the installer is far below 4 GB, and the high
 * halves of the format's 64-bit fields must be zero.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include "gx_intern.h"
#include "lzma/LzmaDec.h"

#include <string.h>

#ifndef GX_TEST_NAMES
static const char *const wanted[GX_FILES] = { "DOOM64.WAD", "DOOMSND.DLS", "Doom64.kpf" };
#else
/* the host test (host_main.c) can ask for other files, to try the
 * decoders on chunks Doom 64's files do not use */
const char *wanted[GX_FILES] = { "DOOM64.WAD", "DOOMSND.DLS", "Doom64.kpf" };
#endif

#define V(a, b, c) (((gx_u32) (a) << 24) | ((gx_u32) (b) << 16) | ((gx_u32) (c) << 8))

/* the data versions read here: the string, and the version it stands for */
static const struct {
	const char *name;
	gx_u32 ver;
} versions[] = {
	{ "Inno Setup Setup Data (5.5.0) (u)", V(5, 5, 0) },
	{ "Inno Setup Setup Data (5.5.6) (u)", V(5, 5, 6) },
	{ "Inno Setup Setup Data (5.5.7) (u)", V(5, 5, 7) },
	{ "Inno Setup Setup Data (5.5.7) (U)", V(5, 5, 7) },
	{ "Inno Setup Setup Data (5.5.8) (u)", V(5, 5, 7) },
	{ "Inno Setup Setup Data (5.6.0) (u)", V(5, 6, 0) },
	{ "Inno Setup Setup Data (5.6.2) (u)", V(5, 6, 2) },
	{ "Inno Setup Setup Data (6.0.0) (u)", V(6, 0, 0) },
	{ "Inno Setup Setup Data (6.1.0) (u)", V(6, 1, 0) },
};

/* the headers' LZMA dictionary is allocated up to this size */
#define HEADER_DICT_MAX (8UL << 20)

static gx_u32 Get32(const unsigned char *p)
{
	return (gx_u32) p[0] | ((gx_u32) p[1] << 8) | ((gx_u32) p[2] << 16) | ((gx_u32) p[3] << 24);
}

static unsigned Get16(const unsigned char *p)
{
	return (unsigned) p[0] | ((unsigned) p[1] << 8);
}

static int UpCase(int c)
{
	return (c >= 'a' && c <= 'z') ? c - ('a' - 'A') : c;
}

/* equal but for the case of letters */
static int SameName(const char *a, const char *b)
{
	while (*a != '\0' && UpCase((unsigned char) *a) == UpCase((unsigned char) *b)) {
		a++;
		b++;
	}
	return *a == '\0' && *b == '\0';
}

/* ---- CRC-32 (the zip and PNG polynomial) --------------------------------- */

static gx_u32 crc_table[256];
static int crc_ready;

static gx_u32 Crc32(const unsigned char *p, gx_u32 n)
{
	gx_u32 c;
	unsigned i, k;

	if (!crc_ready) {
		for (i = 0; i < 256; i++) {
			c = i;
			for (k = 0; k < 8; k++)
				c = (c & 1) ? 0xedb88320UL ^ (c >> 1) : c >> 1;
			crc_table[i] = c;
		}
		crc_ready = 1;
	}
	c = 0xffffffffUL;
	while (n--)
		c = crc_table[(c ^ *p++) & 0xff] ^ (c >> 8);
	return c ^ 0xffffffffUL;
}

/* ---- the installer file ---------------------------------------------------- */

int gx_read_at(gx_u32 pos, void *buf, long len)
{
	if (gx_in_seek(pos) != 0)
		return GX_E_READ;
	if (gx_in_read(buf, len) != len)
		return GX_E_READ;
	return GX_OK;
}

/* the LZMA SDK's allocator: ours */
static void *SzAlloc(ISzAllocPtr p, size_t size)
{
	(void) p;
	return gx_alloc((gx_u32) size);
}

static void SzFree(ISzAllocPtr p, void *address)
{
	(void) p;
	if (address != NULL)
		gx_free(address);
}

const ISzAlloc gx_sz_alloc = { SzAlloc, SzFree };

/* ---- the setup loader's offset table --------------------------------------- */

/* the resource directory entry for id (~0: the first) in the directory at
 * dir; its offset field */
static int ResEntry(gx_u32 dir, gx_u32 id, gx_u32 *off)
{
	unsigned char h[16], e[8];
	unsigned n, i;
	int err;

	if ((err = gx_read_at(dir, h, 16)) != GX_OK)
		return err;
	n = Get16(h + 12) + Get16(h + 14);
	if (n > 1024)
		return GX_E_NOTINNO;
	for (i = 0; i < n; i++) {
		if ((err = gx_read_at(dir + 16 + 8 * i, e, 8)) != GX_OK)
			return err;
		if (id == 0xffffffffUL || (!(e[3] & 0x80) && Get32(e) == id)) {
			*off = Get32(e + 4);
			return GX_OK;
		}
	}
	return GX_E_NOTINNO;
}

/* the file position of a PE image's virtual address (rva) */
static int RvaPos(const unsigned char *sect, unsigned nsect, gx_u32 rva, gx_u32 *pos)
{
	unsigned i;

	for (i = 0; i < nsect; i++) {
		const unsigned char *s = sect + 40 * i;
		gx_u32 va = Get32(s + 12), raw_size = Get32(s + 16), raw = Get32(s + 20);

		if (rva >= va && rva - va < raw_size) {
			*pos = raw + (rva - va);
			return GX_OK;
		}
	}
	return GX_E_NOTINNO;
}

/* the file position of the offset table: the PE resource RCDATA (10) 11111,
 * where Inno Setup 5.1.5 and later keep it */
static int FindOffsetTable(gx_u32 *pos)
{
	static unsigned char sect[96 * 40];
	unsigned char mz[64], pe[24], opt[240], d[8];
	gx_u32 pe_at, opt_size, dd, base, off;
	unsigned nsect;
	int err;

	if ((err = gx_read_at(0, mz, 64)) != GX_OK)
		return err;
	if (mz[0] != 'M' || mz[1] != 'Z')
		return GX_E_NOTINNO;
	pe_at = Get32(mz + 0x3c);
	if (gx_read_at(pe_at, pe, 24) != GX_OK || memcmp(pe, "PE\0\0", 4) != 0)
		return GX_E_NOTINNO;
	nsect = Get16(pe + 6);
	opt_size = Get16(pe + 20);
	if (nsect == 0 || nsect > 96 || opt_size < 96 || opt_size > sizeof(opt))
		return GX_E_NOTINNO;
	if ((err = gx_read_at(pe_at + 24, opt, (long) opt_size)) != GX_OK)
		return err;
	if (Get16(opt) == 0x10b)
		dd = 96;		/* PE32: the data directories */
	else if (Get16(opt) == 0x20b)
		dd = 112;		/* PE32+ */
	else
		return GX_E_NOTINNO;
	if (dd + 24 > opt_size || Get32(opt + dd - 4) < 3)
		return GX_E_NOTINNO;
	if ((err = gx_read_at(pe_at + 24 + opt_size, sect, 40L * nsect)) != GX_OK)
		return err;
	/* the resource directory (data directory 2) */
	if (RvaPos(sect, nsect, Get32(opt + dd + 16), &base) != GX_OK)
		return GX_E_NOTINNO;
	/* type RCDATA, name 11111, the first language: subdirectories, then the
	 * data entry (RVA, size) */
	if (ResEntry(base, 10, &off) != GX_OK || !(off & 0x80000000UL))
		return GX_E_NOTINNO;
	if (ResEntry(base + (off & 0x7fffffffUL), 11111, &off) != GX_OK || !(off & 0x80000000UL))
		return GX_E_NOTINNO;
	if (ResEntry(base + (off & 0x7fffffffUL), 0xffffffffUL, &off) != GX_OK || (off & 0x80000000UL))
		return GX_E_NOTINNO;
	if ((err = gx_read_at(base + off, d, 8)) != GX_OK)
		return err;
	if (Get32(d + 4) < 44)
		return GX_E_NOTINNO;
	return RvaPos(sect, nsect, Get32(d), pos);
}

/* the offset table (5.1.5 and later): magic, revision, -, the setup
 * program's offset, size and CRC, the headers' and the data's offsets, the
 * table's CRC */
static int ReadOffsets(struct gx_info *info)
{
	static const unsigned char magic1[12] = { 'r', 'D', 'l', 'P', 't', 'S', 0xcd, 0xe6, 0xd7, 0x7b, 0x0b, 0x2a };
	static const unsigned char magic2[12] = { 'n', 'S', '5', 'W', '7', 'd', 'T', 0x83, 0xaa, 0x1b, 0x0f, 0x6a };
	unsigned char t[44];
	gx_u32 pos;
	int err;

	if ((err = FindOffsetTable(&pos)) != GX_OK)
		return err;
	if ((err = gx_read_at(pos, t, 44)) != GX_OK)
		return err;
	if (memcmp(t, magic1, 12) != 0 && memcmp(t, magic2, 12) != 0)
		return GX_E_NOTINNO;
	if (Crc32(t, 40) != Get32(t + 40))
		return GX_E_DAMAGED;
	info->header_offset = Get32(t + 32);
	info->data_offset = Get32(t + 36);
	return GX_OK;
}

/* ---- a header block, read as a stream ---------------------------------------- */

struct hstream {
	gx_u32 pos;			/* the file position of the next stored byte */
	gx_u32 left;			/* stored bytes left in the block */
	unsigned char piece[4 + 4096];	/* the current piece: its CRC, its data */
	unsigned len, at;		/* bytes in the piece's data; the next one */
	int lzma;
	CLzmaDec dec;
	unsigned char *dic;
	gx_u32 dic_size;
	gx_u32 dict;			/* the stream's dictionary */
	gx_u32 out;			/* the next unread byte in dic */
};

/* the block's next piece, its CRC checked */
static int HsPiece(struct hstream *h)
{
	gx_u32 n;
	int err;

	if (h->left < 5)
		return GX_E_FORMAT;
	n = h->left - 4;
	if (n > 4096)
		n = 4096;
	if ((err = gx_read_at(h->pos, h->piece, (long) (4 + n))) != GX_OK)
		return err;
	if (Crc32(h->piece + 4, n) != Get32(h->piece))
		return GX_E_DAMAGED;
	h->pos += 4 + n;
	h->left -= 4 + n;
	h->len = (unsigned) n;
	h->at = 0;
	return GX_OK;
}

/* stored bytes, as they are in the block (an LZMA block's properties) */
static int HsRaw(struct hstream *h, unsigned char *dst, unsigned n)
{
	int err;

	while (n > 0) {
		if (h->at == h->len && (err = HsPiece(h)) != GX_OK)
			return err;
		*dst++ = h->piece[4 + h->at++];
		n--;
	}
	return GX_OK;
}

static void HsClose(struct hstream *h)
{
	if (h->lzma)
		LzmaDec_FreeProbs(&h->dec, &gx_sz_alloc);
	if (h->dic != NULL)
		gx_free(h->dic);
	h->dic = NULL;
	h->lzma = 0;
}

/* the block at pos; *next = the position after it */
static int HsOpen(struct hstream *h, gx_u32 pos, gx_u32 *next)
{
	unsigned char b[9], props[5];
	int err;

	memset(h, 0, sizeof(*h));
	if ((err = gx_read_at(pos, b, 9)) != GX_OK)
		return err;
	if (Crc32(b + 4, 5) != Get32(b))
		return GX_E_DAMAGED;
	h->pos = pos + 9;
	h->left = Get32(b + 4);
	*next = pos + 9 + h->left;
	if (*next < pos)
		return GX_E_FORMAT;
	if (b[8] == 0)
		return GX_OK;
	if ((err = HsRaw(h, props, 5)) != GX_OK)
		return err;
	LzmaDec_Construct(&h->dec);
	if (LzmaDec_AllocateProbs(&h->dec, props, 5, &gx_sz_alloc) != SZ_OK)
		return GX_E_FORMAT;
	h->lzma = 1;
	h->dict = h->dec.prop.dicSize;
	h->dic_size = h->dict < HEADER_DICT_MAX ? h->dict : HEADER_DICT_MAX;
	h->dic = gx_alloc(h->dic_size);
	if (h->dic == NULL) {
		HsClose(h);
		return GX_E_MEMORY;
	}
	h->dec.dic = h->dic;
	h->dec.dicBufSize = h->dic_size;
	LzmaDec_Init(&h->dec);
	return GX_OK;
}

/* n bytes of the block's data into dst (NULL: passed over) */
static int HsRead(struct hstream *h, unsigned char *dst, gx_u32 n)
{
	gx_u32 k;
	SizeT in_len, before;
	ELzmaStatus status;
	int err;

	while (n > 0) {
		if (!h->lzma) {
			if (h->at == h->len && (err = HsPiece(h)) != GX_OK)
				return err;
			k = h->len - h->at;
			if (k > n)
				k = n;
			if (dst != NULL) {
				memcpy(dst, h->piece + 4 + h->at, k);
				dst += k;
			}
			h->at += (unsigned) k;
			n -= k;
			continue;
		}
		if (h->out == h->dec.dicPos) {
			if (h->dec.dicPos == h->dic_size) {
				/* a dictionary smaller than the stream's may not wrap:
				 * the decoder would reach back past its start */
				if (h->dic_size < h->dict)
					return GX_E_MEMORY;
				h->dec.dicPos = 0;
				h->out = 0;
			}
			before = h->dec.dicPos;
			in_len = h->len - h->at;
			if (LzmaDec_DecodeToDic(&h->dec, h->dic_size, h->piece + 4 + h->at, &in_len,
						LZMA_FINISH_ANY, &status) != SZ_OK)
				return GX_E_DAMAGED;
			h->at += (unsigned) in_len;
			if (h->dec.dicPos == before) {
				if (status == LZMA_STATUS_FINISHED_WITH_MARK)
					return GX_E_FORMAT;
				if (h->at == h->len) {
					if ((err = HsPiece(h)) != GX_OK)
						return err;
				} else if (in_len == 0) {
					return GX_E_FORMAT;
				}
			}
			continue;
		}
		k = (gx_u32) h->dec.dicPos - h->out;
		if (k > n)
			k = n;
		if (dst != NULL) {
			memcpy(dst, h->dic + h->out, k);
			dst += k;
		}
		h->out += k;
		n -= k;
	}
	return GX_OK;
}

static int HsU32(struct hstream *h, gx_u32 *v)
{
	unsigned char b[4];
	int err;

	if ((err = HsRead(h, b, 4)) != GX_OK)
		return err;
	*v = Get32(b);
	return GX_OK;
}

/* count strings (a 32-bit length in bytes, then the bytes) passed over */
static int HsStrings(struct hstream *h, int count)
{
	gx_u32 len;
	int err;

	while (count-- > 0) {
		if ((err = HsU32(h, &len)) != GX_OK)
			return err;
		if (len > 0x1000000UL)
			return GX_E_FORMAT;
		if ((err = HsRead(h, NULL, len)) != GX_OK)
			return err;
	}
	return GX_OK;
}

/* a string (UTF-16LE) as ASCII into buf, other characters as '\177'; a
 * string too long for buf is passed over and comes back empty */
static int HsText(struct hstream *h, char *buf, unsigned size)
{
	static unsigned char s[2 * 400];
	gx_u32 len, i;
	int err;

	buf[0] = '\0';
	if ((err = HsU32(h, &len)) != GX_OK)
		return err;
	if (len > 0x1000000UL)
		return GX_E_FORMAT;
	if (len > sizeof(s) || len / 2 >= size)
		return HsRead(h, NULL, len);
	if ((err = HsRead(h, s, len)) != GX_OK)
		return err;
	for (i = 0; i < len / 2; i++) {
		unsigned c = Get16(s + 2 * i);

		buf[i] = (char) (c >= 1 && c < 127 ? c : 127);
	}
	buf[i] = '\0';
	return GX_OK;
}

/* ---- GOG Galaxy's install calls ---------------------------------------------- */

#define ARGS    3
#define ARG_LEN 280

/* "name(arg, 'arg', ...)": the number of arguments (up to ARGS kept,
 * quotes removed, '' read as '), or -1 when s is no call of name */
static int ParseCall(const char *s, const char *name, char args[ARGS][ARG_LEN])
{
	size_t n = strlen(name);
	int count = 0;
	unsigned k;

	while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')
		s++;
	if (strncmp(s, name, n) != 0)
		return -1;
	s += n;
	while (*s == ' ' || *s == '\t')
		s++;
	if (*s++ != '(')
		return -1;
	for (;;) {
		char *arg = count < ARGS ? args[count] : NULL;

		k = 0;
		while (*s == ' ' || *s == '\t')
			s++;
		if (*s == '\'') {
			for (s++;; s++) {
				if (*s == '\0')
					return -1;
				if (*s == '\'') {
					if (s[1] != '\'')
						break;
					s++;
				}
				if (arg != NULL && k < ARG_LEN - 1)
					arg[k++] = *s;
			}
			s++;
		} else {
			while (*s != '\0' && strchr(" \t\r\n(),'", *s) == NULL) {
				if (arg != NULL && k < ARG_LEN - 1)
					arg[k++] = *s;
				s++;
			}
		}
		if (arg != NULL)
			arg[k] = '\0';
		count++;
		while (*s == ' ' || *s == '\t')
			s++;
		if (*s == ')')
			return count;
		if (*s++ != ',')
			return -1;
	}
}

/* a decimal number; ~0 when it is none */
static gx_u32 Number(const char *s)
{
	gx_u32 v = 0;

	if (*s == '\0')
		return 0xffffffffUL;
	for (; *s != '\0'; s++) {
		if (*s < '0' || *s > '9' || v > 400000000UL)
			return 0xffffffffUL;
		v = v * 10 + (gx_u32) (*s - '0');
	}
	return v;
}

/* 32 hex digits into 16 bytes; 0 when they are not */
static int Hex16(const char *s, unsigned char *out)
{
	int i, v;

	if (strlen(s) != 32)
		return 0;
	for (i = 0; i < 32; i++) {
		int c = UpCase((unsigned char) s[i]);

		if (c >= '0' && c <= '9')
			v = c - '0';
		else if (c >= 'A' && c <= 'F')
			v = c - 'A' + 10;
		else
			return 0;
		if (i & 1)
			out[i / 2] = (unsigned char) (out[i / 2] | v);
		else
			out[i / 2] = (unsigned char) (v << 4);
	}
	return 1;
}

/* ---- the headers ------------------------------------------------------------ */

static int ReadVersion(struct gx_info *info)
{
	unsigned i;
	int err;

	if ((err = gx_read_at(info->header_offset, info->version, 64)) != GX_OK)
		return err;
	info->version[64] = '\0';
	for (i = 0; i < sizeof(versions) / sizeof(versions[0]); i++) {
		if (strcmp(info->version, versions[i].name) == 0) {
			info->ver = versions[i].ver;
			return GX_OK;
		}
	}
	/* keep a readable version string for the message */
	for (i = 0; info->version[i] != '\0'; i++) {
		if ((unsigned char) info->version[i] < 32 || (unsigned char) info->version[i] > 126) {
			info->version[i] = '\0';
			break;
		}
	}
	return strncmp(info->version, "Inno Setup", 10) == 0 ? GX_E_VERSION : GX_E_NOTINNO;
}

/* the setup header up to the entries */
static int ReadHeader(struct gx_info *info, struct hstream *h, gx_u32 cnt[16])
{
	gx_u32 v = info->ver, i, flags;
	unsigned char b[1];
	int nstr, err;

	/* the header's strings: application, directories, uninstaller, user
	 * info, readme/contact, uninstall key, CloseApplicationsFilter ... */
	nstr = 27;
	if (v >= V(5, 5, 6))
		nstr++;			/* SetupMutex */
	if (v >= V(5, 6, 1))
		nstr += 2;		/* ChangesEnvironment, ChangesAssociations */
	nstr += 4;			/* licence, info before, info after, compiled code */
	if ((err = HsStrings(h, nstr)) != GX_OK)
		return err;
	/* languages, messages, permissions, types, components, tasks,
	 * directories, files, data entries, icons, ini, registry, delete,
	 * uninstall delete, run, uninstall run */
	for (i = 0; i < 16; i++) {
		if ((err = HsU32(h, &cnt[i])) != GX_OK)
			return err;
		if (cnt[i] > 100000UL)
			return GX_E_FORMAT;
	}
	/* Windows versions 20, colours 8 (+ image colour before 5.5.7), the
	 * wizard style and size (6.0.0), the image alpha format (5.5.7),
	 * password SHA-1 20 + salt 8, extra disk space 8, slices per disk 4,
	 * uninstall log mode, dir exists warning, privileges required (+ the
	 * override flags, 5.7.0), language dialog, language detection */
	i = 20 + 8 + 20 + 8 + 8 + 4 + 1 + 1 + 1 + 2;
	if (v < V(5, 5, 7))
		i += 4;
	if (v >= V(6, 0, 0))
		i += 9;
	if (v >= V(5, 5, 7))
		i += 1;
	if (v >= V(5, 7, 0))
		i += 1;
	if ((err = HsRead(h, NULL, i)) != GX_OK)
		return err;
	if ((err = HsRead(h, b, 1)) != GX_OK)
		return err;
	info->method = b[0];
	/* architectures 2, dir/group page 2, uninstall display size 8, then the
	 * option flags: 44 for the Unicode builds of 5.5.0 and later, two more
	 * before 5.6.1, one more from 5.5.7, three more from 6.0.0 -- a byte
	 * for every 8, 3 bytes rounded up to 4 */
	flags = 44;
	if (v < V(5, 6, 1))
		flags += 2;
	if (v >= V(5, 5, 7))
		flags += 1;
	if (v >= V(6, 0, 0))
		flags += 3;
	flags = (flags + 7) / 8;
	if (flags == 3)
		flags = 4;
	return HsRead(h, NULL, 2 + 2 + 8 + flags);
}

/* the entries before the files, passed over */
static int SkipEntries(struct hstream *h, const gx_u32 cnt[16])
{
	/* languages: 10 strings, id, four font sizes, right-to-left;
	 * messages: name, text, language; permissions: one string;
	 * types: 4 strings, Windows versions, flags, type, size;
	 * components: 5 strings, disk space, level, used, versions, flags, size;
	 * tasks: 6 strings, level, used, versions, flags;
	 * directories: name + 6 condition strings, attributes, versions,
	 * permission, flags */
	static const unsigned char strings[7] = { 10, 2, 1, 4, 5, 6, 7 };
	static const unsigned char bytes[7] = { 21, 4, 0, 30, 42, 26, 27 };
	gx_u32 i;
	int t, err;

	for (t = 0; t < 7; t++)
		for (i = 0; i < cnt[t]; i++)
			if ((err = HsStrings(h, strings[t])) != GX_OK || (err = HsRead(h, NULL, bytes[t])) != GX_OK)
				return err;
	return GX_OK;
}

/* the file entries: the wanted files' parts and their data entries */
static int ReadFiles(struct gx_info *info, struct hstream *h, gx_u32 count)
{
	static char dest[ARG_LEN], after[ARG_LEN + 64], before[ARG_LEN + 64];
	static char args[ARGS][ARG_LEN];
	gx_u32 i, loc;
	int f, nb, na, cur, left, err;

	cur = -1;		/* the wanted file whose parts follow; -2 another */
	left = 0;		/* ...parts still to come */
	for (i = 0; i < count; i++) {
		/* source, destination, font name, assembly name, components,
		 * tasks, languages, check, AfterInstall, BeforeInstall; Windows
		 * versions; location; attributes, external size, permission,
		 * flags, type */
		if ((err = HsStrings(h, 1)) != GX_OK || (err = HsText(h, dest, sizeof(dest))) != GX_OK ||
		    (err = HsStrings(h, 6)) != GX_OK || (err = HsText(h, after, sizeof(after))) != GX_OK ||
		    (err = HsText(h, before, sizeof(before))) != GX_OK || (err = HsRead(h, NULL, 20)) != GX_OK ||
		    (err = HsU32(h, &loc)) != GX_OK || (err = HsRead(h, NULL, 19)) != GX_OK)
			return err;

		/* GOG Galaxy: the first part names the file, its MD5 and parts */
		nb = ParseCall(before, "before_install", args);
		if (nb < 0)
			nb = ParseCall(before, "before_install_dependency", args);
		if (nb >= 1) {
			cur = -2;
			left = nb >= 3 ? (int) Number(args[2]) : 1;
			if (left <= 0)
				left = 1;
			for (f = 0; f < GX_FILES && nb >= 2; f++) {
				struct gx_file *gf = &info->file[f];

				if (gf->parts == 0 && SameName(args[1], gf->name)) {
					if (left > GX_PARTS)
						return GX_E_FORMAT;
					cur = f;
					gf->parts = left;
					gf->found = 0;
					gf->has_md5 = Hex16(args[0], gf->md5);
					info->galaxy = 1;
				}
			}
		}
		/* each part: its MD5, its packed and unpacked sizes */
		na = ParseCall(after, "after_install", args);
		if (na < 0)
			na = ParseCall(after, "after_install_dependency", args);
		if (na >= 0 && left > 0) {
			left--;
			if (cur >= 0) {
				struct gx_file *gf = &info->file[cur];
				struct gx_part *p = &gf->part[gf->found++];

				if (na < 3 || loc >= info->data_entries || Number(args[2]) == 0xffffffffUL)
					return GX_E_FORMAT;
				p->location = loc;
				p->unpacked = Number(args[2]);
				p->deflated = 1;
			}
			if (left == 0)
				cur = -1;
		} else if (left > 0) {
			/* a file whose parts break off: it stays incomplete */
			left = 0;
			cur = -1;
		}
		if (na >= 0 || nb >= 0)
			continue;

		/* a plain Inno Setup file: "{app}\DOOM64.WAD" */
		if (loc >= info->data_entries)
			continue;
		for (f = 0; f < GX_FILES; f++) {
			struct gx_file *gf = &info->file[f];
			int same = strncmp(dest, "{app}\\", 6) == 0 && SameName(dest + 6, gf->name);

#ifdef GX_TEST_NAMES
			if (gf->name[0] == '{')
				same = SameName(dest, gf->name);	/* "{tmp}\..." */
#endif
			if (gf->parts == 0 && same) {
				gf->parts = 1;
				gf->found = 1;
				gf->part[0].location = loc;
				gf->part[0].deflated = 0;
			}
		}
	}
	for (f = 0; f < GX_FILES; f++) {
		if (info->file[f].parts == 0)
			return GX_E_NOTDOOM64;
		if (info->file[f].found != info->file[f].parts)
			return GX_E_FORMAT;
	}
	return GX_OK;
}

/* block 2: the data entries of the wanted files' parts */
static int ReadData(struct gx_info *info, struct hstream *h)
{
	unsigned char e[74];
	gx_u32 i, last;
	int f, k, err;

	last = 0;
	for (f = 0; f < GX_FILES; f++)
		for (k = 0; k < info->file[f].parts; k++)
			if (info->file[f].part[k].location > last)
				last = info->file[f].part[k].location;
	for (i = 0; i <= last; i++) {
		if ((err = HsRead(h, e, 74)) != GX_OK)
			return err;
		for (f = 0; f < GX_FILES; f++) {
			for (k = 0; k < info->file[f].parts; k++) {
				struct gx_part *p = &info->file[f].part[k];

				if (p->location != i)
					continue;
				/* first and last slice, chunk offset, file offset
				 * (64), size (64), chunk size (64), SHA-1, time (64),
				 * version (2 x 32), flags (16) */
				if (Get32(e) != 0 || Get32(e + 4) != 0)
					return GX_E_PARTS;
				if (Get32(e + 16) != 0 || Get32(e + 24) != 0 || Get32(e + 32) != 0)
					return GX_E_FORMAT;
				p->chunk_offset = Get32(e + 8);
				p->offset = Get32(e + 12);
				p->size = Get32(e + 20);
				p->chunk_size = Get32(e + 28);
				memcpy(p->sha1, e + 36, 20);
				p->flags = Get16(e + 72);
				if (!p->deflated)
					p->unpacked = p->size;
			}
		}
	}
	return GX_OK;
}

/* the compression and dictionary of a part's chunk */
static int ProbeChunk(struct gx_info *info, const struct gx_part *p, int *method, gx_u32 *dict)
{
	unsigned char b[9];
	int err;

	*method = (p->flags & DF_COMPRESSED) ? info->method : GX_STORED;
	*dict = 0;
	if (*method == GX_STORED)
		return GX_OK;		/* its "zlb\x1a" is checked when it is read */
	if (p->chunk_size < 6)
		return GX_E_FORMAT;
	if ((err = gx_read_at(info->data_offset + p->chunk_offset, b, 9)) != GX_OK)
		return err;
	if (memcmp(b, "zlb\x1a", 4) != 0)
		return GX_E_FORMAT;
	if (*method == GX_LZMA1) {
		*dict = Get32(b + 5);
	} else if (*method == GX_LZMA2) {
		if (b[4] > 40)
			return GX_E_FORMAT;
		*dict = b[4] == 40 ? 0xffffffffUL : (gx_u32) (2 | (b[4] & 1)) << (b[4] / 2 + 11);
	} else if (*method != GX_STORED) {
		return GX_E_METHOD;
	}
	return GX_OK;
}

/* every part of the chunk at chunk_offset, in the chunk's order: (file,
 * part) as file * GX_PARTS + part; their count, and the end of the last */
int gx_chunk_parts(const struct gx_info *info, gx_u32 chunk_offset, int *list, gx_u32 *end)
{
	int n = 0, f, k, i, x;

	*end = 0;
	for (f = 0; f < GX_FILES; f++) {
		for (k = 0; k < info->file[f].parts; k++) {
			const struct gx_part *p = &info->file[f].part[k];

			if (p->chunk_offset != chunk_offset)
				continue;
			x = f * GX_PARTS + k;
			for (i = n; i > 0; i--) {
				const struct gx_part *q = &info->file[list[i - 1] / GX_PARTS].part[list[i - 1] % GX_PARTS];

				if (q->offset <= p->offset)
					break;
				list[i] = list[i - 1];
			}
			list[i] = x;
			n++;
			if (p->offset + p->size > *end)
				*end = p->offset + p->size;
		}
	}
	return n;
}

int gx_scan(struct gx_info *info)
{
	struct hstream *h;
	int list[GX_FILES * GX_PARTS];
	gx_u32 cnt[16], next, end, dict, need;
	int f, k, i, n, method, err;

	memset(info, 0, sizeof(*info));
	for (f = 0; f < GX_FILES; f++)
		info->file[f].name = wanted[f];
	if ((err = ReadOffsets(info)) != GX_OK)
		return err;
	if (info->data_offset == 0)
		return GX_E_PARTS;
	if ((err = ReadVersion(info)) != GX_OK)
		return err;

	h = gx_alloc(sizeof(*h));
	if (h == NULL)
		return GX_E_MEMORY;
	err = HsOpen(h, info->header_offset + 64, &next);
	if (err == GX_OK) {
		info->header_dict = h->dict;
		err = ReadHeader(info, h, cnt);
	}
	if (err == GX_OK) {
		info->file_entries = cnt[7];
		info->data_entries = cnt[8];
		err = SkipEntries(h, cnt);
	}
	if (err == GX_OK)
		err = ReadFiles(info, h, cnt[7]);
	HsClose(h);
	if (err == GX_OK) {
		err = HsOpen(h, next, &next);
		if (err == GX_OK)
			err = ReadData(info, h);
		HsClose(h);
	}
	gx_free(h);
	if (err != GX_OK)
		return err;

	for (f = 0; f < GX_FILES; f++) {
		struct gx_file *gf = &info->file[f];

		for (k = 0; k < gf->parts; k++) {
			const struct gx_part *p = &gf->part[k];

			if (p->flags & DF_ENCRYPTED)
				return GX_E_ENCRYPTED;
			if (p->flags & DF_INSTRUCTION_FILTER)
				return GX_E_METHOD;
			/* the parts are written one after the other: they must
			 * come in the file's order */
			if (k > 0 && (p->chunk_offset < p[-1].chunk_offset ||
				      (p->chunk_offset == p[-1].chunk_offset && p->offset < p[-1].offset)))
				return GX_E_FORMAT;
			if (gf->size + p->unpacked < gf->size)
				return GX_E_FORMAT;
			gf->size += p->unpacked;
		}
		info->bytes += gf->size;
	}

	/* the chunks: the work, the dictionary, what comes before the files */
	for (f = 0; f < GX_FILES; f++) {
		for (k = 0; k < info->file[f].parts; k++) {
			const struct gx_part *p = &info->file[f].part[k];

			/* each chunk once, at its first part */
			n = gx_chunk_parts(info, p->chunk_offset, list, &end);
			if (list[0] != f * GX_PARTS + k)
				continue;
			for (i = 1; i < n; i++) {
				const struct gx_part *a = &info->file[list[i - 1] / GX_PARTS].part[list[i - 1] % GX_PARTS];
				const struct gx_part *b = &info->file[list[i] / GX_PARTS].part[list[i] % GX_PARTS];

				if (b->offset < a->offset + a->size)
					return GX_E_FORMAT;	/* parts that overlap */
			}
			if ((err = ProbeChunk(info, p, &method, &dict)) != GX_OK)
				return err;
			info->chunks++;
			info->work += end;
			for (i = 0; i < n; i++)
				info->skipped += info->file[list[i] / GX_PARTS].part[list[i] % GX_PARTS].size;
			if (dict > info->dict)
				info->dict = dict;
			/* the dictionary need not be larger than what is unpacked */
			need = method == GX_STORED ? 0 : (dict < end ? dict : end);
			if (need > info->dict_alloc)
				info->dict_alloc = need;
		}
	}
	info->skipped = info->work - info->skipped;
	return GX_OK;
}

const char *gx_error(int err)
{
	switch (err) {
	case GX_OK:
		return "Done.";
	case GX_E_READ:
		return "The installer could not be read.";
	case GX_E_NOTINNO:
		return "This is not a GOG installer (Inno Setup).";
	case GX_E_VERSION:
		return "This installer was made with an Inno Setup version GOGExtract does not know.";
	case GX_E_DAMAGED:
		return "The installer is damaged (a checksum is wrong): download it again.";
	case GX_E_FORMAT:
		return "The installer holds data GOGExtract does not understand.";
	case GX_E_NOTDOOM64:
		return "This installer does not hold DOOM 64's files (DOOM64.WAD, DOOMSND.DLS, Doom64.kpf).";
	case GX_E_PARTS:
		return "This installer comes in several parts (.bin files); GOGExtract reads one-file installers.";
	case GX_E_ENCRYPTED:
		return "The installer's files are encrypted.";
	case GX_E_METHOD:
		return "The installer's files are packed in a way GOGExtract does not unpack.";
	case GX_E_MEMORY:
		return "There is not enough memory.";
	case GX_E_WRITE:
		return "A file could not be written (is the disk full or write-protected?).";
	case GX_E_CHECKSUM:
		return "An unpacked file does not match its checksum: the installer is damaged.";
	case GX_E_CANCEL:
		return "Stopped; nothing was kept.";
	}
	return "Unknown error.";
}
