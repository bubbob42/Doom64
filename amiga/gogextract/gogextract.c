/*
 * gogextract.c -- GOGExtract: DOOM64.WAD, DOOMSND.DLS and Doom64.kpf out of
 * GOG's offline installer of DOOM 64 (setup_doom_64_*.exe, a Windows Inno
 * Setup program), on the Amiga, without a PC.
 *
 *   GOGExtract [SETUP <setup_doom_64_...exe>] [TO <drawer>] [GO] [QUIET] [SF2]
 *   GOGExtract DLS <DOOMSND.DLS> [TO <drawer>]
 *
 *   SETUP   the installer (the window offers it in its first field)
 *   TO      the drawer for the three files (the Doom64 drawer)
 *   GO      unpack at once, and close the window after a success (the
 *           Installer starts it so)
 *   QUIET   no window: the progress in the Shell (SETUP and TO needed)
 *   SF2     also zz_DOOMSND.SF2: DOOMSND.DLS as a SoundFont for an mt32-pi
 *           (Doom 64's MIDI music; gx_dls2sf2.c)
 *   DLS     only that, from a DOOMSND.DLS already there (copied from a PC):
 *           zz_DOOMSND.SF2 into TO, or beside the DLS; its line in the Shell
 *
 * Without ReAction (AmigaOS 3.1) it works as with QUIET, its lines in a
 * console window of its own. Return codes: 0 the files are there, 5 stopped
 * or nothing done, 10 the installer cannot be used (another file, damaged,
 * unknown version), 20 a failure of the system (memory, disk, arguments).
 *
 * The work is gx_inno.c's; this file is the Shell side and the start: the
 * arguments, and a 32 KB stack of its own (the Installer starts programs on
 * a small one, and ReAction's layout is deep).
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include <exec/types.h>
#include <exec/memory.h>
#include <exec/tasks.h>
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <dos/rdargs.h>
#include <proto/exec.h>
#include <proto/dos.h>

#include "gx_dos.h"
#include "gx_gui.h"
#include "../include/doom64_version.h"

static const char verstag[] __attribute__((used)) =
	"\0$VER: GOGExtract " DOOM64_AMIGA_VERSION " (" DOOM64_AMIGA_DATE ")";
/* the Shell cookie of 3.1.4 and later: started from a Shell that reads it,
 * the stack is there already (the swap below covers the others) */
static const char stackcookie[] __attribute__((used)) = "$STACK: 32768";

#define TEMPLATE "SETUP/K,TO/K,GO/S,QUIET/S,SF2/S,DLS/K"
enum { A_SETUP, A_TO, A_GO, A_QUIET, A_SF2, A_DLS, A_COUNT };

#define STACK_SIZE 32768

static LONG args[A_COUNT];
static LONG rc;
static struct StackSwapStruct sss;

/* ---- without a window ---------------------------------------------------------- */

static BPTR out_fh;			/* where the lines go */
static const char *last_name;
static LONG last_tenth;

static int ShellProgress(const struct gx_progress *p)
{
	LONG tenth;

	if (p->name != last_name) {
		char mb[24];

		last_name = p->name;
		gx_megabytes(mb, p->file_size);
		FPrintf(out_fh, "  %s (%s)\n", (LONG) p->name, (LONG) mb);
	}
	tenth = (LONG) ((p->done >> 10) * 10 / ((p->total >> 10) + 1));
	if (tenth != last_tenth) {
		last_tenth = tenth;
		FPrintf(out_fh, "  %ld%%\n", tenth * 10);
	}
	Flush(out_fh);
	return (SetSignal(0, SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C) != 0;
}

static LONG RunShell(CONST_STRPTR setup, CONST_STRPTR dest)
{
	static char msg[400];
	int err;

	last_name = NULL;
	last_tenth = -1;
	FPrintf(out_fh, "GOGExtract: DOOM 64's files from %s\n", (LONG) (setup != NULL ? setup : (CONST_STRPTR) "?"));
	Flush(out_fh);
	err = gx_job(setup, dest, ShellProgress, msg, sizeof(msg));
	FPrintf(out_fh, "%s\n", (LONG) msg);
	return gx_rc(err);
}

/* ---- the program ------------------------------------------------------------------ */

static void Run(void)
{
	CONST_STRPTR setup = (CONST_STRPTR) args[A_SETUP], dest = (CONST_STRPTR) args[A_TO];

	if (args[A_DLS]) {
		static char msg[400];

		rc = gx_sf2_job((CONST_STRPTR) args[A_DLS], dest, msg, sizeof(msg)) == 0 ? RETURN_OK : RETURN_ERROR;
		FPrintf(Output(), "GOGExtract: %s\n", (LONG) msg);
		return;
	}
	gx_set_sf2(args[A_SF2] != 0);
	if (args[A_QUIET]) {
		out_fh = Output();
		rc = RunShell(setup, dest);
		return;
	}
	if (gx_gui_open()) {
		rc = gx_gui_run(setup, dest, args[A_GO] != 0);
		gx_gui_close();
		return;
	}
	/* no ReAction: the lines in a window of their own, which stays open
	 * until it is closed */
	out_fh = Open("CON:20/20/600/120/GOGExtract/AUTO/CLOSE/WAIT", MODE_NEWFILE);
	if (out_fh == 0) {
		out_fh = Output();
		rc = RunShell(setup, dest);
		return;
	}
	if (setup == NULL || dest == NULL)
		FPrintf(out_fh, "GOGExtract needs AmigaOS 3.5 or later for its window; here, start it as\n"
			"  GOGExtract SETUP <setup_doom_64_...exe> TO <drawer>\n");
	rc = setup != NULL && dest != NULL ? RunShell(setup, dest) : RETURN_FAIL;
	Close(out_fh);
	out_fh = 0;
}

/* WARNING: THE SWAP STANDS ALONE, NOT INLINED, WITH NO LOCALS: inlined into
 * its caller, the merged frame would sit on the old stack and be addressed
 * from the new one (PDFPrinter's and AmiMatters' lesson). */
static __attribute__((noinline)) void RunSwapped(void)
{
	StackSwap(&sss);
	Run();
	StackSwap(&sss);
}

int main(void)
{
	struct Process *me = (struct Process *) FindTask(NULL);
	struct RDArgs *rda = NULL;
	APTR stack;

	rc = RETURN_FAIL;
	/* from the Workbench (no icon ships, but one may be made): no
	 * arguments, the window */
	if (me->pr_CLI != 0) {
		rda = ReadArgs(TEMPLATE, args, NULL);
		if (rda == NULL) {
			PrintFault(IoErr(), "GOGExtract");
			return RETURN_FAIL;
		}
	}
	stack = AllocVec(STACK_SIZE, MEMF_ANY);
	if (stack != NULL) {
		sss.stk_Lower = stack;
		sss.stk_Upper = (ULONG) stack + STACK_SIZE;
		sss.stk_Pointer = (APTR) sss.stk_Upper;
		RunSwapped();
		FreeVec(stack);
	} else {
		Run();
	}
	if (rda != NULL)
		FreeArgs(rda);
	return (int) rc;
}
