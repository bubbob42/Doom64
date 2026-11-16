/*
 * gx_ftp.h -- GOGExtract: zz_DOOMSND.SF2 onto an mt32-pi's SD card through
 * its embedded FTP server, paced, and the mt32-pi found on the network
 * (docs/concept-mt32pi-upload.md).
 *
 * The same code on the Amiga (bsdsocket.library) and on the host (BSD
 * sockets, for gmake gogextract-ftpcheck against tools/fake_mt32pi_ftp.py).
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */
#ifndef GX_FTP_H
#define GX_FTP_H

#include "gx_sys.h"

#define GX_FTP_OK        0
#define GX_FTP_NONET     1   /* no bsdsocket.library: no TCP/IP stack */
#define GX_FTP_NOTFOUND  2   /* no mt32-pi answered on the network */
#define GX_FTP_NOHOST    3   /* the address is not known */
#define GX_FTP_CONNECT   4   /* no connection to its FTP server */
#define GX_FTP_LOGIN     5   /* the login was refused */
#define GX_FTP_NODIR     6   /* no /SD/soundfonts */
#define GX_FTP_REFUSED   7   /* a command was refused */
#define GX_FTP_STALL     8   /* it took no data for 30 s */
#define GX_FTP_SIZE      9   /* the file on the card has another size */
#define GX_FTP_STOPPED   10  /* the user's Stop */
#define GX_FTP_LOST      11  /* the connection broke or a reply was missing */

#define GX_FTP_PH_FIND   1   /* done/total: addresses tried */
#define GX_FTP_PH_UPLOAD 2   /* done/total: bytes sent */

struct gx_ftp_progress {
	int phase;
	gx_u32 done, total;
	const char *where;          /* the address being tried / uploaded to */
};

/* nonzero stops the work (the user's Stop) */
typedef int (*gx_ftp_hook)(const struct gx_ftp_progress *p);

/* bsdsocket.library (the Amiga; the host: nothing to do); 0 when there is
 * no TCP/IP stack */
int gx_net_open(void);
void gx_net_close(void);

/* an mt32-pi on the network: its name (mt32-pi) through the resolver,
 * else the own /24, port 21's greeting; its address into addr ("a.b.c.d")
 * -- GX_FTP_OK or an error. The variable GOGExtractScan=<host:port,...>
 * replaces the search by those addresses (the tests). */
int gx_mt32_find(char *addr, int addr_size, gx_ftp_hook hook);

/* data as name into /SD/soundfonts of the mt32-pi at addr ("host[:port]"),
 * paced; *skipped is 1 when the same file (same size) was there already */
int gx_mt32_upload(const char *addr, const char *user, const char *pass, const char *name,
		   const unsigned char *data, gx_u32 len, gx_ftp_hook hook, int *skipped);

/* an error in words, and the server's last reply where there was one */
const char *gx_ftp_error(int err);
const char *gx_ftp_last_reply(void);

#endif
