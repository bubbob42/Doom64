/*
 * trace_amiga.c -- Doom 64 for AmigaOS: a test trace on the serial port.
 *
 * With the variable Doom64Trace set (not "0"), every I_Printf line and the
 * marks the port sets (level setup, every 30th frame) also go out through
 * exec's RawPutChar (debug.lib's KPutStr). That path works with
 * multitasking stopped, so a run that stalls the whole machine still
 * shows its last mark (FS-UAE: the serial TCP port the autotest records;
 * a real Amiga: a null-modem cable or esp-link bridge). It is slow (the
 * serial port is polled), so the marks are few.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include "amiga_port.h"

#include <exec/types.h>
#include <dos/var.h>
#include <proto/dos.h>
#include <clib/debug_protos.h>

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static int trace_state = -1;

/* Doom64Trace=<file> (a path: it has a ':' or '/'): the lines go into that
 * file instead, each appended with the file opened and closed again, so it
 * can be read while Doom 64 runs -- a shell's redirection holds its file
 * locked until the program ends (the PiStorm's grey-screen hang,
 * 2026-11-14, could not be read). Slow per line: a test aid. */
static char trace_file[128];

int Amiga_TraceOn(void)
{
	char buf[128];

	if (trace_state < 0) {
		LONG n = GetVar((CONST_STRPTR) "Doom64Trace", (STRPTR) buf, sizeof(buf), 0);
		int i;

		trace_state = n > 0 && buf[0] != '0';
		for (i = 0; trace_state && i < n; i++) {
			if (buf[i] == ':' || buf[i] == '/') {
				BPTR fh;

				strncpy(trace_file, buf, sizeof(trace_file) - 1);
				fh = Open((CONST_STRPTR) trace_file, MODE_NEWFILE);   /* a fresh one */
				if (fh)
					Close(fh);
				else
					trace_file[0] = 0;
				break;
			}
		}
	}
	return trace_state;
}

void Amiga_Trace(const char *fmt, ...)
{
	char buf[256];
	va_list va;

	if (!Amiga_TraceOn())
		return;
	va_start(va, fmt);
	vsnprintf(buf, sizeof(buf), fmt, va);
	va_end(va);
	if (trace_file[0]) {
		BPTR fh = Open((CONST_STRPTR) trace_file, MODE_READWRITE);

		if (fh) {
			Seek(fh, 0, OFFSET_END);
			Write(fh, buf, (LONG) strlen(buf));
			Close(fh);
		}
		return;
	}
	KPutStr((CONST_STRPTR) buf);
}
