/*
 * music_dls.c -- Doom 64 for AmigaOS: the music through Paula or AHI,
 * DOOMSND.DLS played in the effects mixer (docs/concept-dls-synth.md).
 *
 * Options > Sound > Music: Built-in (s_midi 3). music_camd.c, the music's
 * hub, switches it on and off and hands the songs over; the mixer process
 * (i_audio_amiga.c) calls Amiga_SynthMix for every buffer it mixes:
 *   - the game's task reads DOOMSND.DLS (I_FindDataFile: beside the
 *     program, Doom64Data, the current directory) into memory of its own,
 *     parses it (amiga/dls_synth.c turns its samples to native byte order)
 *     and only then gives it to the mixer;
 *   - a song is read from the WAD by the game's task and handed over; the
 *     mixer starts it at its next buffer: All Notes Off and Reset All
 *     Controllers on the 16 channels first (as music_camd.c's NotesOff), so
 *     the last song's notes fade out in their releases;
 *   - the sequencer (amiga/smf_seq.c) runs in samples inside the mixer:
 *     the messages due at each segment's first frame, then the voices --
 *     every event on its 32-frame segment, the same bytes on every machine
 *     (the host's gmake synth-check renders them);
 *   - the pause holds the song and its voices (silence, nothing advances);
 *     Music Volume is the synthesizer's master gain;
 *   - the mixer's time for the music is counted (EClock) and logged when
 *     the music is switched off or the game quits.
 * The mixer holds syn_sem while it uses the synthesizer, so the game's task
 * can free it only between two buffers.
 *
 * Doom64MusicDump=<file>,<seconds> (a test aid, test/auto/MusicBuiltin): the
 * music the mixer made for the first song, from its start, written when the
 * music is switched off or the game quits -- a WAV laid out as the host's
 * test/host/synth_test writes the same song, so the two compare byte for
 * byte.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include "doomdef.h"
#include "i_system.h"

#include <exec/types.h>
#include <exec/memory.h>
#include <exec/semaphores.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>

#include <stdlib.h>
#include <string.h>

#include "smf_seq.h"
#include "dls_synth.h"

/* the master gain at Music Volume 100 (Q16): the loudest song (MUSAMB20)
 * peaks at -3 dBFS (MEASURED 2026-11-17, gmake synth-check) */
#define SYN_MASTER  28672

static struct SignalSemaphore syn_sem;
static int syn_inited;

/* owned by the game's task; used by the mixer under syn_sem */
static UBYTE *syn_file;
static ULONG syn_file_len;
static struct DlsBank *syn_bank;
static struct DlsSynth *syn;
static int syn_on;

/* commands, under syn_sem */
static UBYTE *cmd_song;         /* handed over, not yet started */
static int cmd_len;
static int cmd_new;             /* cmd_song (or a stop, NULL) waits */
static int cmd_paused;
static int cmd_volume = 80;
static int cmd_voices = DLS_VOICES;

/* the mixer's (under syn_sem) */
static UBYTE *p_song;
static int p_len;
static struct Smf p_smf;
static ULONG p_pos;             /* samples since the song's start */
static int p_playing;

/* the cost */
static ULONG cost_ticks, cost_buffers, cost_max;
static int cost_voices;

/* Doom64MusicDump */
static char dump_path[128];
static UBYTE *dump_buf;
static ULONG dump_frames, dump_max;
static int dump_rate, dump_on, dump_done, dump_songs;

static void DumpOpen(void)
{
	char var[160];
	char *comma;
	LONG n;
	int secs;

	n = GetVar((CONST_STRPTR) "Doom64MusicDump", (STRPTR) var, sizeof(var), 0);
	if (n <= 0 || dump_buf != NULL)
		return;
	comma = strchr(var, ',');
	secs = comma != NULL ? atoi(comma + 1) : 30;
	if (comma != NULL)
		*comma = 0;
	if (secs < 1 || secs > 120)
		secs = 30;
	strncpy(dump_path, var, sizeof(dump_path) - 1);
	dump_path[sizeof(dump_path) - 1] = 0;
	dump_max = (ULONG) secs * 22168;
	dump_buf = AllocVec(dump_max * 4, MEMF_ANY);
	dump_frames = 0;
	dump_on = dump_done = dump_songs = 0;
	I_Printf("[music] Doom64MusicDump: the first song's %d s into %s%s\n", secs, dump_path,
		 dump_buf == NULL ? " -- no memory" : "");
}

static void Put32(UBYTE *p, ULONG v)
{
	p[0] = (UBYTE) v;
	p[1] = (UBYTE) (v >> 8);
	p[2] = (UBYTE) (v >> 16);
	p[3] = (UBYTE) (v >> 24);
}

static void DumpWrite(void)
{
	UBYTE h[44];
	BPTR fh;

	if (dump_buf == NULL)
		return;
	memcpy(h, "RIFF\0\0\0\0WAVEfmt \20\0\0\0\1\0\2\0", 24);
	Put32(h + 4, 36 + dump_frames * 4);
	Put32(h + 24, (ULONG) dump_rate);
	Put32(h + 28, (ULONG) dump_rate * 4);
	h[32] = 4;
	h[33] = 0;
	h[34] = 16;
	h[35] = 0;
	memcpy(h + 36, "data", 4);
	Put32(h + 40, dump_frames * 4);
	fh = Open((CONST_STRPTR) dump_path, MODE_NEWFILE);
	if (fh != 0) {
		Write(fh, h, 44);
		Write(fh, dump_buf, (LONG) (dump_frames * 4));
		Close(fh);
		I_Printf("[music] Doom64MusicDump: %lu frames at %d Hz written to %s\n",
			 (unsigned long) dump_frames, dump_rate, dump_path);
	} else {
		I_Printf("[music] Doom64MusicDump: %s could not be written\n", dump_path);
	}
	FreeVec(dump_buf);
	dump_buf = NULL;
}

/* the mixer's: a song starts from its beginning */
static void DumpSongStart(int restart)
{
	if (dump_buf == NULL || dump_done)
		return;
	if (!restart && dump_songs++ > 0) {
		dump_on = 0;    /* the first song only */
		dump_done = 1;
		return;
	}
	dump_frames = 0;
	dump_rate = syn->rate;
	dump_on = 1;
}

/* the mixer's: one segment of music (acc holds only the music yet) */
static void DumpSegment(const int *acc)
{
	UBYTE *p;
	int i, x;

	if (!dump_on || dump_frames + DLS_SEGMENT > dump_max)
		return;
	p = dump_buf + dump_frames * 4;
	for (i = 0; i < DLS_SEGMENT * 2; i++) {
		x = acc[i];
		if (x > 32767)
			x = 32767;
		else if (x < -32768)
			x = -32768;
		*p++ = (UBYTE) x;
		*p++ = (UBYTE) (x >> 8);
	}
	dump_frames += DLS_SEGMENT;
}

void Amiga_SynthInit(void)
{
	if (syn_inited)
		return;
	InitSemaphore(&syn_sem);
	syn_inited = 1;
}

/* the whole file into memory of its own; NULL with the reason said */
static UBYTE *ReadWhole(const char *path, ULONG *len)
{
	BPTR fh;
	LONG size;
	UBYTE *buf = NULL;

	fh = Open((CONST_STRPTR) path, MODE_OLDFILE);
	if (fh == 0)
		return NULL;
	if (Seek(fh, 0, OFFSET_END) >= 0)
		size = Seek(fh, 0, OFFSET_BEGINNING);
	else
		size = -1;
	if (size > 0)
		buf = AllocVec((ULONG) size, MEMF_ANY);
	if (buf != NULL && Read(fh, buf, size) != size) {
		FreeVec(buf);
		buf = NULL;
	}
	Close(fh);
	*len = buf != NULL ? (ULONG) size : 0;
	return buf;
}

static void FreeSongs(void)
{
	if (cmd_song != NULL)
		FreeVec(cmd_song);
	cmd_song = NULL;
	if (p_song != NULL)
		FreeVec(p_song);
	p_song = NULL;
	p_playing = 0;
}

void Amiga_SynthReport(void)
{
	unsigned long freq = 0;

	if (cost_buffers == 0)
		return;
	Amiga_EClock(&freq);
	if (freq == 0)
		freq = 709379;
	I_Printf("[music] built-in: %lu buffers, %lu us each on average, %lu us at most, "
		 "%d voices at most\n", (unsigned long) cost_buffers,
		 (unsigned long) ((double) cost_ticks / cost_buffers * 1e6 / freq),
		 (unsigned long) ((double) cost_max * 1e6 / freq), cost_voices);
	cost_ticks = cost_buffers = cost_max = 0;
	cost_voices = 0;
}

int Amiga_SynthOn(void)
{
	char *path;
	UBYTE *file;
	ULONG len;
	struct DlsBank *bank;
	struct DlsSynth *s;

	Amiga_SynthInit();
	if (syn_on)
		return 1;
	path = I_FindDataFile("DOOMSND.DLS");
	if (path == NULL) {
		I_Printf("[music] built-in: no DOOMSND.DLS beside the program, in Doom64Data or "
			 "here -- copy it from the game's files (GOGExtract does)\n");
		return 0;
	}
	file = ReadWhole(path, &len);
	if (file == NULL) {
		I_Printf("[music] built-in: %s could not be read (memory: it needs %ld KB)\n", path,
			 (long) (AvailMem(MEMF_LARGEST) / 1024));
		free(path);
		return 0;
	}
	bank = AllocVec(sizeof(*bank), MEMF_ANY | MEMF_CLEAR);
	s = AllocVec(sizeof(*s), MEMF_ANY | MEMF_CLEAR);
	if (bank == NULL || s == NULL || !Dls_Load(bank, file, (int) len)) {
		I_Printf("[music] built-in: %s\n", bank == NULL || s == NULL ? "no memory" :
			 "DOOMSND.DLS is not a sound bank this synthesizer plays");
		if (bank != NULL)
			FreeVec(bank);
		if (s != NULL)
			FreeVec(s);
		FreeVec(file);
		free(path);
		return 0;
	}
	I_Printf("[music] built-in: %s, %d instruments, %d waves (%lu KB)%s\n", path, bank->ninstr,
		 bank->nwaves, (unsigned long) (len / 1024),
		 bank->skipped ? ", some parts not played" : "");
	free(path);
	Dls_Init(s, bank, 22050);
	DumpOpen();
	ObtainSemaphore(&syn_sem);
	syn_file = file;
	syn_file_len = len;
	syn_bank = bank;
	syn = s;
	syn_on = 1;
	cmd_new = 0;
	p_playing = 0;
	ReleaseSemaphore(&syn_sem);
	return 1;
}

void Amiga_SynthOff(void)
{
	UBYTE *file;
	struct DlsBank *bank;
	struct DlsSynth *s;

	if (!syn_inited || !syn_on)
		return;
	ObtainSemaphore(&syn_sem);      /* the mixer is between two buffers */
	file = syn_file;
	bank = syn_bank;
	s = syn;
	syn_file = NULL;
	syn_bank = NULL;
	syn = NULL;
	syn_on = 0;
	FreeSongs();
	cmd_new = 0;
	ReleaseSemaphore(&syn_sem);
	Amiga_SynthReport();
	DumpWrite();
	FreeVec(s);
	FreeVec(bank);
	FreeVec(file);
}

int Amiga_SynthActive(void)
{
	return syn_on;
}

/* the song (memory of the caller's, handed over); NULL: stop */
void Amiga_SynthSong(UBYTE *song, int len)
{
	if (!syn_inited || !syn_on) {
		if (song != NULL)
			FreeVec(song);
		return;
	}
	ObtainSemaphore(&syn_sem);
	if (cmd_song != NULL)
		FreeVec(cmd_song);
	cmd_song = song;
	cmd_len = len;
	cmd_new = 1;
	ReleaseSemaphore(&syn_sem);
}

void Amiga_SynthPause(int pause)
{
	if (!syn_inited)
		return;
	ObtainSemaphore(&syn_sem);
	cmd_paused = pause ? 1 : 0;
	ReleaseSemaphore(&syn_sem);
}

/* s_synthvoices: the voices new notes may take, 8..DLS_VOICES (fewer cost
 * less on a slow machine; the busiest song, MUSINTRO, wants 24) */
void Amiga_SynthVoices(int voices)
{
	if (voices < 8)
		voices = 8;
	if (voices > DLS_VOICES)
		voices = DLS_VOICES;
	if (!syn_inited) {
		cmd_voices = voices;
		return;
	}
	ObtainSemaphore(&syn_sem);
	cmd_voices = voices;
	ReleaseSemaphore(&syn_sem);
}

void Amiga_SynthVolume(int volume)
{
	if (!syn_inited) {
		cmd_volume = volume;
		return;
	}
	ObtainSemaphore(&syn_sem);
	cmd_volume = volume;
	ReleaseSemaphore(&syn_sem);
}

/* the mixer's process: `frames' (a multiple of DLS_SEGMENT) of music added
 * into acc (stereo ints); 0 when nothing was added */
int Amiga_SynthMix(int *acc, int frames, int rate)
{
	struct SmfEvent ev;
	unsigned long t0, t1;
	int f, ch, n;

	if (!syn_inited)
		return 0;
	ObtainSemaphore(&syn_sem);
	if (!syn_on || syn == NULL) {
		ReleaseSemaphore(&syn_sem);
		return 0;
	}
	t0 = Amiga_EClock(NULL);
	if (syn->rate != rate) {
		/* another output (Paula 22,168 Hz, AHI 22,050 Hz): the voices and
		 * the song from their start at the new rate */
		Dls_Init(syn, syn_bank, rate);
		if (p_song != NULL && Smf_Start(&p_smf, p_song, p_len, rate)) {
			p_pos = 0;
			p_playing = 1;
			DumpSongStart(1);
		}
	}
	if (cmd_new) {
		for (ch = 0; ch < 16; ch++) {
			Dls_Event(syn, 0xb0 | ch, 123, 0);
			Dls_Event(syn, 0xb0 | ch, 121, 0);
		}
		if (p_song != NULL)
			FreeVec(p_song);
		p_song = cmd_song;
		p_len = cmd_len;
		cmd_song = NULL;
		cmd_new = 0;
		p_playing = p_song != NULL && Smf_Start(&p_smf, p_song, p_len, syn->rate);
		p_pos = 0;
		if (p_playing)
			DumpSongStart(0);
	}
	if (cmd_paused || (!p_playing && Dls_Active(syn) == 0)) {
		ReleaseSemaphore(&syn_sem);
		return 0;
	}
	syn->master = (int) ((long) SYN_MASTER * cmd_volume / 100);
	syn->maxvoices = cmd_voices;
	for (f = 0; f + DLS_SEGMENT <= frames; f += DLS_SEGMENT) {
		if (p_playing) {
			while (Smf_Next(&p_smf, p_pos, &ev))
				Dls_Event(syn, ev.status, ev.d1, ev.d2);
			if (p_smf.done)
				p_playing = 0;
			p_pos += DLS_SEGMENT;
		}
		Dls_Segment(syn, acc + 2 * f);
		DumpSegment(acc + 2 * f);
	}
	n = syn->peak_voices;
	ReleaseSemaphore(&syn_sem);
	t1 = Amiga_EClock(NULL);
	cost_ticks += t1 - t0;
	if (t1 - t0 > cost_max)
		cost_max = t1 - t0;
	cost_buffers++;
	if (n > cost_voices)
		cost_voices = n;
	return 1;
}
