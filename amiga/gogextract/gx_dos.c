/*
 * gx_dos.c -- GOGExtract on AmigaDOS: gx_sys.h on dos.library, and the
 * whole job for the window and the Shell (see gx_dos.h).
 *
 * The installer is read with plain Read() in pieces of 4 to 64 KB, a Seek()
 * only where the position changes: the headers sit at the installer's end,
 * the files' data in its middle, read front to back.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include <exec/types.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <proto/exec.h>
#include <proto/dos.h>

#include <string.h>

#include "gx_dos.h"
#include "gx_dls2sf2.h"
#include "gx_ftp.h"

static BPTR in_fh;
static ULONG in_pos;			/* where in_fh stands */
static char dest_dir[512];
static char out_path[600];
static LONG fail_ioerr;			/* the DOS error of the first failure */
static char fail_name[64];		/* ...and the file it hit */
static gx_progress_hook cur_hook;

static void Failed(const char *name)
{
	if (fail_ioerr == 0) {
		fail_ioerr = IoErr();
		strncpy(fail_name, name != NULL ? name : "", sizeof(fail_name) - 1);
		fail_name[sizeof(fail_name) - 1] = '\0';
	}
}

/* ---- gx_sys.h ----------------------------------------------------------------- */

long gx_in_read(void *buf, long len)
{
	LONG n = Read(in_fh, buf, len);

	if (n < 0) {
		Failed(NULL);
		return -1;
	}
	in_pos += (ULONG) n;
	return n;
}

int gx_in_seek(gx_u32 pos)
{
	if (pos == in_pos)
		return 0;
	if (Seek(in_fh, (LONG) pos, OFFSET_BEGINNING) < 0) {
		Failed(NULL);
		return 1;
	}
	in_pos = pos;
	return 0;
}

static const char *OutPath(const char *name)
{
	strcpy(out_path, dest_dir);
	if (!AddPart(out_path, (STRPTR) name, sizeof(out_path)))
		out_path[0] = '\0';
	return out_path;
}

/* the file handle and its name, for the error message */
struct outfile {
	BPTR fh;
	char name[64];
};

void *gx_out_open(const char *name)
{
	struct outfile *f = AllocVec(sizeof(struct outfile), MEMF_ANY | MEMF_CLEAR);

	if (f == NULL)
		return NULL;
	strncpy(f->name, name, sizeof(f->name) - 1);
	f->fh = Open((STRPTR) OutPath(name), MODE_NEWFILE);
	if (f->fh == 0) {
		Failed(name);
		FreeVec(f);
		return NULL;
	}
	return f;
}

int gx_out_write(void *file, const void *buf, long len)
{
	struct outfile *f = file;

	if (Write(f->fh, (APTR) buf, len) != len) {
		Failed(f->name);
		return 1;
	}
	return 0;
}

int gx_out_close(void *file)
{
	struct outfile *f = file;
	int bad = 0;

	if (!Close(f->fh)) {
		Failed(f->name);
		bad = 1;
	}
	FreeVec(f);
	return bad;
}

void *gx_out_load(const char *name, gx_u32 *len)
{
	BPTR fh = Open((STRPTR) OutPath(name), MODE_OLDFILE);
	LONG size;
	void *buf = NULL;

	if (fh == 0)
		return NULL;
	if (Seek(fh, 0, OFFSET_END) >= 0 && (size = Seek(fh, 0, OFFSET_BEGINNING)) > 0) {
		buf = gx_alloc((gx_u32) size);
		if (buf != NULL && Read(fh, buf, size) != size) {
			gx_free(buf);
			buf = NULL;
		}
		if (buf != NULL)
			*len = (gx_u32) size;
	}
	Close(fh);
	return buf;
}

void gx_out_delete(const char *name)
{
	DeleteFile((STRPTR) OutPath(name));
}

int gx_out_rename(const char *from, const char *to)
{
	static char from_path[600];

	strcpy(from_path, OutPath(from));
	/* a file of the new name goes first: Rename() does not replace */
	if (!DeleteFile((STRPTR) OutPath(to)) && IoErr() != ERROR_OBJECT_NOT_FOUND) {
		Failed(to);
		return 1;
	}
	if (!Rename((STRPTR) from_path, (STRPTR) OutPath(to))) {
		Failed(to);
		return 1;
	}
	return 0;
}

void *gx_alloc(gx_u32 size)
{
	return AllocVec(size, MEMF_ANY);
}

void gx_free(void *mem)
{
	FreeVec(mem);
}

int gx_report(const struct gx_progress *p)
{
	return cur_hook != NULL ? cur_hook(p) : 0;
}

/* ---- messages ------------------------------------------------------------------ */

void gx_cat(char *buf, ULONG size, const char *s)
{
	ULONG n = strlen(buf);

	while (*s != '\0' && n + 1 < size)
		buf[n++] = *s++;
	buf[n] = '\0';
}

void gx_catnum(char *buf, ULONG size, ULONG n)
{
	char tmp[12];
	int i = (int) sizeof(tmp) - 1;

	tmp[i] = '\0';
	do {
		tmp[--i] = (char) ('0' + n % 10);
		n /= 10;
	} while (n > 0 && i > 0);
	gx_cat(buf, size, tmp + i);
}

void gx_megabytes(char *buf, ULONG bytes)
{
	ULONG tenths = (bytes / 1024 * 10 + 512) / 1024;
	char tmp[16];
	int i = 0;

	tmp[i++] = (char) ('0' + tenths % 10);
	tmp[i++] = '.';
	tenths /= 10;
	do {
		tmp[i++] = (char) ('0' + tenths % 10);
		tenths /= 10;
	} while (tenths > 0);
	while (i > 0)
		*buf++ = tmp[--i];
	strcpy(buf, " MB");
}

/* the DOS error of the failure, in words */
static void CatFault(char *msg, ULONG size)
{
	char text[100];

	if (fail_ioerr != 0 && Fault(fail_ioerr, NULL, text, sizeof(text)) > 0) {
		gx_cat(msg, size, " (");
		gx_cat(msg, size, text);
		gx_cat(msg, size, ")");
	}
}

LONG gx_rc(int err)
{
	switch (err) {
	case GX_OK:
		return RETURN_OK;
	case GX_E_CANCEL:
		return RETURN_WARN;
	case GX_E_READ:
	case GX_E_MEMORY:
	case GX_E_WRITE:
	case GX_E_NOSPACE:
	case GX_E_NONAME:
		return RETURN_FAIL;
	}
	return RETURN_ERROR;
}

static void Message(int err, CONST_STRPTR setup, CONST_STRPTR dest, const struct gx_info *info, ULONG free_kb,
		    char *msg, ULONG size)
{
	char mb[24];

	msg[0] = '\0';
	switch (err) {
	case GX_OK:
		gx_megabytes(mb, info->bytes);
		gx_cat(msg, size, "DOOM64.WAD, DOOMSND.DLS and Doom64.kpf (");
		gx_cat(msg, size, mb);
		gx_cat(msg, size, ") are in ");
		gx_cat(msg, size, dest);
		gx_cat(msg, size, ".");
		break;
	case GX_E_NONAME:
		gx_cat(msg, size, "Choose GOG's installer of DOOM 64 and the drawer for the files.");
		break;
	case GX_E_NOSETUP:
		gx_cat(msg, size, setup);
		gx_cat(msg, size, " could not be opened");
		CatFault(msg, size);
		gx_cat(msg, size, ".");
		break;
	case GX_E_NODEST:
		gx_cat(msg, size, "There is no drawer ");
		gx_cat(msg, size, dest);
		gx_cat(msg, size, ".");
		break;
	case GX_E_NOSETUPIN:
		gx_cat(msg, size, "There is no setup_doom_64_*.exe in ");
		gx_cat(msg, size, setup);
		gx_cat(msg, size, ".");
		break;
	case GX_E_NOSPACE:
		gx_megabytes(mb, free_kb * 1024);
		gx_cat(msg, size, dest);
		gx_cat(msg, size, " has ");
		gx_cat(msg, size, mb);
		gx_cat(msg, size, " free; the three files need ");
		gx_megabytes(mb, info->bytes + 65536);
		gx_cat(msg, size, mb);
		gx_cat(msg, size, ".");
		break;
	case GX_E_WRITE:
		gx_cat(msg, size, fail_name[0] != '\0' ? fail_name : "A file");
		gx_cat(msg, size, " could not be written in ");
		gx_cat(msg, size, dest);
		CatFault(msg, size);
		gx_cat(msg, size, ".");
		break;
	case GX_E_READ:
		gx_cat(msg, size, "The installer could not be read");
		CatFault(msg, size);
		gx_cat(msg, size, ".");
		break;
	case GX_E_VERSION:
		gx_cat(msg, size, gx_error(err));
		gx_cat(msg, size, " (\"");
		gx_cat(msg, size, info->version);
		gx_cat(msg, size, "\")");
		break;
	default:
		gx_cat(msg, size, gx_error(err));
		break;
	}
}

/* ---- the job --------------------------------------------------------------------- */

/* the drawer's free space in KB; ~0 when the volume does not say (RAM:
 * reports itself always full) */
static ULONG FreeKB(BPTR lock)
{
	struct InfoData *id = AllocVec(sizeof(struct InfoData), MEMF_ANY | MEMF_CLEAR);
	ULONG kb = 0xffffffffUL, blocks, bpb;

	if (id == NULL)
		return kb;
	if (Info(lock, id) && id->id_NumBlocks > id->id_NumBlocksUsed) {
		blocks = (ULONG) (id->id_NumBlocks - id->id_NumBlocksUsed);
		bpb = (ULONG) id->id_BytesPerBlock;
		if (bpb >= 1024)
			kb = blocks * (bpb / 1024);
		else if (bpb > 0)
			kb = blocks / (1024 / bpb);
	}
	FreeVec(id);
	return kb;
}

/* a drawer, not a file */
static BOOL IsDrawer(BPTR lock)
{
	struct FileInfoBlock *fib = AllocDosObject(DOS_FIB, NULL);
	BOOL dir = FALSE;

	if (fib == NULL)
		return TRUE;		/* the open of the files will tell */
	if (Examine(lock, fib))
		dir = fib->fib_DirEntryType > 0;
	FreeDosObject(DOS_FIB, fib);
	return dir;
}

/* a after b by name, letters in any case (utility.library's Stricmp is
 * not opened here) */
static int After(const char *a, const char *b)
{
	int ca, cb;

	for (;; a++, b++) {
		ca = (unsigned char) *a;
		cb = (unsigned char) *b;
		if (ca >= 'A' && ca <= 'Z')
			ca += 'a' - 'A';
		if (cb >= 'A' && cb <= 'Z')
			cb += 'a' - 'A';
		if (ca != cb || ca == 0)
			return ca > cb;
	}
}

/* a drawer named as the installer: the GOG installer in it,
 * setup_doom_64*.exe (the last by name, the newest of GOG's dated names),
 * into path; FALSE when the drawer holds none (path unchanged) */
static BOOL FindSetup(BPTR dir, char *path, ULONG size)
{
	static char pattern[64], best[108];
	struct FileInfoBlock *fib = AllocDosObject(DOS_FIB, NULL);

	best[0] = '\0';
	if (fib == NULL)
		return FALSE;
	if (ParsePatternNoCase("setup_doom_64#?.exe", pattern, sizeof(pattern)) >= 0 && Examine(dir, fib)) {
		while (ExNext(dir, fib)) {
			if (fib->fib_DirEntryType < 0 && MatchPatternNoCase(pattern, fib->fib_FileName) &&
			    After(fib->fib_FileName, best))
				strcpy(best, fib->fib_FileName);
		}
	}
	FreeDosObject(DOS_FIB, fib);
	if (best[0] == '\0')
		return FALSE;
	return AddPart(path, best, size) != 0;
}

static struct gx_info info;
static int want_sf2;            /* SF2: zz_DOOMSND.SF2 too (gx_dls2sf2.c) */

#define SF2_BYTES 3300000UL     /* zz_DOOMSND.SF2: 3,198,620 bytes */

void gx_set_sf2(int on)
{
	want_sf2 = on;
}

/* MT32PI: the upload after the SoundFont (gx_ftp.c) */
static int want_upload;
static char up_addr[96], up_user[48] = "mt32-pi", up_pass[48] = "mt32-pi";
static gx_progress_hook up_hook;
static char up_name[120];
static int up_result = -1;

int gx_upload_result(void)
{
	return up_result;
}

void gx_set_upload(const char *addr, const char *user, const char *pass)
{
	want_upload = addr != NULL;
	if (addr != NULL) {
		strncpy(up_addr, addr, sizeof(up_addr) - 1);
		up_addr[sizeof(up_addr) - 1] = '\0';
	}
	if (user != NULL) {
		strncpy(up_user, user, sizeof(up_user) - 1);
		up_user[sizeof(up_user) - 1] = '\0';
	}
	if (pass != NULL) {
		strncpy(up_pass, pass, sizeof(up_pass) - 1);
		up_pass[sizeof(up_pass) - 1] = '\0';
	}
}

/* gx_ftp.c's progress as the job's */
static int UpProgress(const struct gx_ftp_progress *fp)
{
	struct gx_progress p;

	if (up_hook == NULL)
		return (SetSignal(0, SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C) != 0;
	up_name[0] = '\0';
	if (fp->phase == GX_FTP_PH_FIND) {
		p.phase = GX_PH_FIND;
		gx_cat(up_name, sizeof(up_name), fp->where);
	} else {
		p.phase = GX_PH_UPLOAD;
		gx_cat(up_name, sizeof(up_name), GX_SF2_NAME " to ");
		gx_cat(up_name, sizeof(up_name), fp->where);
	}
	p.name = up_name;
	p.done = p.file_done = fp->done;
	p.total = p.file_size = fp->total;
	return up_hook(&p);
}

/* file (in dest_dir, or a whole path) to the mt32-pi, found first when the
 * address is AUTO; the result after msg; a GX_FTP_ code */
static int Upload(const char *file, gx_progress_hook hook, char *msg, ULONG size)
{
	static char addr[96];
	unsigned char *data;
	gx_u32 len;
	int err, skipped = 0;

	up_result = GX_FTP_LOST;
	data = gx_out_load(file, &len);
	if (data == NULL) {
		gx_cat(msg, size, " The upload: ");
		gx_cat(msg, size, file);
		gx_cat(msg, size, " could not be read.");
		return GX_FTP_LOST;
	}
	up_hook = hook;
	if (up_addr[0] == '\0' || ((up_addr[0] | 0x20) == 'a' && (up_addr[1] | 0x20) == 'u' &&
				    (up_addr[2] | 0x20) == 't' && (up_addr[3] | 0x20) == 'o' && up_addr[4] == '\0')) {
		err = gx_mt32_find(addr, sizeof(addr), UpProgress);
		if (err != GX_FTP_OK) {
			up_result = err;
			gx_free(data);
			up_hook = NULL;
			gx_cat(msg, size, " The upload: ");
			gx_cat(msg, size, gx_ftp_error(err));
			if (err != GX_FTP_STOPPED)
				gx_cat(msg, size, " -- give its address (MT32PI <address>, or the window's field)");
			gx_cat(msg, size, ".");
			return err;
		}
	} else {
		strcpy(addr, up_addr);
	}
	err = gx_mt32_upload(addr, up_user, up_pass, GX_SF2_NAME, data, len, UpProgress, &skipped);
	up_result = err;
	gx_free(data);
	up_hook = NULL;
	if (err == GX_FTP_OK && skipped) {
		gx_cat(msg, size, " The mt32-pi at ");
		gx_cat(msg, size, addr);
		gx_cat(msg, size, " has " GX_SF2_NAME " already (the same size): nothing sent.");
	} else if (err == GX_FTP_OK) {
		gx_cat(msg, size, " " GX_SF2_NAME " is on the mt32-pi at ");
		gx_cat(msg, size, addr);
		gx_cat(msg, size, ": switch it off and on (it reads its SoundFonts at startup), then choose "
			   "Options > Sound > Music: mt32-pi in Doom 64.");
	} else {
		gx_cat(msg, size, " The upload to the mt32-pi at ");
		gx_cat(msg, size, addr);
		gx_cat(msg, size, ": ");
		gx_cat(msg, size, gx_ftp_error(err));
		if (err == GX_FTP_STALL || err == GX_FTP_STOPPED || err == GX_FTP_LOST)
			gx_cat(msg, size, "; a part of the file may be on its card -- send it again, or switch it off and on first");
		gx_cat(msg, size, ".");
	}
	return err;
}

/* what gx_make_sf2's result says, after the message so far */
static void Sf2Message(int err, const struct gx_sf2_info *si, CONST_STRPTR dest, int too, char *msg, ULONG size)
{
	(void) si;
	switch (err) {
	case GX_SF2_OK:
		if (want_upload) {      /* the upload's own sentence follows */
			gx_cat(msg, size, " " GX_SF2_NAME " is in ");
			gx_cat(msg, size, dest);
			gx_cat(msg, size, ".");
			break;
		}
		gx_cat(msg, size, " " GX_SF2_NAME " is in ");
		gx_cat(msg, size, dest);
		gx_cat(msg, size, too ? " too: copy it into the soundfonts drawer on the mt32-pi's SD card."
				      : ": copy it into the soundfonts drawer on the mt32-pi's SD card.");
		break;
	case GX_SF2_NOFILE:
		gx_cat(msg, size, " DOOMSND.DLS could not be read: no " GX_SF2_NAME ".");
		break;
	case GX_SF2_WRITE:
		gx_cat(msg, size, " " GX_SF2_NAME " could not be written");
		CatFault(msg, size);
		gx_cat(msg, size, ".");
		break;
	case GX_SF2_NOMEM:
		gx_cat(msg, size, " Not enough memory for " GX_SF2_NAME " (about 7 MB).");
		break;
	case GX_SF2_NOTDLS:
		gx_cat(msg, size, " that is no DLS file: no " GX_SF2_NAME ".");
		break;
	default:
		gx_cat(msg, size, " the DLS file is not as expected: no " GX_SF2_NAME ".");
		break;
	}
}

ULONG gx_last_bytes(void)
{
	return info.bytes;
}

int gx_job(CONST_STRPTR setup, CONST_STRPTR dest, gx_progress_hook hook, char *msg, ULONG msg_size)
{
	static char setup_file[600];
	BPTR lock;
	ULONG free_kb = 0xffffffffUL;
	int err;

	memset(&info, 0, sizeof(info));
	fail_ioerr = 0;
	fail_name[0] = '\0';
	if (setup == NULL || dest == NULL || setup[0] == '\0' || dest[0] == '\0') {
		Message(GX_E_NONAME, setup, dest, &info, 0, msg, msg_size);
		return GX_E_NONAME;
	}
	/* the installer, or the drawer that holds it */
	strncpy(setup_file, setup, sizeof(setup_file) - 1);
	setup_file[sizeof(setup_file) - 1] = '\0';
	lock = Lock((STRPTR) setup, ACCESS_READ);
	if (lock != 0) {
		if (IsDrawer(lock) && !FindSetup(lock, setup_file, sizeof(setup_file))) {
			UnLock(lock);
			Message(GX_E_NOSETUPIN, setup, dest, &info, 0, msg, msg_size);
			return GX_E_NOSETUPIN;
		}
		UnLock(lock);
	}
	setup = setup_file;
	lock = Lock((STRPTR) dest, ACCESS_READ);
	if (lock == 0 || !IsDrawer(lock)) {
		if (lock != 0)
			UnLock(lock);
		Message(GX_E_NODEST, setup, dest, &info, 0, msg, msg_size);
		return GX_E_NODEST;
	}
	free_kb = FreeKB(lock);
	strncpy(dest_dir, dest, sizeof(dest_dir) - 1);
	dest_dir[sizeof(dest_dir) - 1] = '\0';

	in_fh = Open((STRPTR) setup, MODE_OLDFILE);
	if (in_fh == 0) {
		Failed(NULL);
		UnLock(lock);
		Message(GX_E_NOSETUP, setup, dest, &info, 0, msg, msg_size);
		return GX_E_NOSETUP;
	}
	in_pos = 0;
	err = gx_scan(&info);
	if (err == GX_OK && free_kb != 0xffffffffUL &&
	    free_kb < (info.bytes + 65536 + (want_sf2 ? SF2_BYTES : 0)) / 1024 + 1)
		err = GX_E_NOSPACE;
	if (err == GX_OK) {
		cur_hook = hook;
		err = gx_extract(&info);
		cur_hook = NULL;
	}
	Close(in_fh);
	in_fh = 0;
	UnLock(lock);
	Message(err, setup, dest, &info, free_kb, msg, msg_size);
	if (err == GX_OK && want_sf2) {
		struct gx_sf2_info si;
		int e = gx_make_sf2("DOOMSND.DLS", &si);

		Sf2Message(e, &si, dest, 1, msg, msg_size);
		if (e == GX_SF2_OK && want_upload)
			Upload(GX_SF2_NAME, hook, msg, msg_size);
	}
	return err;
}

/* DLS: a DOOMSND.DLS already there as zz_DOOMSND.SF2 in dest (or beside
 * it); 0 done, else an error code of gx_dls2sf2.h */
int gx_sf2_job(CONST_STRPTR dls, CONST_STRPTR dest, gx_progress_hook hook, char *msg, ULONG msg_size)
{
	static char dir[512];
	struct gx_sf2_info si;
	int err;

	msg[0] = '\0';
	fail_ioerr = 0;
	fail_name[0] = '\0';
	if (dest == NULL || dest[0] == '\0') {
		strncpy(dir, dls, sizeof(dir) - 1);
		dir[sizeof(dir) - 1] = '\0';
		*PathPart((STRPTR) dir) = '\0';
		dest = dir;
	}
	strncpy(dest_dir, dest, sizeof(dest_dir) - 1);
	dest_dir[sizeof(dest_dir) - 1] = '\0';
	/* AddPart() takes a path with a volume or assign as it is */
	err = gx_make_sf2(dls, &si);
	gx_cat(msg, msg_size, dls);
	gx_cat(msg, msg_size, ":");
	Sf2Message(err, &si, dest, 0, msg, msg_size);
	if (err == GX_SF2_OK && want_upload)
		Upload(GX_SF2_NAME, hook, msg, msg_size);
	return err;
}

/* UPLOAD: that file to the mt32-pi */
int gx_upload_job(CONST_STRPTR file, gx_progress_hook hook, char *msg, ULONG msg_size)
{
	static char dir[512];

	msg[0] = '\0';
	strncpy(dir, file, sizeof(dir) - 1);
	dir[sizeof(dir) - 1] = '\0';
	*PathPart((STRPTR) dir) = '\0';
	strncpy(dest_dir, dir, sizeof(dest_dir) - 1);
	dest_dir[sizeof(dest_dir) - 1] = '\0';
	gx_cat(msg, msg_size, file);
	gx_cat(msg, msg_size, ":");
	return Upload(FilePart((STRPTR) file), hook, msg, msg_size);
}
