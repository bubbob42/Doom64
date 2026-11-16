/*
 * gx_dos.h -- GOGExtract on AmigaDOS: the system side of gx_inno.c
 * (gx_sys.h on dos.library) and the whole job -- open the installer, check
 * the drawer and its free space, read the headers, unpack -- for the window
 * and the Shell alike.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */
#ifndef GX_DOS_H
#define GX_DOS_H

#include <exec/types.h>

#include "gx_inno.h"

/* results beyond gx_inno.h's */
#define GX_E_NOSETUP  30	/* the installer file could not be opened */
#define GX_E_NODEST   31	/* the drawer is not there */
#define GX_E_NOSPACE  32	/* not enough room in the drawer */
#define GX_E_NONAME   33	/* no installer or no drawer given */
#define GX_E_NOSETUPIN 34	/* a drawer given as the installer holds none */

/* the progress, while gx_job runs: nonzero stops it */
typedef int (*gx_progress_hook)(const struct gx_progress *p);

/* the whole job; setup may name the drawer that holds the installer
 * (setup_doom_64*.exe). msg gets a sentence for the user (the result, with
 * the file and the DOS error where there is one) */
int gx_job(CONST_STRPTR setup, CONST_STRPTR dest, gx_progress_hook hook, char *msg, ULONG msg_size);
/* SF2: gx_job also makes zz_DOOMSND.SF2 (an mt32-pi's SoundFont of
 * DOOMSND.DLS, gx_dls2sf2.c) after the three files */
void gx_set_sf2(int on);
/* DLS: only that, from a DOOMSND.DLS already there (dest: its drawer
 * when NULL); 0 done */
int gx_sf2_job(CONST_STRPTR dls, CONST_STRPTR dest, gx_progress_hook hook, char *msg, ULONG msg_size);

/* MT32PI: after zz_DOOMSND.SF2, the upload to an mt32-pi (gx_ftp.c): addr
 * its address ("host[:port]") or "AUTO" (or "") to search for it, NULL for
 * none; user/pass NULL for mt32-pi/mt32-pi */
void gx_set_upload(const char *addr, const char *user, const char *pass);
/* the last upload's GX_FTP_ result, -1 when there was none */
int gx_upload_result(void);
/* UPLOAD: only the upload of that file (as zz_DOOMSND.SF2); 0 done */
int gx_upload_job(CONST_STRPTR file, gx_progress_hook hook, char *msg, ULONG msg_size);

/* the progress phases of the upload (gx_progress.phase) */
#define GX_PH_FIND   10         /* looking for the mt32-pi: done/total addresses */
#define GX_PH_UPLOAD 11         /* sending: done/total bytes */

/* the three files' bytes, as the last gx_job found them */
ULONG gx_last_bytes(void);

/* the Shell's return code for a result: 0 done, 5 stopped, 10 the
 * installer cannot be used, 20 a failure of the system (memory, disk) */
LONG gx_rc(int err);

/* bytes as "14.4 MB" */
void gx_megabytes(char *buf, ULONG bytes);

/* text appended to buf (size bytes in all), cut to fit; a number */
void gx_cat(char *buf, ULONG size, const char *s);
void gx_catnum(char *buf, ULONG size, ULONG n);

#endif
