/*
 * gx_ftp.c -- GOGExtract: the upload to an mt32-pi and the search for it
 * (see gx_ftp.h and docs/concept-mt32pi-upload.md).
 *
 * mt32-pi's embedded FTP server, MEASURED 2026-11-16 on the user's v0.12.1:
 * no FEAT/APPE/REST (502); an unpaced 3.2 MB STOR stalls after 1.83 MB, one
 * paced to 32 KB/s in 4 KB pieces completes (11 minutes: the device takes
 * as little as ~2.5 KB/s, its SD writes); a session with LIST <path> ended
 * in a Guru Meditation, plain LIST after CWD is fine. So: only USER, PASS,
 * TYPE I, CWD, PASV, LIST, STOR, QUIT; the pace below; a piece not taken
 * within 30 s ends the upload.
 *
 * Every socket is non-blocking and every wait goes through (Wait)Select
 * with a time limit, so a silent device can never hang GOGExtract; the hook
 * is called at least every second and its Stop is honoured.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */
#include "gx_ftp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __amigaos__
#include <exec/types.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/bsdsocket.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <netinet/in.h>
#include <netdb.h>
#include <errno.h>

/* initialised: a tentative definition would let libnix pull an
 * auto-opening stub for this base (BoingDrop's netsock.c) */
struct Library *SocketBase = NULL;

typedef LONG sock_t;
#define CLOSESOCK(s)     CloseSocket(s)
#define SETNB(s, on)     do { LONG nb_ = (on); IoctlSocket((s), FIONBIO, (char *) &nb_); } while (0)
#define SELECT(n, r, w, t) WaitSelect((n), (r), (w), NULL, (t), NULL)
#define SOCKERR          Errno()
#define SEND(s, b, n)    send((s), (APTR) (b), (n), 0)
#define RECV(s, b, n)    recv((s), (APTR) (b), (n), 0)

static gx_u32 Ms(void)
{
	struct DateStamp ds;

	DateStamp(&ds);
	return (gx_u32) ((ds.ds_Days * 1440UL + ds.ds_Minute) * 60000UL + ds.ds_Tick * 20UL);
}

static void SleepMs(gx_u32 ms)
{
	if (ms >= 20)
		Delay(ms / 20);
}

static int GetEnv(const char *name, char *buf, int size)
{
	return GetVar((CONST_STRPTR) name, (STRPTR) buf, size, 0) > 0;
}
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>
#include <errno.h>

typedef int sock_t;
#define CLOSESOCK(s)     close(s)
#define SETNB(s, on)     do { int nb_ = (on); ioctl((s), FIONBIO, &nb_); } while (0)
#define SELECT(n, r, w, t) select((n), (r), (w), NULL, (t))
#define SOCKERR          errno
#define SEND(s, b, n)    send((s), (b), (n), 0)
#define RECV(s, b, n)    recv((s), (b), (n), 0)

static gx_u32 Ms(void)
{
	struct timeval tv;

	gettimeofday(&tv, NULL);
	return (gx_u32) (tv.tv_sec * 1000UL + tv.tv_usec / 1000);
}

static void SleepMs(gx_u32 ms)
{
	usleep(ms * 1000);
}

static int GetEnv(const char *name, char *buf, int size)
{
	const char *v = getenv(name);

	if (v == NULL || !*v)
		return 0;
	strncpy(buf, v, size - 1);
	buf[size - 1] = 0;
	return 1;
}
#endif

#define FTP_PORT       21
#define PACE_RATE      (32UL * 1024UL)  /* bytes a second at most */
#define PACE_PIECE     4096
#define STALL_MS       30000UL          /* a piece not taken: the end */
#define REPLY_MS       20000UL          /* a reply to a command */
#define END_REPLY_MS   90000UL          /* 226 after the last byte (SD writes) */
#define PROBE_BATCH    32
#define PROBE_CONNECT  1500UL
#define PROBE_GREET    1000UL

static char last_reply[160];

const char *gx_ftp_last_reply(void)
{
	return last_reply;
}

const char *gx_ftp_error(int err)
{
	switch (err) {
	case GX_FTP_OK: return "done";
	case GX_FTP_NONET: return "no TCP/IP stack is running (no bsdsocket.library)";
	case GX_FTP_NOTFOUND: return "no mt32-pi answered on the network (is ftp = on in its mt32-pi.cfg?)";
	case GX_FTP_NOHOST: return "that address is not known";
	case GX_FTP_CONNECT: return "its FTP server did not answer (is ftp = on in its mt32-pi.cfg?)";
	case GX_FTP_LOGIN: return "it refused the login";
	case GX_FTP_NODIR: return "it has no /SD/soundfonts drawer";
	case GX_FTP_REFUSED: return "it refused a command";
	case GX_FTP_STALL: return "it took no data for 30 seconds";
	case GX_FTP_SIZE: return "the file on its card has another size than sent";
	case GX_FTP_STOPPED: return "stopped";
	case GX_FTP_LOST: return "the connection broke";
	default: return "an unknown error";
	}
}

int gx_net_open(void)
{
#ifdef __amigaos__
	if (SocketBase == NULL)
		SocketBase = OpenLibrary((CONST_STRPTR) "bsdsocket.library", 4);
	return SocketBase != NULL;
#else
	return 1;
#endif
}

void gx_net_close(void)
{
#ifdef __amigaos__
	if (SocketBase != NULL)
		CloseLibrary(SocketBase);
	SocketBase = NULL;
#endif
}

/* "host[:port]" -> the address (network order) and the port */
static int Resolve(const char *spec, gx_u32 *ip, int *port)
{
	char host[96];
	int i = 0;
	struct hostent *he;
	gx_u32 a;

	*port = FTP_PORT;
	while (spec[i] && spec[i] != ':' && i < (int) sizeof(host) - 1) {
		host[i] = spec[i];
		i++;
	}
	host[i] = 0;
	if (spec[i] == ':')
		*port = atoi(spec + i + 1);
	if (!host[0] || *port <= 0 || *port > 65535)
		return 0;
	a = (gx_u32) inet_addr(host);
	if (a == (gx_u32) INADDR_NONE) {
		he = gethostbyname(host);
		if (he == NULL || he->h_addr_list[0] == NULL || he->h_length != 4)
			return 0;
		memcpy(&a, he->h_addr_list[0], 4);
	}
	*ip = a;
	return 1;
}

/* a number after out (not with sprintf: on the Amiga, amiga.lib's takes
 * %d and %u as 16 bits -- MEASURED 2026-11-16, "127.0.0.1:2121" came out as
 * "0.127.0.0:0") */
static void AddNum(char *out, unsigned long n)
{
	char d[12];
	int i = 0;

	out += strlen(out);
	do {
		d[i++] = (char) ('0' + n % 10);
		n /= 10;
	} while (n > 0);
	while (i > 0)
		*out++ = d[--i];
	*out = 0;
}

static void FmtIp(char *out, gx_u32 ip)
{
	const unsigned char *b = (const unsigned char *) &ip;
	int i;

	out[0] = 0;
	for (i = 0; i < 4; i++) {
		if (i > 0)
			strcat(out, ".");
		AddNum(out, b[i]);
	}
}

static void SetAddr(struct sockaddr_in *sa, gx_u32 ip, int port)
{
	memset(sa, 0, sizeof(*sa));
#ifdef __amigaos__
	sa->sin_len = sizeof(*sa);
#endif
	sa->sin_family = AF_INET;
	sa->sin_port = htons((unsigned short) port);
	sa->sin_addr.s_addr = ip;
}

/* a non-blocking socket connecting to ip:port (the connect under way) */
static sock_t StartConnect(gx_u32 ip, int port)
{
	struct sockaddr_in sa;
	sock_t s = socket(AF_INET, SOCK_STREAM, 0);

	if (s < 0)
		return -1;
	SETNB(s, 1);
	SetAddr(&sa, ip, port);
	if (connect(s, (struct sockaddr *) &sa, sizeof(sa)) < 0 && SOCKERR != EINPROGRESS) {
		CLOSESOCK(s);
		return -1;
	}
	return s;
}

/* readable (want_write 0) or writable within ms: 1, 0 on the time, -1 */
static int WaitSock(sock_t s, int want_write, gx_u32 ms)
{
	fd_set set;
	struct timeval tv;

	FD_ZERO(&set);
	FD_SET(s, &set);
	tv.tv_sec = ms / 1000;
	tv.tv_usec = (ms % 1000) * 1000;
	return SELECT(s + 1, want_write ? NULL : &set, want_write ? &set : NULL, &tv) > 0 ? 1 : 0;
}

static int ConnectedOk(sock_t s)
{
	int e = 0;
	socklen_t len = sizeof(e);

	if (getsockopt(s, SOL_SOCKET, SO_ERROR, (void *) &e, &len) < 0)
		return 0;
	return e == 0;
}

static sock_t Connect(gx_u32 ip, int port, gx_u32 ms)
{
	sock_t s = StartConnect(ip, port);

	if (s < 0)
		return -1;
	if (WaitSock(s, 1, ms) <= 0 || !ConnectedOk(s)) {
		CLOSESOCK(s);
		return -1;
	}
	return s;
}

/* all of n bytes within the stall time */
static int SendAll(sock_t s, const void *buf, gx_u32 n, gx_u32 ms)
{
	const char *p = buf;

	while (n > 0) {
		long k;

		if (WaitSock(s, 1, ms) <= 0)
			return 0;
		k = SEND(s, p, n);
		if (k < 0) {
			if (SOCKERR == EWOULDBLOCK)
				continue;
			return 0;
		}
		p += k;
		n -= (gx_u32) k;
	}
	return 1;
}

/* --- the control connection: reply lines --- */

struct ctl {
	sock_t s;
	char buf[1024];
	int have;
};

/* a line (without CR LF) within ms; 0 on the time or a break */
static int ReadLine(struct ctl *c, char *line, int size, gx_u32 ms)
{
	gx_u32 until = Ms() + ms;

	for (;;) {
		int i;

		for (i = 0; i < c->have; i++)
			if (c->buf[i] == '\n') {
				int n = i > 0 && c->buf[i - 1] == '\r' ? i - 1 : i;

				if (n > size - 1)
					n = size - 1;
				memcpy(line, c->buf, n);
				line[n] = 0;
				memmove(c->buf, c->buf + i + 1, c->have - i - 1);
				c->have -= i + 1;
				return 1;
			}
		if (c->have >= (int) sizeof(c->buf)) {
			c->have = 0;    /* a line beyond any reply: dropped */
		}
		{
			gx_u32 now = Ms();
			long k;

			if ((long) (until - now) <= 0)
				return 0;
			if (WaitSock(c->s, 0, until - now) <= 0)
				return 0;
			k = RECV(c->s, c->buf + c->have, sizeof(c->buf) - c->have);
			if (k <= 0)
				return 0;
			c->have += (int) k;
		}
	}
}

/* a whole reply (its last line "ddd "); its code, -1 when none came */
static int Reply(struct ctl *c, gx_u32 ms)
{
	char line[200];

	for (;;) {
		if (!ReadLine(c, line, sizeof(line), ms))
			return -1;
		if (strlen(line) >= 3 && line[0] >= '1' && line[0] <= '5' && line[3] != '-') {
			strncpy(last_reply, line, sizeof(last_reply) - 1);
			last_reply[sizeof(last_reply) - 1] = 0;
			return atoi(line);
		}
	}
}

static int Command(struct ctl *c, const char *cmd, const char *arg)
{
	char line[300];

	strcpy(line, cmd);
	if (arg != NULL) {
		strcat(line, " ");
		strncat(line, arg, sizeof(line) - strlen(line) - 3);
	}
	strcat(line, "\r\n");
	if (!SendAll(c->s, line, (gx_u32) strlen(line), REPLY_MS))
		return -1;
	return Reply(c, REPLY_MS);
}

/* PASV: the data connection, connected */
static sock_t Passive(struct ctl *c)
{
	int code = Command(c, "PASV", NULL), h[6], i;
	const char *p;
	gx_u32 ip;
	unsigned char *b = (unsigned char *) &ip;

	if (code != 227)
		return -1;
	p = strchr(last_reply, '(');
	if (p == NULL)
		return -1;
	p++;
	for (i = 0; i < 6; i++) {
		h[i] = atoi(p);
		while (*p >= '0' && *p <= '9')
			p++;
		if (i < 5 && *p++ != ',')
			return -1;
	}
	for (i = 0; i < 4; i++)
		b[i] = (unsigned char) h[i];
	return Connect(ip, h[4] * 256 + h[5], 10000UL);
}

/* LIST: the size of name in the current drawer, -1 when it is not there
 * (-2 on a failure) */
static long ListSize(struct ctl *c, const char *name)
{
	char data[4096], line[300];
	int have = 0, code;
	long size = -1;
	sock_t d = Passive(c);

	if (d < 0)
		return -2;
	code = Command(c, "LIST", NULL);
	if (code != 150 && code != 125) {
		CLOSESOCK(d);
		return -2;
	}
	for (;;) {
		long k;

		if (WaitSock(d, 0, REPLY_MS) <= 0)
			break;
		k = RECV(d, data + have, sizeof(data) - 1 - have);
		if (k <= 0)
			break;
		have += (int) k;
		if (have >= (int) sizeof(data) - 1)
			break;
	}
	CLOSESOCK(d);
	data[have] = 0;
	/* "date time size name" lines, as mt32-pi's server writes them */
	{
		char *p = data;

		while (*p) {
			char *e = strchr(p, '\n');
			int n;

			if (e == NULL)
				e = p + strlen(p);
			n = (int) (e - p);
			if (n > (int) sizeof(line) - 1)
				n = sizeof(line) - 1;
			memcpy(line, p, n);
			line[n] = 0;
			if (n > 0 && line[n - 1] == '\r')
				line[n - 1] = 0;
			{
				char f1[40], f2[40], f3[40];
				int off = 0;

				if (sscanf(line, "%39s %39s %39s %n", f1, f2, f3, &off) == 3 && off > 0 &&
				    strcmp(line + off, name) == 0 && f3[0] >= '0' && f3[0] <= '9')
					size = atol(f3);
			}
			p = *e ? e + 1 : e;
		}
	}
	if (Reply(c, REPLY_MS) != 226)
		return -2;
	return size;
}

int gx_mt32_upload(const char *addr, const char *user, const char *pass, const char *name,
		   const unsigned char *data, gx_u32 len, gx_ftp_hook hook, int *skipped)
{
	struct ctl c;
	struct gx_ftp_progress pr;
	gx_u32 ip, sent = 0, t0, last_hook = 0;
	int port, code, err = GX_FTP_OK;
	long have;
	sock_t d = -1;

	*skipped = 0;
	last_reply[0] = 0;
	if (!gx_net_open())
		return GX_FTP_NONET;
	if (!Resolve(addr, &ip, &port))
		return GX_FTP_NOHOST;
	memset(&c, 0, sizeof(c));
	c.s = Connect(ip, port, 10000UL);
	if (c.s < 0)
		return GX_FTP_CONNECT;
	pr.phase = GX_FTP_PH_UPLOAD;
	pr.done = 0;
	pr.total = len;
	pr.where = addr;
	if (Reply(&c, REPLY_MS) != 220) {
		err = GX_FTP_CONNECT;
		goto done;
	}
	code = Command(&c, "USER", user);
	if (code == 331)
		code = Command(&c, "PASS", pass);
	if (code != 230) {
		err = code < 0 ? GX_FTP_LOST : GX_FTP_LOGIN;
		goto done;
	}
	code = Command(&c, "TYPE", "I");
	if (code < 0) {
		err = GX_FTP_LOST;
		goto done;
	}
	code = Command(&c, "CWD", "/SD/soundfonts");
	if (code != 250) {
		err = code < 0 ? GX_FTP_LOST : GX_FTP_NODIR;
		goto done;
	}
	have = ListSize(&c, name);
	if (have == -2) {
		err = GX_FTP_LOST;
		goto done;
	}
	if (have == (long) len) {
		*skipped = 1;
		pr.done = len;
		if (hook != NULL)
			hook(&pr);
		goto bye;
	}
	d = Passive(&c);
	if (d < 0) {
		err = GX_FTP_LOST;
		goto done;
	}
	code = Command(&c, "STOR", name);
	if (code != 150 && code != 125) {
		err = code < 0 ? GX_FTP_LOST : GX_FTP_REFUSED;
		goto done;
	}
	t0 = Ms();
	while (sent < len) {
		gx_u32 n = len - sent > PACE_PIECE ? PACE_PIECE : len - sent;
		gx_u32 due, now;

		if (!SendAll(d, data + sent, n, STALL_MS)) {
			err = GX_FTP_STALL;
			goto done;
		}
		sent += n;
		now = Ms();
		if (hook != NULL && (now - last_hook >= 200 || sent >= len)) {
			last_hook = now;
			pr.done = sent;
			if (hook(&pr)) {
				err = GX_FTP_STOPPED;
				goto done;
			}
		}
		/* sent / 32.768 ms (PACE_RATE 32 KB/s), in integers: no
		 * floating point in GOGExtract */
		due = t0 + (sent / 4096) * 125 + (sent % 4096) * 125 / 4096;
		now = Ms();
		if ((long) (due - now) > 0)
			SleepMs(due - now);
	}
	CLOSESOCK(d);
	d = -1;
	code = Reply(&c, END_REPLY_MS);
	if (code != 226 && code != 250) {
		err = code < 0 ? GX_FTP_LOST : GX_FTP_REFUSED;
		goto done;
	}
	have = ListSize(&c, name);
	if (have != (long) len) {
		err = have == -2 ? GX_FTP_LOST : GX_FTP_SIZE;
		goto done;
	}
bye:
	Command(&c, "QUIT", NULL);
done:
	if (d >= 0)
		CLOSESOCK(d);
	CLOSESOCK(c.s);
	return err;
}

/* --- the search --- */

/* the own address: a UDP socket "connected" outwards (nothing is sent)
 * names the interface the route takes */
static gx_u32 OwnAddr(void)
{
	struct sockaddr_in sa, me;
	sock_t s = socket(AF_INET, SOCK_DGRAM, 0);
	gx_u32 a = 0;
	socklen_t len = sizeof(me);

	if (s < 0)
		return 0;
	SetAddr(&sa, (gx_u32) inet_addr("192.0.2.1"), 9);   /* TEST-NET-1: never reached */
	if (connect(s, (struct sockaddr *) &sa, sizeof(sa)) == 0 &&
	    getsockname(s, (struct sockaddr *) &me, &len) == 0)
		a = me.sin_addr.s_addr;
	CLOSESOCK(s);
	if (((unsigned char *) &a)[0] == 127)
		a = 0;
	return a;
}

/* the greeting of a connected socket names an mt32-pi */
static int IsMt32pi(sock_t s)
{
	char buf[256];
	long k;

	if (WaitSock(s, 0, PROBE_GREET) <= 0)
		return 0;
	k = RECV(s, buf, sizeof(buf) - 1);
	if (k <= 0)
		return 0;
	buf[k] = 0;
	if (strncmp(buf, "220", 3) != 0 || strstr(buf, "mt32-pi") == NULL)
		return 0;
	SEND(s, "QUIT\r\n", 6);
	return 1;
}

/* probe the n addresses (ports) at once: the first mt32-pi among them */
static int ProbeBatch(const gx_u32 *ip, const int *port, int n, gx_u32 *found_ip, int *found_port)
{
	sock_t s[PROBE_BATCH];
	int i, hit = -1;
	gx_u32 until = Ms() + PROBE_CONNECT;

	for (i = 0; i < n; i++)
		s[i] = StartConnect(ip[i], port[i]);
	for (;;) {
		fd_set w;
		struct timeval tv;
		int maxfd = -1, open = 0;
		gx_u32 now = Ms();

		FD_ZERO(&w);
		for (i = 0; i < n; i++)
			if (s[i] >= 0) {
				FD_SET(s[i], &w);
				if (s[i] > maxfd)
					maxfd = s[i];
				open++;
			}
		if (!open || (long) (until - now) <= 0)
			break;
		tv.tv_sec = (until - now) / 1000;
		tv.tv_usec = ((until - now) % 1000) * 1000;
		if (SELECT(maxfd + 1, NULL, &w, &tv) <= 0)
			break;
		for (i = 0; i < n; i++)
			if (s[i] >= 0 && FD_ISSET(s[i], &w)) {
				if (hit < 0 && ConnectedOk(s[i]) && IsMt32pi(s[i]))
					hit = i;
				CLOSESOCK(s[i]);
				s[i] = -1;
			}
		if (hit >= 0)
			break;
	}
	for (i = 0; i < n; i++)
		if (s[i] >= 0)
			CLOSESOCK(s[i]);
	if (hit < 0)
		return 0;
	*found_ip = ip[hit];
	*found_port = port[hit];
	return 1;
}

static void FmtFound(char *addr, int size, gx_u32 ip, int port)
{
	char tmp[40];

	FmtIp(tmp, ip);
	if (port != FTP_PORT) {
		strcat(tmp, ":");
		AddNum(tmp, (unsigned long) port);
	}
	strncpy(addr, tmp, size - 1);
	addr[size - 1] = 0;
}

int gx_mt32_find(char *addr, int addr_size, gx_ftp_hook hook)
{
	struct gx_ftp_progress pr;
	gx_u32 ips[PROBE_BATCH], fip, own;
	int ports[PROBE_BATCH], fport, n = 0, k;
	char list[256], where[40];

	if (!gx_net_open())
		return GX_FTP_NONET;
	pr.phase = GX_FTP_PH_FIND;
	pr.done = 0;
	pr.where = where;
	strcpy(where, "mt32-pi");
	/* the tests: these addresses instead of the network */
	if (GetEnv("GOGExtractScan", list, sizeof(list))) {
		char *p = list;

		while (*p && n < PROBE_BATCH) {
			char one[64];
			int i = 0;

			while (*p && *p != ',' && i < 63)
				one[i++] = *p++;
			one[i] = 0;
			if (*p == ',')
				p++;
			if (Resolve(one, &ips[n], &ports[n]))
				n++;
		}
		pr.total = n;
		if (hook != NULL && hook(&pr))
			return GX_FTP_STOPPED;
		if (n > 0 && ProbeBatch(ips, ports, n, &fip, &fport)) {
			FmtFound(addr, addr_size, fip, fport);
			return GX_FTP_OK;
		}
		return GX_FTP_NOTFOUND;
	}
	pr.total = 255;
	if (hook != NULL && hook(&pr))
		return GX_FTP_STOPPED;
	/* its configuration's default host name, through the resolver */
	if (Resolve("mt32-pi", &ips[0], &ports[0]) && ProbeBatch(ips, ports, 1, &fip, &fport)) {
		FmtFound(addr, addr_size, fip, fport);
		return GX_FTP_OK;
	}
	pr.done = 1;
	/* the own /24 */
	own = OwnAddr();
	if (own == 0)
		return GX_FTP_NOTFOUND;
	for (k = 1; k <= 254; k++) {
		gx_u32 a = own;

		((unsigned char *) &a)[3] = (unsigned char) k;
		if (a == own)
			continue;
		ips[n] = a;
		ports[n++] = FTP_PORT;
		if (n == PROBE_BATCH || k == 254) {
			FmtIp(where, a);
			pr.done = (gx_u32) k;
			if (hook != NULL && hook(&pr))
				return GX_FTP_STOPPED;
			if (ProbeBatch(ips, ports, n, &fip, &fport)) {
				FmtFound(addr, addr_size, fip, fport);
				return GX_FTP_OK;
			}
			n = 0;
		}
	}
	return GX_FTP_NOTFOUND;
}
