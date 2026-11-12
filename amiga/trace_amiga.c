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

static int trace_state = -1;

int Amiga_TraceOn(void)
{
	char buf[8];

	if (trace_state < 0)
		trace_state = GetVar((CONST_STRPTR) "Doom64Trace", (STRPTR) buf, sizeof(buf), 0) > 0 &&
			      buf[0] != '0';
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
	KPutStr((CONST_STRPTR) buf);
}
