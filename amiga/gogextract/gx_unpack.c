/*
 * gx_unpack.c -- GOGExtract: the wanted files out of their chunks (see
 * gx_inno.h); gx_inno.c has read where they are.
 *
 * A chunk is read as a stream of bytes (struct source): stored, or LZMA or
 * LZMA2 decoded into a dictionary of the stream's size -- or smaller, the
 * chunk's bytes up to its last wanted part, where it then never wraps
 * (GOG's DOOM 64 installer stores its game files' parts: no dictionary
 * there at all). A part's bytes
 * are taken from that stream as they are -- or through the zlib decoder
 * for a GOG Galaxy part -- into the file's temporary name, through the
 * checksums: the part's SHA-1, the Adler-32 of an inflated part (the
 * decoder's), the whole file's MD5.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include "gx_intern.h"
#include "gx_sha1.h"
#include "gx_md5.h"
#include "gx_inflate.h"
#include "lzma/LzmaDec.h"
#include "lzma/Lzma2Dec.h"

#include <string.h>

#define TMP_SUFFIX ".part"

/* input read in pieces of IN_SIZE, output taken (and the progress
 * reported) every OUT_STEP bytes */
#define IN_SIZE  (64UL << 10)
#define OUT_STEP (64UL << 10)

/* ---- a chunk, unpacked as a stream of bytes ------------------------------------ */

struct unpack;

struct source {
	struct gx_inbuf in;		/* first: the inflater's view */
	struct unpack *u;
	int method;
	CLzmaDec dec1;
	CLzma2Dec dec2;
	CLzmaDec *dec;			/* NULL: stored */
	unsigned char *dic;
	gx_u32 dic_size;
	unsigned char *ibuf;		/* packed input */
	gx_u32 ileft, ilen, iat;
	const unsigned char *cur, *stop; /* unpacked bytes not yet taken */
	gx_u32 pos;			/* the chunk position of cur */
	gx_u32 limit;			/* nothing handed out beyond (a part's end) */
	gx_u32 end;			/* nothing unpacked beyond */
	struct gx_sha1 *sha;		/* the bytes taken, hashed */
	const unsigned char *mark;	/* ...up to here */
};

struct unpack {
	struct gx_info *info;
	struct gx_inflate *z;
	struct source src;
	void *out[GX_FILES];		/* open temporary files */
	struct gx_md5 md5[GX_FILES];
	gx_u32 written[GX_FILES];
	int cur;			/* the file being written, or the next */
	int writing;
	gx_u32 reported;		/* work of the chunks before */
	struct gx_progress prog;
};

/* the inflater's (or a copy's) progress through cur back into pos */
static void SrcSync(struct source *s)
{
	s->pos += (gx_u32) (s->in.next - s->cur);
	s->cur = s->in.next;
}

/* what may be taken now: up to the limit */
static void SrcExpose(struct source *s)
{
	gx_u32 n = (gx_u32) (s->stop - s->cur);

	if (n > s->limit - s->pos)
		n = s->limit - s->pos;
	s->in.next = s->cur;
	s->in.end = s->cur + n;
}

static void SrcHash(struct source *s)
{
	if (s->sha != NULL && s->cur > s->mark)
		gx_sha1_update(s->sha, s->mark, (gx_u32) (s->cur - s->mark));
	s->mark = s->cur;
}

static int Report(struct unpack *u)
{
	struct source *s = &u->src;
	const struct gx_file *gf = &u->info->file[u->cur];

	u->prog.phase = u->writing ? GX_PH_FILE : GX_PH_SKIP;
	u->prog.name = gf->name;
	u->prog.file_done = u->written[u->cur];
	u->prog.file_size = gf->size;
	u->prog.done = u->reported + s->pos + (gx_u32) (s->stop - s->cur);
	return gx_report(&u->prog) ? GX_E_CANCEL : GX_OK;
}

/* the next unpacked bytes (all before taken): cur..stop */
static int SrcFill(struct source *s)
{
	gx_u32 n, limit;
	SizeT len, before;
	ELzmaStatus status;
	SRes res;

	SrcHash(s);
	if (s->pos >= s->end)
		return GX_E_DAMAGED;	/* asked for more than the files need */
	if (s->dec == NULL) {
		n = s->end - s->pos;
		if (n > IN_SIZE)
			n = IN_SIZE;
		if (n > s->ileft)
			return GX_E_FORMAT;
		if (gx_in_read(s->ibuf, (long) n) != (long) n)
			return GX_E_READ;
		s->ileft -= n;
		s->cur = s->ibuf;
		s->stop = s->ibuf + n;
		s->mark = s->cur;
		return Report(s->u);
	}
	if (s->dec->dicPos == s->dic_size)
		s->dec->dicPos = 0;
	before = s->dec->dicPos;
	for (;;) {
		if (s->iat == s->ilen && s->ileft > 0) {
			s->ilen = s->ileft < IN_SIZE ? s->ileft : IN_SIZE;
			if (gx_in_read(s->ibuf, (long) s->ilen) != (long) s->ilen)
				return GX_E_READ;
			s->ileft -= s->ilen;
			s->iat = 0;
		}
		limit = (gx_u32) before + OUT_STEP;
		if (limit > s->dic_size)
			limit = s->dic_size;
		if (limit - before > s->end - s->pos)
			limit = (gx_u32) before + (s->end - s->pos);
		len = s->ilen - s->iat;
		if (s->method == GX_LZMA1)
			res = LzmaDec_DecodeToDic(s->dec, limit, s->ibuf + s->iat, &len, LZMA_FINISH_ANY, &status);
		else
			res = Lzma2Dec_DecodeToDic(&s->dec2, limit, s->ibuf + s->iat, &len, LZMA_FINISH_ANY, &status);
		if (res != SZ_OK)
			return GX_E_DAMAGED;
		s->iat += (gx_u32) len;
		if (s->dec->dicPos > before)
			break;
		/* nothing came: the stream ended, or its data did */
		if (status == LZMA_STATUS_FINISHED_WITH_MARK || (s->iat == s->ilen && s->ileft == 0) ||
		    (len == 0 && s->iat < s->ilen))
			return GX_E_DAMAGED;
	}
	s->cur = s->dic + before;
	s->stop = s->dic + s->dec->dicPos;
	s->mark = s->cur;
	return Report(s->u);
}

/* the inflater's refill */
static int SrcRefill(struct gx_inbuf *in)
{
	struct source *s = (struct source *) in;
	int err;

	SrcSync(s);
	if (s->pos >= s->limit)
		return GX_E_DAMAGED;	/* the part's data ran out */
	if (s->cur == s->stop && (err = SrcFill(s)) != GX_OK)
		return err;
	SrcExpose(s);
	return 0;
}

/* n bytes passed over */
static int SrcSkip(struct source *s, gx_u32 n)
{
	gx_u32 k;
	int err;

	SrcSync(s);
	while (n > 0) {
		if (s->cur == s->stop && (err = SrcFill(s)) != GX_OK)
			return err;
		k = (gx_u32) (s->stop - s->cur);
		if (k > n)
			k = n;
		s->cur += k;
		s->pos += k;
		n -= k;
	}
	s->in.next = s->cur;
	return GX_OK;
}

static int SrcOpen(struct source *s, struct gx_info *info, const struct gx_part *p, gx_u32 end)
{
	unsigned char head[5];
	SRes res;
	int err;

	s->method = (p->flags & DF_COMPRESSED) ? info->method : GX_STORED;
	s->dec = NULL;
	s->dic = NULL;
	s->ibuf = NULL;
	s->sha = NULL;
	s->pos = 0;
	s->end = end;
	s->limit = 0xffffffffUL;
	s->ilen = s->iat = 0;
	s->cur = s->stop = s->mark = NULL;
	s->in.next = s->in.end = NULL;
	s->in.refill = SrcRefill;
	LzmaDec_Construct(&s->dec1);
	Lzma2Dec_Construct(&s->dec2);
	if ((err = gx_read_at(info->data_offset + p->chunk_offset, head, 4)) != GX_OK)
		return err;
	if (memcmp(head, "zlb\x1a", 4) != 0)
		return GX_E_FORMAT;
	s->ileft = p->chunk_size;
	s->ibuf = gx_alloc(IN_SIZE);
	if (s->ibuf == NULL)
		return GX_E_MEMORY;
	if (s->method == GX_STORED)
		return GX_OK;

	/* the decoder: its properties, its probabilities, our dictionary */
	if (s->method == GX_LZMA1) {
		if (s->ileft < 5 || gx_in_read(head, 5) != 5)
			return GX_E_READ;
		s->ileft -= 5;
		if ((res = LzmaDec_AllocateProbs(&s->dec1, head, 5, &gx_sz_alloc)) != SZ_OK)
			return res == SZ_ERROR_MEM ? GX_E_MEMORY : GX_E_FORMAT;
		s->dec = &s->dec1;
	} else if (s->method == GX_LZMA2) {
		if (s->ileft < 1 || gx_in_read(head, 1) != 1)
			return GX_E_READ;
		s->ileft -= 1;
		if ((res = Lzma2Dec_AllocateProbs(&s->dec2, head[0], &gx_sz_alloc)) != SZ_OK)
			return res == SZ_ERROR_MEM ? GX_E_MEMORY : GX_E_FORMAT;
		s->dec = &s->dec2.decoder;
	} else {
		return GX_E_METHOD;
	}
	/* a dictionary smaller than the stream's is enough when nothing is
	 * unpacked beyond it: then it never wraps */
	s->dic_size = s->dec->prop.dicSize < end ? s->dec->prop.dicSize : end;
	s->dic = gx_alloc(s->dic_size);
	if (s->dic == NULL)
		return GX_E_MEMORY;
	s->dec->dic = s->dic;
	s->dec->dicBufSize = s->dic_size;
	if (s->method == GX_LZMA1)
		LzmaDec_Init(s->dec);
	else
		Lzma2Dec_Init(&s->dec2);
	return GX_OK;
}

static void SrcClose(struct source *s)
{
	if (s->dec != NULL) {
		s->dec->dic = NULL;
		LzmaDec_FreeProbs(s->dec, &gx_sz_alloc);
		s->dec = NULL;
	}
	if (s->dic != NULL)
		gx_free(s->dic);
	if (s->ibuf != NULL)
		gx_free(s->ibuf);
	s->dic = NULL;
	s->ibuf = NULL;
}

/* ---- the files ------------------------------------------------------------------ */

static void TmpName(char *buf, const char *name)
{
	strcpy(buf, name);
	strcat(buf, TMP_SUFFIX);
}

/* a file's bytes, in order */
static int WriteOut(void *ctx, const unsigned char *p, gx_u32 n)
{
	struct unpack *u = ctx;
	int f = u->cur;

	if (gx_out_write(u->out[f], p, (long) n) != 0)
		return GX_E_WRITE;
	gx_md5_update(&u->md5[f], p, n);
	u->written[f] += n;
	return GX_OK;
}

/* one part, at the chunk's current position */
static int UnpackPart(struct unpack *u, int f, int k)
{
	struct source *s = &u->src;
	struct gx_file *gf = &u->info->file[f];
	struct gx_part *p = &gf->part[k];
	struct gx_sha1 sha;
	unsigned char digest[20];
	gx_u32 n, got;
	int check, err;

	u->cur = f;
	u->writing = 0;
	if (p->offset < s->pos)
		return GX_E_FORMAT;
	if ((err = SrcSkip(s, p->offset - s->pos)) != GX_OK)
		return err;
	u->writing = 1;
	if (k == 0) {
		char tmp[64];

		TmpName(tmp, gf->name);
		u->out[f] = gx_out_open(tmp);
		if (u->out[f] == NULL)
			return GX_E_WRITE;
		gx_md5_init(&u->md5[f]);
		u->written[f] = 0;
	}
	/* the part's SHA-1 -- not for a deflated part of a file with an MD5:
	 * the inflater checks its structure, its length and the Adler-32 of
	 * what it unpacks, and the MD5 checks the whole file (measured on the
	 * host: the SHA-1 of DOOM 64's parts was 30% of the computing) */
	check = !p->deflated || !gf->has_md5;
	gx_sha1_init(&sha);
	s->sha = check ? &sha : NULL;
	s->mark = s->cur;
	s->limit = p->offset + p->size;
	SrcExpose(s);
	if (p->deflated) {
		err = gx_inflate(u->z, &s->in, WriteOut, u, &got);
		if (err == GX_OK && got != p->unpacked)
			err = GX_E_DAMAGED;
		SrcSync(s);
	} else {
		err = GX_OK;
		while (err == GX_OK && s->pos < s->limit) {
			if (s->cur == s->stop && (err = SrcFill(s)) != GX_OK)
				break;
			n = (gx_u32) (s->stop - s->cur);
			if (n > s->limit - s->pos)
				n = s->limit - s->pos;
			err = WriteOut(u, s->cur, n);
			s->cur += n;
			s->pos += n;
		}
		s->in.next = s->cur;
	}
	SrcHash(s);
	s->sha = NULL;
	s->limit = 0xffffffffUL;
	if (err != GX_OK)
		return err;
	/* the part's bytes all taken, and right */
	if (s->pos != p->offset + p->size)
		return GX_E_DAMAGED;
	gx_sha1_final(&sha, digest);
	if (check && memcmp(digest, p->sha1, 20) != 0)
		return GX_E_CHECKSUM;
	if (k == gf->parts - 1) {
		void *file = u->out[f];
		unsigned char md5[16];

		u->out[f] = NULL;
		if (gx_out_close(file) != 0)
			return GX_E_WRITE;
		gx_md5_final(&u->md5[f], md5);
		if (u->written[f] != gf->size || (gf->has_md5 && memcmp(md5, gf->md5, 16) != 0))
			return GX_E_CHECKSUM;
	}
	return GX_OK;
}

int gx_extract(struct gx_info *info)
{
	static struct unpack u;
	int list[GX_FILES * GX_PARTS];
	int done[GX_FILES][GX_PARTS];
	char tmp[64];
	gx_u32 end;
	int f, k, i, n, err;

	memset(&u, 0, sizeof(u));
	memset(done, 0, sizeof(done));
	u.info = info;
	u.src.u = &u;
	u.prog.total = info->work;
	err = GX_OK;
	if (info->galaxy) {
		u.z = gx_inflate_new();
		if (u.z == NULL)
			err = GX_E_MEMORY;
	}
	/* chunk by chunk in the installer's order (a seek backwards can be
	 * slow on a big file), each from its start to its last part's end */
	while (err == GX_OK) {
		const struct gx_part *next = NULL;

		for (f = 0; f < GX_FILES; f++) {
			for (k = 0; k < info->file[f].parts; k++) {
				const struct gx_part *p = &info->file[f].part[k];

				if (!done[f][k] && (next == NULL || p->chunk_offset < next->chunk_offset))
					next = p;
			}
		}
		if (next == NULL)
			break;
		n = gx_chunk_parts(info, next->chunk_offset, list, &end);
		err = SrcOpen(&u.src, info, &info->file[list[0] / GX_PARTS].part[list[0] % GX_PARTS], end);
		for (i = 0; i < n && err == GX_OK; i++) {
			done[list[i] / GX_PARTS][list[i] % GX_PARTS] = 1;
			err = UnpackPart(&u, list[i] / GX_PARTS, list[i] % GX_PARTS);
		}
		SrcClose(&u.src);
		u.reported += end;
	}
	gx_inflate_free(u.z);

	/* all three or none under their real names */
	for (f = 0; f < GX_FILES; f++) {
		if (u.out[f] != NULL) {
			gx_out_close(u.out[f]);
			u.out[f] = NULL;
		}
	}
	for (f = 0; f < GX_FILES; f++) {
		TmpName(tmp, info->file[f].name);
		if (err == GX_OK) {
			if (gx_out_rename(tmp, info->file[f].name) != 0)
				err = GX_E_WRITE;
		} else {
			gx_out_delete(tmp);
		}
	}
	return err;
}
