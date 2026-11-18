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
 *   synth_test <DOOMSND.DLS> <DOOM64.WAD> <SONG> <seconds> bench
 *              [master <Q16>] [rate <Hz>] [voices <n>]
 *       the same render timed in buffers of BENCH_FRAMES frames, as the
 *       game's mixer asks for them (its "[synth]" line): only the messages
 *       and the voices are timed, not the clearing or the checksum. Prints
 *       the average and the longest buffer and an FNV-1a checksum of the
 *       clipped 16-bit output -- the same number on every machine that
 *       renders the same bytes. Built for the Amiga with the game's flags
 *       by gmake synth-bench (build/synth/SynthBench; the EClock there).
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

#define BENCH_FRAMES 1024       /* the game's mixer buffer: 46 ms at 22,050 Hz */

#ifdef __amigaos__
#include <exec/types.h>
#include <devices/timer.h>
#include <proto/exec.h>
#include <proto/timer.h>

struct Device *TimerBase;
static struct timerequest bench_io;
static int bench_open;

/* seconds on the EClock; -1: no timer.device */
static double Now(void)
{
	struct EClockVal ev;
	ULONG f;

	if (!bench_open) {
		if (OpenDevice((CONST_STRPTR) TIMERNAME, UNIT_MICROHZ, (struct IORequest *) &bench_io, 0) != 0)
			return -1.0;
		TimerBase = bench_io.tr_node.io_Device;
		bench_open = 1;
	}
	f = ReadEClock(&ev);
	return ((double) ev.ev_hi * 4294967296.0 + (double) ev.ev_lo) / (double) f;
}

static void NowClose(void)
{
	if (bench_open)
		CloseDevice((struct IORequest *) &bench_io);
	bench_open = 0;
}
#else
#include <time.h>

static double Now(void)
{
	return (double) clock() / (double) CLOCKS_PER_SEC;
}

static void NowClose(void)
{
}
#endif

static FILE *OpenIn(const char *path)
{
	FILE *f = fopen(path, "rb");

	if (f == NULL) {
		fprintf(stderr, "synth_test: cannot open %s\n", path);
		exit(2);
	}
	return f;
}

static void ReadAt(FILE *f, long at, unsigned char *d, long n, const char *path)
{
	if (fseek(f, at, SEEK_SET) != 0 || fread(d, 1, (size_t) n, f) != (size_t) n) {
		fprintf(stderr, "synth_test: cannot read %s\n", path);
		exit(2);
	}
}

static unsigned char *ReadFile(const char *path, int *len)
{
	FILE *f = OpenIn(path);
	unsigned char *d;
	long n;

	fseek(f, 0, SEEK_END);
	n = ftell(f);
	d = malloc((size_t) n + 1);
	if (d == NULL) {
		fprintf(stderr, "synth_test: no memory for %s\n", path);
		exit(2);
	}
	ReadAt(f, 0, d, n, path);
	fclose(f);
	*len = (int) n;
	return d;
}

static unsigned int Le32(const unsigned char *p)
{
	return (unsigned int) p[0] | ((unsigned int) p[1] << 8) |
	       ((unsigned int) p[2] << 16) | ((unsigned int) p[3] << 24);
}

/* one lump of a WAD, read from the file (not the whole WAD: 15 MB) */
static unsigned char *Lump(const char *path, const char *name, int *len)
{
	FILE *f = OpenIn(path);
	unsigned char head[12], e[16], *d;
	unsigned int count, table, i;
	char nm[9];

	ReadAt(f, 0, head, 12, path);
	count = Le32(head + 4);
	table = Le32(head + 8);
	for (i = 0; i < count; i++) {
		ReadAt(f, (long) (table + 16 * i), e, 16, path);
		memcpy(nm, e + 8, 8);
		nm[8] = 0;
		if (strcasecmp(nm, name) == 0) {
			d = malloc(Le32(e + 4) + 1);
			if (d == NULL) {
				fprintf(stderr, "synth_test: no memory for %s\n", name);
				exit(2);
			}
			ReadAt(f, (long) Le32(e), d, (long) Le32(e + 4), path);
			fclose(f);
			*len = (int) Le32(e + 4);
			return d;
		}
	}
	fprintf(stderr, "synth_test: no lump %s\n", name);
	exit(2);
}

/* FNV-1a over a 16-bit sample, low byte first (as in the WAV) */
static unsigned int Fnv(unsigned int h, int x)
{
	h = (h ^ (unsigned int) (x & 0xff)) * 16777619u;
	h = (h ^ (unsigned int) ((x >> 8) & 0xff)) * 16777619u;
	return h;
}

static int Bench(struct Smf *smf, struct DlsSynth *syn, unsigned int frames, const char *song, int rate)
{
	static int acc[BENCH_FRAMES * 2];
	struct SmfEvent ev;
	unsigned int at = 0, f, i, n, buffers = 0, hash = 2166136261u;
	double t0, t1, total = 0.0, longest = 0.0;
	long clipped = 0;

	frames -= frames % BENCH_FRAMES;
	if (Now() < 0.0) {
		fprintf(stderr, "synth_test: no timer.device\n");
		return 2;
	}
	while (at < frames) {
		memset(acc, 0, sizeof(acc));
		t0 = Now();
		for (f = 0; f < BENCH_FRAMES; f += DLS_SEGMENT) {
			while (Smf_Next(smf, at + f, &ev))
				Dls_Event(syn, ev.status, ev.d1, ev.d2);
			Dls_Segment(syn, acc + 2 * f);
		}
		t1 = Now();
		total += t1 - t0;
		if (t1 - t0 > longest)
			longest = t1 - t0;
		buffers++;
		n = BENCH_FRAMES * 2;
		for (i = 0; i < n; i++) {
			int x = acc[i];

			if (x > 32767) {
				x = 32767;
				clipped++;
			} else if (x < -32768) {
				x = -32768;
				clipped++;
			}
			hash = Fnv(hash, x);
		}
		at += BENCH_FRAMES;
	}
	NowClose();
	printf("%s bench: %u frames at %d Hz, %u buffers of %d: %.0f us a buffer on average "
	       "(%.1f%% of %.1f ms), %.0f us the longest, %.2f s in all; voices at most %d, "
	       "clipped %ld, checksum %08x\n", song, frames, rate, buffers, BENCH_FRAMES,
	       buffers ? total * 1e6 / buffers : 0.0,
	       buffers ? 100.0 * total / buffers / ((double) BENCH_FRAMES / rate) : 0.0,
	       1000.0 * BENCH_FRAMES / rate, longest * 1e6, total, syn->peak_voices, clipped, hash);
	return 0;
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
	unsigned char *dls, *song;
	int dlen, slen, rate = 22050, master = 65536, i, nframes = 0, voices = DLS_VOICES;
	unsigned int frames, at, seg;
	double seconds, sum = 0.0;
	int acc[DLS_SEGMENT * 2];
	long peak = 0, clipped = 0;
	FILE *out = NULL;

	if (argc < 6) {
		fprintf(stderr, "usage: synth_test DLS WAD SONG SECONDS events|wav OUT|bench [master Q16] [rate HZ]\n");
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
	song = Lump(argv[2], argv[3], &slen);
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
	if (strcmp(argv[5], "bench") != 0 && (strcmp(argv[5], "wav") != 0 || argc < 7)) {
		fprintf(stderr, "synth_test: events, wav OUT or bench\n");
		return 2;
	}
	dls = ReadFile(argv[1], &dlen);
	if (!Dls_Load(&bank, dls, dlen)) {
		fprintf(stderr, "synth_test: %s is not a DLS file this synthesizer plays\n", argv[1]);
		return 1;
	}
	Dls_Init(&syn, &bank, rate);
	syn.master = master;
	syn.maxvoices = voices;
	if (strcmp(argv[5], "bench") == 0)
		return Bench(&smf, &syn, frames, argv[3], rate);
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
