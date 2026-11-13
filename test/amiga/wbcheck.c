/*
 * wbcheck.c -- Doom 64 for AmigaOS test aid: a program started from its
 * icon as Workbench starts it, then ended with Ctrl-C.
 *
 *   WbCheck OPEN DEV:Doom64
 *       opens that object as a double-click does (a drawer: its window);
 *   WbCheck START DEV:Doom64/Doom64 TASK Doom64 RUN 60 CONFIG DEV:Doom64/config.cfg
 *       1. opens the program as a double-click does (workbench.library's
 *          OpenWorkbenchObjectA: a WBenchMsg, no arguments, no CLI);
 *       2. waits up to 120 s for a task called TASK and says whether it is
 *          a process without a CLI (a Workbench start);
 *       3. lets it run RUN seconds (default 60) and checks it is still
 *          there;
 *       4. sends it Ctrl-C and waits up to 60 s for CONFIG's date to change
 *          (the program saves its configuration on the way out);
 *       5. says whether the task is still there afterwards (libnix's
 *          console, CON://///AUTO/CLOSE/WAIT, keeps it until its log
 *          window is closed).
 *
 * One line per step; 0 when every step passed, 10 when one did not, 20
 * without workbench.library 44 or the arguments.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include <exec/types.h>
#include <exec/tasks.h>
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <dos/rdargs.h>
#include <workbench/workbench.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/wb.h>

#include <stdio.h>

struct Library *WorkbenchBase;

#define TEMPLATE "OPEN/K,START/K,TASK/K,RUN/N,CONFIG/K"

enum { ARG_OPEN, ARG_START, ARG_TASK, ARG_RUN, ARG_CONFIG, ARG_COUNT };

/* 0 none, 1 a process without a CLI, 2 a process with one, 3 a task */
static int TaskKind(CONST_STRPTR name)
{
	struct Task *t;
	int kind;

	kind = 0;
	Forbid();
	t = FindTask(name);
	if (t != NULL) {
		if (t->tc_Node.ln_Type == NT_PROCESS)
			kind = ((struct Process *) t)->pr_CLI ? 2 : 1;
		else
			kind = 3;
	}
	Permit();
	return kind;
}

static BOOL SendBreak(CONST_STRPTR name)
{
	struct Task *t;

	Forbid();
	t = FindTask(name);
	if (t != NULL)
		Signal(t, SIGBREAKF_CTRL_C);
	Permit();
	return t != NULL;
}

/* the file's date, or FALSE when it cannot be examined */
static BOOL FileDate(CONST_STRPTR name, struct DateStamp *ds)
{
	BPTR lock;
	struct FileInfoBlock *fib;
	BOOL ok;

	ok = FALSE;
	lock = Lock(name, ACCESS_READ);
	if (lock) {
		fib = AllocDosObject(DOS_FIB, NULL);
		if (fib) {
			if (Examine(lock, fib)) {
				*ds = fib->fib_Date;
				ok = TRUE;
			}
			FreeDosObject(DOS_FIB, fib);
		}
		UnLock(lock);
	}
	return ok;
}

static int Start(CONST_STRPTR prog, CONST_STRPTR task, LONG run, CONST_STRPTR config)
{
	struct DateStamp before, after;
	BOOL had_config;
	int kind;
	int fails;
	LONG s;

	fails = 0;
	had_config = config ? FileDate(config, &before) : FALSE;

	if (!OpenWorkbenchObjectA(prog, NULL)) {
		printf("[wb] FAIL: Workbench did not open %s (IoErr %ld)\n", prog, (long) IoErr());
		return 10;
	}
	printf("[wb] Workbench opened %s as a double-click does\n", prog);

	kind = 0;
	for (s = 0; s < 120 && kind == 0; s++) {
		kind = TaskKind(task);
		if (kind == 0)
			Delay(50);
	}
	if (kind == 0) {
		printf("[wb] FAIL: no task called %s after 120 s\n", task);
		return 10;
	}
	printf("[wb] %s is running after %ld s: %s\n", task, (long) s,
	       kind == 1 ? "a process without a CLI (a Workbench start)" :
	       kind == 2 ? "a process WITH a CLI (not a Workbench start)" : "a task, not a process");
	if (kind != 1)
		fails++;

	for (s = 0; s < run; s++) {
		Delay(50);
		if (TaskKind(task) == 0)
			break;
	}
	if (s < run) {
		printf("[wb] FAIL: %s ended by itself after %ld s\n", task, (long) s);
		return 10;
	}
	printf("[wb] %s still running after %ld s more\n", task, (long) run);

	if (!SendBreak(task)) {
		printf("[wb] FAIL: %s vanished before Ctrl-C\n", task);
		return 10;
	}
	printf("[wb] Ctrl-C sent to %s\n", task);

	if (config) {
		for (s = 0; s < 60; s++) {
			Delay(50);
			if (FileDate(config, &after) &&
			    (!had_config || CompareDates(&before, &after) > 0))
				break;
		}
		if (s < 60)
			printf("[wb] %s saved %ld s after Ctrl-C (the game's own way out)\n", config, (long) s + 1);
		else {
			printf("[wb] FAIL: %s not saved within 60 s of Ctrl-C\n", config);
			fails++;
		}
	}

	Delay(150);
	kind = TaskKind(task);
	printf("[wb] %s afterwards: %s\n", task,
	       kind == 0 ? "gone" : "still there (its log window waits to be closed: CLOSE/WAIT)");

	return fails ? 10 : 0;
}

int main(void)
{
	struct RDArgs *rda;
	LONG args[ARG_COUNT];
	int rc;
	int i;

	for (i = 0; i < ARG_COUNT; i++)
		args[i] = 0;
	rda = ReadArgs(TEMPLATE, args, NULL);
	if (rda == NULL) {
		PrintFault(IoErr(), "WbCheck");
		return 20;
	}
	WorkbenchBase = OpenLibrary("workbench.library", 44);
	if (WorkbenchBase == NULL) {
		printf("WbCheck: needs workbench.library 44\n");
		FreeArgs(rda);
		return 20;
	}

	rc = 0;
	if (args[ARG_OPEN]) {
		if (OpenWorkbenchObjectA((CONST_STRPTR) args[ARG_OPEN], NULL))
			printf("[wb] Workbench opened %s\n", (char *) args[ARG_OPEN]);
		else {
			printf("[wb] FAIL: Workbench did not open %s (IoErr %ld)\n",
			       (char *) args[ARG_OPEN], (long) IoErr());
			rc = 10;
		}
	}
	if (args[ARG_START]) {
		if (args[ARG_TASK] == 0) {
			printf("WbCheck: START needs TASK\n");
			rc = 20;
		} else
			rc = Start((CONST_STRPTR) args[ARG_START], (CONST_STRPTR) args[ARG_TASK],
			           args[ARG_RUN] ? *(LONG *) args[ARG_RUN] : 60,
			           (CONST_STRPTR) args[ARG_CONFIG]);
	}

	CloseLibrary(WorkbenchBase);
	FreeArgs(rda);
	return rc;
}
