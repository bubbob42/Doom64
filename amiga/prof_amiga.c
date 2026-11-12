/*
 * prof_amiga.c -- Doom 64 for AmigaOS: a PC profile of a played level.
 *
 * With the variable Doom64Profile=<file> set, the game task is sampled
 * every 5 ms by RadeonGL's PC sampler (../RadeonGL/glsmoke/pcprof.c, the
 * one GLQuake and GLTron use), from the first frame of a level until
 * -quitafter ends the run (or the program quits). The file holds two
 * anchors -- minigl.library's glTexCoord2f hook and this program's main --
 * from which tools/prof_report.py places the library and the program:
 *
 *   python3 tools/prof_report.py <file> dist/Doom64/Doom64 \
 *       [--libfuncs <function list of the minigl.library that ran>]
 *
 * Doom64ProfileLongs=n (64..512) keeps more longwords per sample for deep
 * call chains; the sample count shrinks so the buffer stays ~3 MB.
 *
 * Only the game task is sampled: the sound mixer is a process of its own,
 * so profile with -nosound (the runner's default) unless the sound's cost
 * on the game is the question. The sampler costs a few percent: time
 * profiled runs separately.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include "pcprof.h"
#include <proto/minigl.h>
#include <proto/dos.h>

#include <stdlib.h>

int main(int argc, char *argv[]);

static char prof_path[256];
static ULONG prof_lib;
static int prof_checked;

void Amiga_ProfStart(void)
{
	char buf[16];
	ULONG longs = 64;

	if (prof_checked)
		return;
	prof_checked = 1;
	if (GetVar((CONST_STRPTR) "Doom64Profile", (STRPTR) prof_path, sizeof(prof_path), 0) <= 0)
		return;
	if (GetVar((CONST_STRPTR) "Doom64ProfileLongs", (STRPTR) buf, sizeof(buf), 0) > 0)
		longs = strtoul(buf, NULL, 10);
	if (longs < 64)
		longs = 64;
	if (longs > 512)
		longs = 512;
	prof_lib = (ULONG) MiniGLDispatch->GLTexCoord2f;
	if (!PcProf_Start(5000, 768000UL / longs, longs)) {
		Printf("profile: the sampler did not start (memory?)\n");
		prof_lib = 0;
	}
}

void Amiga_ProfStop(void)
{
	if (prof_lib == 0)
		return;
	PcProf_Stop(prof_path, prof_lib, (ULONG) main);
	prof_lib = 0;
}
