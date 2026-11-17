/*
 * synth_test.c -- host harness for amiga/smf_seq.c and amiga/dls_synth.c
 * (docs/concept-dls-synth.md; gmake synth-check runs it through
 * tools/synth_check.py).
 *
 *   synth_test <DOOMSND.DLS> <DOOM64.WAD> <SONG> <seconds> events
 *       the sequencer's channel messages, "sample status d1 d2" a line
 *   synth_test <DOOMSND.DLS> <DOOM64.WAD> <SONG> <seconds> wav <out.wav>
 *              [master <Q16>] [rate <Hz>]
 *       the song rendered as the game's mixer renders it: per segment of
 *       DLS_SEGMENT frames, the messages due at its first frame, then the
 *       voices; 16-bit stereo, clipped as the mixer clips. Prints the peak
 *       (before clipping), the clipped samples, the RMS, the most voices.
 *       [frames <n>]: exactly n frames instead of the seconds (the length
 *       of a Doom64MusicDump from the game). [voices <n>]: the voices new
 *       notes may take (s_synthvoices).
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "smf_seq.h"
#include "dls_synth.h"

static unsigned char *ReadFile(const char *path, int *len)
{
	FILE *f = fopen(path, "rb");
	unsigned char *d;
	long n;

	if (f == NULL) {
		fprintf(stderr, "synth_test: cannot open %s\n", path);
		exit(2);
	}
	fseek(f, 0, SEEK_END);
	n = ftell(f);
	fseek(f, 0, SEEK_SET);
	d = malloc((size_t) n + 1);
	if (d == NULL || fread(d, 1, (size_t) n, f) != (size_t) n) {
		fprintf(stderr, "synth_test: cannot read %s\n", path);
		exit(2);
	}
	fclose(f);
	*len = (int) n;
	return d;
}

static unsigned int Le32(const unsigned char *p)
{
	return (unsigned int) p[0] | ((unsigned int) p[1] << 8) |
	       ((unsigned int) p[2] << 16) | ((unsigned int) p[3] << 24);
}

static unsigned char *Lump(const unsigned char *wad, int wlen, const char *name, int *len)
{
	unsigned int count = Le32(wad + 4), table = Le32(wad + 8), i;
	char nm[9];

	for (i = 0; i < count && table + 16 * (i + 1) <= (unsigned int) wlen; i++) {
		const unsigned char *e = wad + table + 16 * i;

		memcpy(nm, e + 8, 8);
		nm[8] = 0;
		if (strcasecmp(nm, name) == 0) {
			unsigned char *d = malloc(Le32(e + 4) + 1);

			memcpy(d, wad + Le32(e), Le32(e + 4));
			*len = (int) Le32(e + 4);
			return d;
		}
	}
	fprintf(stderr, "synth_test: no lump %s\n", name);
	exit(2);
}

static void Put16(FILE *f, int v)
{
	fputc(v & 0xff, f);
	fputc((v >> 8) & 0xff, f);
}

static void Put32(FILE *f, unsigned int v)
{
	Put16(f, (int) (v & 0xffff));
	Put16(f, (int) (v >> 16));
}

int main(int argc, char **argv)
{
	static struct DlsBank bank;
	static struct DlsSynth syn;
	struct Smf smf;
	struct SmfEvent ev;
	unsigned char *dls, *wad, *song;
	int dlen, wlen, slen, rate = 22050, master = 65536, i, nframes = 0, voices = DLS_VOICES;
	unsigned int frames, at, seg;
	double seconds, sum = 0.0;
	int acc[DLS_SEGMENT * 2];
	long peak = 0, clipped = 0;
	FILE *out = NULL;

	if (argc < 6) {
		fprintf(stderr, "usage: synth_test DLS WAD SONG SECONDS events|wav OUT [master Q16] [rate HZ]\n");
		return 2;
	}
	seconds = atof(argv[4]);
	for (i = 6; i + 1 < argc; i++) {
		if (strcmp(argv[i], "master") == 0)
			master = atoi(argv[++i]);
		else if (strcmp(argv[i], "rate") == 0)
			rate = atoi(argv[++i]);
		else if (strcmp(argv[i], "frames") == 0)
			nframes = atoi(argv[++i]);
		else if (strcmp(argv[i], "voices") == 0)
			voices = atoi(argv[++i]);
	}
	dls = ReadFile(argv[1], &dlen);
	wad = ReadFile(argv[2], &wlen);
	song = Lump(wad, wlen, argv[3], &slen);
	if (!Smf_Start(&smf, song, slen, rate)) {
		fprintf(stderr, "synth_test: %s is not a MIDI file\n", argv[3]);
		return 1;
	}
	frames = nframes > 0 ? (unsigned int) nframes : (unsigned int) (seconds * rate);

	if (strcmp(argv[5], "events") == 0) {
		while (Smf_Next(&smf, frames, &ev))
			printf("%u %d %d %d\n", ev.sample, ev.status, ev.d1, ev.d2);
		return 0;
	}
	if (strcmp(argv[5], "wav") != 0 || argc < 7) {
		fprintf(stderr, "synth_test: events or wav OUT\n");
		return 2;
	}
	if (!Dls_Load(&bank, dls, dlen)) {
		fprintf(stderr, "synth_test: %s is not a DLS file this synthesizer plays\n", argv[1]);
		return 1;
	}
	Dls_Init(&syn, &bank, rate);
	syn.master = master;
	syn.maxvoices = voices;
	out = fopen(argv[6], "wb");
	if (out == NULL) {
		fprintf(stderr, "synth_test: cannot write %s\n", argv[6]);
		return 2;
	}
	frames -= frames % DLS_SEGMENT;
	fwrite("RIFF", 1, 4, out);
	Put32(out, 36 + frames * 4);
	fwrite("WAVEfmt ", 1, 8, out);
	Put32(out, 16);
	Put16(out, 1);
	Put16(out, 2);
	Put32(out, (unsigned int) rate);
	Put32(out, (unsigned int) rate * 4);
	Put16(out, 4);
	Put16(out, 16);
	fwrite("data", 1, 4, out);
	Put32(out, frames * 4);
	for (at = 0; at < frames; at += DLS_SEGMENT) {
		while (Smf_Next(&smf, at, &ev))
			Dls_Event(&syn, ev.status, ev.d1, ev.d2);
		memset(acc, 0, sizeof(acc));
		Dls_Segment(&syn, acc);
		for (seg = 0; seg < DLS_SEGMENT * 2; seg++) {
			int x = acc[seg];

			if (labs(x) > peak)
				peak = labs(x);
			sum += (double) x * x;
			if (x > 32767) {
				x = 32767;
				clipped++;
			} else if (x < -32768) {
				x = -32768;
				clipped++;
			}
			Put16(out, x);
		}
	}
	fclose(out);
	printf("%s: %.1f s, peak %ld (%.1f dBFS), clipped %ld, RMS %.1f dBFS, voices at most %d, "
	       "skipped %d\n", argv[3], frames / (double) rate, peak,
	       peak ? 20.0 * log10(peak / 32768.0) : -999.0, clipped,
	       sum > 0 ? 10.0 * log10(sum / (frames * 2.0) / (32768.0 * 32768.0)) : -999.0,
	       syn.peak_voices, bank.skipped);
	return 0;
}
