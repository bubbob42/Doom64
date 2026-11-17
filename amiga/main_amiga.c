/*
 * main_amiga.c -- Doom 64 for AmigaOS: the program's entry.
 *
 * - Refuses a machine without a 68040's or 68060's FPU (the build is
 *   68060 code: -m68060 -m68881).
 * - Runs the game (src/engine/i_main.c's main, compiled as doom64_main) on
 *   a stack of its own: libnix ignores __stack, and the engine's recursion
 *   (BSP walk, zone allocator, script parser) needs far more than a
 *   shell's default 4 KB. The pattern is GLQuake for R200's and GLTron's:
 *   every way out goes through Amiga_Exit(), which shuts down audio, input,
 *   the GL context and minigl.library and then longjmps back to the big
 *   stack's base; the stack is swapped back there and freed, and libnix's
 *   exit runs from main's return.
 * - Turns off libnix's Ctrl-C check inside read()/write(): it would end
 *   the program in the middle of a printf without closing the GL screen
 *   (memory glquake-harness-traps: an orphaned screen until a reboot).
 *   The input layer handles Ctrl-C itself (amiga/i_input_amiga.c).
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include "amiga_port.h"
#include "doom64_version.h"

#include <exec/types.h>
#include <exec/execbase.h>
#include <exec/memory.h>
#include <exec/tasks.h>
#include <proto/exec.h>

#include <locale.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>

#undef exit                         /* this file ends the program for real */

#define DOOM64_STACK 0x100000UL     /* 1 MB */

#ifndef AFF_68881
#define AFF_68881 (1L << 4)
#endif
#ifndef AFF_FPU40
#define AFF_FPU40 (1L << 6)
#endif

extern struct ExecBase *SysBase;

const char doom64_verstag[] = "$VER: Doom64 " DOOM64_AMIGA_VERSION " (" DOOM64_AMIGA_DATE ") "
                              "Doom 64 EX+ for minigl.library 29.1";

int doom64_main(int argc, char *argv[]);

static struct StackSwapStruct sw_sss;
static APTR sw_mem;
static int sw_argc;
static char **sw_argv;
static int sw_rc;
static int sw_on;
static jmp_buf sw_quit;
static int shut_done;

/* libnix: read()/write() call __chkabort(), whose default raises SIGINT on
 * Ctrl-C and ends the program without the engine's cleanup. */
void __chkabort(void)
{
}

/* libnix's decimal point (strtod, scanf and printf read it) */
extern const char *__decimalpoint;

/* The engine's config, scripts and MAPINFO write numbers with a '.'.
 * libnix's locale constructor takes the decimal separator from the user's
 * locale -- a ',' on a German system (memory libnix-locale-decimal-point).
 * Back to the C locale, and checked. */
static void CNumbers(void)
{
	setlocale(LC_ALL, "C");
	if (strtod("0.5", NULL) != 0.5)
		__decimalpoint = ".";
}

static void Shutdown(void)
{
	if (shut_done)
		return;
	shut_done = 1;
	Amiga_ProfStop();       /* before the task goes: the sampler reads it */
	I_ShutdownJoystick();   /* port 1 to autosense, port 0 to the mouse */
	Amiga_AudioShutdown();
	Amiga_InputShutdown();
	Amiga_VideoShutdown();
}

void Amiga_Exit(int rc)
{
	Shutdown();
	if (sw_on) {
		sw_rc = rc;
		longjmp(sw_quit, 1);
	}
	exit(rc);
}

/* No locals: between the two StackSwaps only statics are touched (with
 * -fomit-frame-pointer a local would be addressed through the swapped
 * stack pointer). noinline: GCC must not merge this into main (memory
 * gui-stack-stackswap). */
static int __attribute__((noinline)) GameOnBigStack(void)
{
	StackSwap(&sw_sss);
	sw_on = 1;
	if (setjmp(sw_quit) == 0)
		sw_rc = doom64_main(sw_argc, sw_argv);
	sw_on = 0;
	Shutdown();
	StackSwap(&sw_sss);
	return sw_rc;
}

int main(int argc, char *argv[])
{
	struct Task *me;
	int rc;

	/* the 68040's FPU, not just any: the build is 68060 code with some
	 * 1,500 single-precision instructions (fsmul, fsmove, fsadd ...) that a
	 * 68881/68882 does not have. exec sets AFF_FPU40 for a 68040 or 68060
	 * with FPU (and Emu68 for its 68040). */
	if (!(SysBase->AttnFlags & AFF_FPU40)) {
		printf("Doom64 needs a 68040 or 68060 with FPU.\n");
		return 20;
	}
	CNumbers();
	/* line by line: a redirected log shows where a run stopped */
	setvbuf(stdout, NULL, _IOLBF, BUFSIZ);
	Amiga_MemLog("start");

	me = FindTask(NULL);
	if ((ULONG) me->tc_SPUpper - (ULONG) me->tc_SPLower >= DOOM64_STACK) {
		sw_on = 0;
		rc = doom64_main(argc, argv);
		Shutdown();
		return rc;
	}
	sw_mem = AllocVec(DOOM64_STACK, MEMF_ANY);
	if (sw_mem == NULL) {
		printf("Doom64: no memory for a %lu byte stack.\n", DOOM64_STACK);
		return 20;
	}
	sw_sss.stk_Lower = sw_mem;
	sw_sss.stk_Upper = (ULONG) sw_mem + DOOM64_STACK;
	sw_sss.stk_Pointer = (APTR) sw_sss.stk_Upper;
	sw_argc = argc;
	sw_argv = argv;
	rc = GameOnBigStack();
	FreeVec(sw_mem);
	return rc;
}
