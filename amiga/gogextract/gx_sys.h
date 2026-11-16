/*
 * gx_sys.h -- GOGExtract: what the Inno Setup unpacker (gx_inno.c) asks of
 * the system it runs on. The Amiga program (gx_dos.c: dos.library) and the
 * host test (host_main.c: stdio) each supply these functions, so the parser
 * and the decoder are the same code on both.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */
#ifndef GX_SYS_H
#define GX_SYS_H

/* exactly 32 bits on the host (long is 64 bits there) and on the Amiga */
typedef unsigned int gx_u32;

/* the installer file, opened by the caller: read len bytes at the current
 * position (the count read, less at its end, -1 on an error); seek to an
 * absolute position (0 = done) */
long gx_in_read(void *buf, long len);
int gx_in_seek(gx_u32 pos);

/* the files written, by name in the destination drawer: open a new file
 * (NULL on an error), write all of len bytes (0 = done), close (0 = done),
 * delete (quietly, when there is none), rename (replacing a file of the new
 * name; 0 = done) */
void *gx_out_open(const char *name);
int gx_out_write(void *file, const void *buf, long len);
int gx_out_close(void *file);
void gx_out_delete(const char *name);
int gx_out_rename(const char *from, const char *to);

/* a file of the destination drawer read whole into memory from gx_alloc
 * (the caller frees it), its length in *len; NULL when it cannot be read
 * (gx_dls2sf2.c: DOOMSND.DLS, just unpacked) */
void *gx_out_load(const char *name, gx_u32 *len);

/* memory: NULL when there is not that much */
void *gx_alloc(gx_u32 size);
void gx_free(void *mem);

/* progress, called every few hundred KB unpacked: nonzero stops the work
 * (the user's Cancel) */
struct gx_progress;
int gx_report(const struct gx_progress *p);

#endif
