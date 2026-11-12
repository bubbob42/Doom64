/*
 * filesplit.c -- cut a file into parts <file>.p00, .p01, ... of a given
 * size, for fetching through AmiAgent in pieces.
 *
 * The A4000D's network (USB Ethernet, Deneb PIO + asixeth) died three times
 * on 2026-11-11 while the Amiga SENT a 0.9-3 MB file in one read_file; the
 * machine itself stayed up. Pieces with pauses avoid the long burst.
 *
 *   FileSplit <file> [partsize]     (default 65536; prints the part count)
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS (from GLTron for AmigaOS); licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include <exec/types.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>

#include <stdio.h>
#include <stdlib.h>

int main(int argc, char *argv[])
{
	BPTR in, out;
	UBYTE *buf;
	LONG size, n;
	int part = 0, rc = 0;
	char name[256];

	if (argc < 2) {
		printf("usage: FileSplit <file> [partsize]\n");
		return 10;
	}
	size = (argc > 2) ? atol(argv[2]) : 65536;
	if (size < 1024)
		size = 1024;
	buf = AllocVec(size, MEMF_ANY);
	if (buf == NULL) {
		printf("FileSplit: no memory\n");
		return 20;
	}
	in = Open((CONST_STRPTR) argv[1], MODE_OLDFILE);
	if (in == 0) {
		printf("FileSplit: can't open %s\n", argv[1]);
		FreeVec(buf);
		return 20;
	}
	while ((n = Read(in, buf, size)) > 0) {
		snprintf(name, sizeof(name), "%s.p%02d", argv[1], part);
		out = Open((CONST_STRPTR) name, MODE_NEWFILE);
		if (out == 0 || Write(out, buf, n) != n) {
			printf("FileSplit: can't write %s\n", name);
			if (out != 0)
				Close(out);
			rc = 20;
			break;
		}
		Close(out);
		part++;
	}
	Close(in);
	FreeVec(buf);
	printf("%d\n", part);
	return rc;
}
