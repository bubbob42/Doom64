/*
 * host_main.c -- GOGExtract's unpacker on the host (stdio), to check it
 * against innoextract's output byte for byte. Not part of the Amiga build.
 *
 *   gmake gogextract-host
 *   build/gogextract-host/gogextract <setup_doom_64_...exe> [<drawer>]
 *
 * Without a drawer it only reads the headers and prints what it found.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include "gx_inno.h"
#include "gx_dls2sf2.h"
#include "gx_ftp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static FILE *in_file;
static const char *out_dir;
static clock_t t0;

long gx_in_read(void *buf, long len)
{
	size_t n = fread(buf, 1, (size_t) len, in_file);

	if (n == 0 && ferror(in_file))
		return -1;
	return (long) n;
}

int gx_in_seek(gx_u32 pos)
{
	return fseek(in_file, (long) pos, SEEK_SET) != 0;
}

static void OutPath(char *buf, size_t size, const char *name)
{
	snprintf(buf, size, "%s/%s", out_dir, name);
}

void *gx_out_open(const char *name)
{
	char path[1024];

	OutPath(path, sizeof(path), name);
	return fopen(path, "wb");
}

int gx_out_write(void *file, const void *buf, long len)
{
	return fwrite(buf, 1, (size_t) len, (FILE *) file) != (size_t) len;
}

int gx_out_close(void *file)
{
	return fclose((FILE *) file) != 0;
}

void gx_out_delete(const char *name)
{
	char path[1024];

	OutPath(path, sizeof(path), name);
	remove(path);
}

int gx_out_rename(const char *from, const char *to)
{
	char a[1024], b[1024];

	OutPath(a, sizeof(a), from);
	OutPath(b, sizeof(b), to);
	return rename(a, b) != 0;
}

void *gx_alloc(gx_u32 size)
{
	return malloc(size);
}

void gx_free(void *mem)
{
	free(mem);
}

void *gx_out_load(const char *name, gx_u32 *len)
{
	char path[1024];
	FILE *f;
	long n;
	void *buf;

	OutPath(path, sizeof(path), name);
	f = fopen(path, "rb");
	if (f == NULL)
		return NULL;
	fseek(f, 0, SEEK_END);
	n = ftell(f);
	fseek(f, 0, SEEK_SET);
	buf = n > 0 ? malloc((size_t) n) : NULL;
	if (buf == NULL || fread(buf, 1, (size_t) n, f) != (size_t) n) {
		free(buf);
		fclose(f);
		return NULL;
	}
	fclose(f);
	*len = (gx_u32) n;
	return buf;
}

static int FtpProgress(const struct gx_ftp_progress *p)
{
	static int last = -1;
	int pct = p->total ? (int) ((double) p->done * 100.0 / p->total) : 0;

	if (pct / 10 != last) {
		last = pct / 10;
		printf("  %3d%%  %s %s %lu/%lu\n", pct, p->phase == GX_FTP_PH_FIND ? "looking at" : "uploading to",
		       p->where, (unsigned long) p->done, (unsigned long) p->total);
		fflush(stdout);
	}
	return 0;
}

int gx_report(const struct gx_progress *p)
{
	static int last = -1;
	int pct = p->total ? (int) ((double) p->done * 100.0 / p->total) : 0;

	if (pct != last && pct % 10 == 0) {
		last = pct;
		printf("  %3d%%  %s %s %lu/%lu  (%.1f s)\n", pct, p->phase == GX_PH_SKIP ? "before" : "writing",
		       p->name, (unsigned long) p->file_done, (unsigned long) p->file_size,
		       (double) (clock() - t0) / CLOCKS_PER_SEC);
		fflush(stdout);
	}
	return 0;
}

int main(int argc, char **argv)
{
	static const char *const methods[] = { "stored", "zlib", "bzip2", "lzma1", "lzma2" };
	struct gx_info info;
	int err, f;

	if (argc < 2) {
		fprintf(stderr, "usage: %s <setup.exe> [<drawer> [<name1> <name2> <name3>]]\n"
			"       %s --sf2 <drawer>   (its DOOMSND.DLS as " GX_SF2_NAME " there)\n", argv[0], argv[0]);
		return 20;
	}
	/* gx_ftp.c on the host, for gogextract-ftpcheck */
	if ((argc == 4 || argc == 3) && strcmp(argv[1], "--upload") == 0) {
		FILE *f = fopen(argv[2], "rb");
		long n;
		unsigned char *buf;
		int skipped = 0;
		const char *base = strrchr(argv[2], '/') ? strrchr(argv[2], '/') + 1 : argv[2];
		char found[64];

		if (f == NULL) {
			perror(argv[2]);
			return 20;
		}
		fseek(f, 0, SEEK_END);
		n = ftell(f);
		fseek(f, 0, SEEK_SET);
		buf = malloc((size_t) n);
		if (buf == NULL || fread(buf, 1, (size_t) n, f) != (size_t) n)
			return 20;
		fclose(f);
		if (argc == 3) {
			err = gx_mt32_find(found, sizeof(found), FtpProgress);
			printf("find        %s%s%s\n", gx_ftp_error(err), err == GX_FTP_OK ? ": " : "",
			       err == GX_FTP_OK ? found : "");
			if (err != GX_FTP_OK)
				return 20;
		} else {
			strncpy(found, argv[3], sizeof(found) - 1);
			found[sizeof(found) - 1] = 0;
		}
		t0 = clock();
		err = gx_mt32_upload(found, "mt32-pi", "mt32-pi", base, buf, (gx_u32) n, FtpProgress, &skipped);
		printf("upload      %s%s (last reply: %s)\n", gx_ftp_error(err), skipped ? " (the same file was there)" : "",
		       gx_ftp_last_reply());
		free(buf);
		return err == GX_FTP_OK ? 0 : 20;
	}
	/* gx_dls2sf2.c on the host, for gogextract-sf2check */
	if (argc == 3 && strcmp(argv[1], "--sf2") == 0) {
		struct gx_sf2_info si;

		out_dir = argv[2];
		err = gx_make_sf2("DOOMSND.DLS", &si);
		printf("sf2         %s: %d (%d presets, %d waves, %d sample headers, %d connections not converted)\n",
		       GX_SF2_NAME, err, si.presets, si.waves, si.samples, si.unconverted);
		return err == GX_SF2_OK ? 0 : 20;
	}
#ifdef GX_TEST_NAMES
	/* other files than Doom 64's, to try the other decoders */
	if (argc == 6) {
		extern const char *wanted[GX_FILES];

		wanted[0] = argv[3];
		wanted[1] = argv[4];
		wanted[2] = argv[5];
	}
#endif
	in_file = fopen(argv[1], "rb");
	if (in_file == NULL) {
		perror(argv[1]);
		return 20;
	}
	t0 = clock();
	err = gx_scan(&info);
	printf("version     %s\n", info.version);
	if (err != GX_OK) {
		printf("scan: %s\n", gx_error(err));
		return 20;
	}
	printf("offsets     header %lu, data %lu\n", (unsigned long) info.header_offset,
	       (unsigned long) info.data_offset);
	printf("headers     LZMA dictionary %lu\n", (unsigned long) info.header_dict);
	printf("entries     %lu files, %lu data entries\n", (unsigned long) info.file_entries,
	       (unsigned long) info.data_entries);
	printf("method      %s\n", info.method >= 0 && info.method <= 4 ? methods[info.method] : "?");
	printf("galaxy      %s\n", info.galaxy ? "yes (deflated parts)" : "no");
	for (f = 0; f < GX_FILES; f++) {
		const struct gx_file *gf = &info.file[f];
		int k, i;

		printf("%-11s %lu bytes in %d part(s), MD5 ", gf->name, (unsigned long) gf->size, gf->parts);
		for (i = 0; i < 16; i++)
			printf("%02x", gf->has_md5 ? gf->md5[i] : 0);
		printf("\n");
		for (k = 0; k < gf->parts; k++) {
			const struct gx_part *p = &gf->part[k];

			printf("  part %d: entry %lu, chunk at %lu (%lu packed), offset %lu, %lu -> %lu bytes, "
			       "flags $%04x\n", k, (unsigned long) p->location, (unsigned long) p->chunk_offset,
			       (unsigned long) p->chunk_size, (unsigned long) p->offset, (unsigned long) p->size,
			       (unsigned long) p->unpacked, p->flags);
		}
	}
	printf("chunks      %d; dictionary %lu, allocated %lu\n", info.chunks, (unsigned long) info.dict,
	       (unsigned long) info.dict_alloc);
	printf("work        %lu bytes unpacked, %lu of them before/between the files, %lu written\n",
	       (unsigned long) info.work, (unsigned long) info.skipped, (unsigned long) info.bytes);
	printf("scan        %.2f s\n", (double) (clock() - t0) / CLOCKS_PER_SEC);
	if (argc < 3)
		return 0;
	out_dir = argv[2];
	t0 = clock();
	err = gx_extract(&info);
	printf("extract     %s (%.1f s)\n", gx_error(err), (double) (clock() - t0) / CLOCKS_PER_SEC);
	fclose(in_file);
	return err == GX_OK ? 0 : 20;
}
