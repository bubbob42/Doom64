/*
 * gx_inno.h -- GOGExtract: Doom 64's three game files out of the GOG
 * offline installer, a Windows Inno Setup program (setup_doom_64_*.exe).
 *
 * gx_scan() reads the installer's headers and finds DOOM64.WAD, DOOMSND.DLS
 * and Doom64.kpf in it; gx_extract() unpacks them into the destination
 * drawer (gx_out_* in gx_sys.h), each first under a temporary name and
 * checked, renamed only when all three are complete: a cancel or a failure
 * never leaves a half file under a real name.
 *
 * GOG's installers are "GOG Galaxy" ones: Inno Setup installs each file as
 * parts of up to 8 MB under hashed names into {tmp}, every part deflated
 * (zlib), and GOG's script joins them; the real name, the file's MD5 and
 * the part count are the arguments of the first part's BeforeInstall,
 * each part's sizes those of its AfterInstall. Plain Inno Setup files
 ("{app}\DOOM64.WAD") are read too.
 *
 * Written for this port from the format as innoextract (Daniel Scharrer,
 * zlib licence) reads it; LZMA and LZMA2 are Igor Pavlov's public-domain
 * LZMA SDK decoder (lzma/).
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */
#ifndef GX_INNO_H
#define GX_INNO_H

#include "gx_sys.h"

#define GX_FILES 3
#define GX_PARTS 16			/* parts of one file, at most */

/* results */
#define GX_OK           0
#define GX_E_READ       1	/* the installer could not be read */
#define GX_E_NOTINNO    2	/* not an Inno Setup installer */
#define GX_E_VERSION    3	/* an Inno Setup version this helper does not know */
#define GX_E_DAMAGED    4	/* a checksum is wrong: a damaged download */
#define GX_E_FORMAT     5	/* data that does not fit the format */
#define GX_E_NOTDOOM64  6	/* the installer does not hold Doom 64's files */
#define GX_E_PARTS      7	/* an installer in several parts (.bin files) */
#define GX_E_ENCRYPTED  8	/* the files are encrypted */
#define GX_E_METHOD     9	/* a compression this helper does not unpack */
#define GX_E_MEMORY    10	/* not enough memory */
#define GX_E_WRITE     11	/* a file could not be written */
#define GX_E_CHECKSUM  12	/* an unpacked file differs from its checksum */
#define GX_E_CANCEL    13	/* the user stopped it */

/* compression of the files' data */
#define GX_STORED 0
#define GX_ZLIB   1
#define GX_BZIP2  2
#define GX_LZMA1  3
#define GX_LZMA2  4

struct gx_part {
	gx_u32 location;		/* its data entry */
	gx_u32 chunk_offset;		/* the chunk, from the setup data's start */
	gx_u32 chunk_size;		/* packed bytes after the chunk's "zlb\x1a" */
	gx_u32 offset;			/* the part in the unpacked chunk */
	gx_u32 size;			/* ...its bytes there */
	gx_u32 unpacked;		/* ...and inflated (= size when not deflated) */
	unsigned char sha1[20];		/* of its bytes in the chunk */
	unsigned flags;			/* the data entry's flags */
	int deflated;			/* a GOG Galaxy part: zlib */
};

struct gx_file {
	const char *name;		/* "DOOM64.WAD" */
	int parts;			/* parts it is made of */
	int found;			/* ...of them found */
	struct gx_part part[GX_PARTS];
	gx_u32 size;			/* the whole file */
	int has_md5;
	unsigned char md5[16];		/* of the whole file (GOG Galaxy) */
};

struct gx_info {
	char version[65];		/* "Inno Setup Setup Data (5.6.2) (u)" */
	gx_u32 ver;			/* 0x05060200 */
	gx_u32 header_offset;		/* from the setup loader's table */
	gx_u32 data_offset;
	gx_u32 header_dict;		/* the headers' LZMA dictionary */
	int method;			/* GX_LZMA2 ... for the setup's files */
	int galaxy;			/* GOG Galaxy parts */
	gx_u32 file_entries, data_entries;
	struct gx_file file[GX_FILES];
	gx_u32 dict;			/* the files' LZMA dictionary (largest) */
	gx_u32 dict_alloc;		/* what gx_extract allocates for it */
	gx_u32 work;			/* bytes unpacked from the chunks (progress) */
	gx_u32 skipped;			/* of them: data before/between the files */
	gx_u32 bytes;			/* the three files together */
	int chunks;			/* chunks unpacked */
};

#define GX_PH_SKIP 1			/* unpacking what comes before a file */
#define GX_PH_FILE 2			/* unpacking and writing a file */

struct gx_progress {
	int phase;
	const char *name;		/* the file being written, or the next */
	gx_u32 done, total;		/* of gx_info.work */
	gx_u32 file_done, file_size;	/* the file's bytes written, of */
};

/* the installer must be open for gx_in_read/gx_in_seek */
int gx_scan(struct gx_info *info);
int gx_extract(struct gx_info *info);

/* the result in words, for a requester or the Shell */
const char *gx_error(int err);

#endif
