/*
 * smf_seq.h -- Doom 64 for AmigaOS: a Standard MIDI File read in samples
 * (docs/concept-dls-synth.md). Plain C, integer only: the same code runs
 * in the game's mixer and in the host's tests.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#ifndef SMF_SEQ_H
#define SMF_SEQ_H

#define SMF_TRACKS 32

struct SmfTrack {
	const unsigned char *pos, *end, *jump;
	unsigned int tick;          /* the next event's tick */
	int run;                    /* running status */
	int on;
};

struct Smf {
	struct SmfTrack t[SMF_TRACKS];
	int ntracks;
	int division;               /* ticks per quarter note */
	int rate;                   /* samples per second */
	long long at16;             /* the sample (16.16) of tick at_tick */
	unsigned int at_tick;
	long long spt16;            /* samples per tick, 16.16 */
	int done;                   /* every track at its end */
};

/* a channel message */
struct SmfEvent {
	int status, d1, d2;
	unsigned int sample;        /* when, in samples from the song's start */
};

/* 0: not a MIDI file this player reads */
int Smf_Start(struct Smf *s, const unsigned char *song, int len, int rate);

/* the next channel message due at or before sample `now' -- tempo, loop
 * events, SysEx and the tracks' ends are taken on the way; 1: *ev filled */
int Smf_Next(struct Smf *s, unsigned int now, struct SmfEvent *ev);

#endif
