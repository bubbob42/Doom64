/*
 * smf_seq.c -- Doom 64 for AmigaOS: a Standard MIDI File read in samples
 * (docs/concept-dls-synth.md).
 *
 * The tracks play as upstream's sequencer reads them and as
 * amiga/music_camd.c and tools/midi_check.py's reference do: each track on
 * its own, the earliest tick first (ties: the lower track), Doom 64's loop
 * events (meta 0x7F: 00 23 marks the track's loop point, 00 20 jumps back
 * to it, running status kept), the tempo from FF 51 for every track from
 * its tick on. Times are samples: the tick's sample is kept as 16.16 in 64
 * bits from the last tempo change, so nothing drifts and every machine
 * gets the same numbers.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include <stddef.h>

#include "smf_seq.h"

#define SMF_META_STEPS 4000     /* non-channel events in one call: a loop of
				   zero deltas must not lock the caller up */

static unsigned int Be32(const unsigned char *p)
{
	return ((unsigned int) p[0] << 24) | ((unsigned int) p[1] << 16) |
	       ((unsigned int) p[2] << 8) | p[3];
}

/* a variable-length quantity; -1 at the track's end or a broken one */
static int Vlq(struct SmfTrack *t)
{
	int v = 0, i, b;

	for (i = 0; i < 4; i++) {
		if (t->pos >= t->end)
			return -1;
		b = *t->pos++;
		v = (v << 7) | (b & 0x7f);
		if (!(b & 0x80))
			return v;
	}
	return -1;
}

static void Delta(struct SmfTrack *t)
{
	int v = Vlq(t);

	if (v < 0)
		t->on = 0;
	else
		t->tick += (unsigned int) v;
}

static void SetTempo(struct Smf *s, unsigned int tempo)
{
	s->spt16 = (((long long) tempo * s->rate) << 16) / ((long long) s->division * 1000000);
}

int Smf_Start(struct Smf *s, const unsigned char *song, int len, int rate)
{
	const unsigned char *p, *end = song + len;
	unsigned int hl, tl;
	int ntr, i;

	s->ntracks = 0;
	s->done = 1;
	if (len < 14 || song[0] != 'M' || song[1] != 'T' || song[2] != 'h' || song[3] != 'd')
		return 0;
	hl = Be32(song + 4);
	ntr = (song[10] << 8) | song[11];
	s->division = (song[12] << 8) | song[13];
	if (s->division == 0 || (s->division & 0x8000) || hl > (unsigned int) len)
		return 0;       /* SMPTE time is not read */
	p = song + 8 + hl;
	for (i = 0; i < ntr && s->ntracks < SMF_TRACKS; i++) {
		if (end - p < 8)
			break;
		tl = Be32(p + 4);
		if (tl > (unsigned int) (end - p - 8))
			tl = (unsigned int) (end - p - 8);
		s->t[s->ntracks].pos = p + 8;
		s->t[s->ntracks].end = p + 8 + tl;
		s->t[s->ntracks].jump = NULL;
		s->t[s->ntracks].tick = 0;
		s->t[s->ntracks].run = 0;
		s->t[s->ntracks].on = 1;
		Delta(&s->t[s->ntracks]);
		s->ntracks++;
		p += 8 + tl;
	}
	s->rate = rate;
	s->at16 = 0;
	s->at_tick = 0;
	SetTempo(s, 500000);
	s->done = 0;
	return 1;
}

int Smf_Next(struct Smf *s, unsigned int now, struct SmfEvent *ev)
{
	struct SmfTrack *t;
	long long when16;
	unsigned int when;
	int i, steps, st, mt, ln, n;

	for (steps = 0; steps < SMF_META_STEPS; steps++) {
		t = NULL;
		for (i = 0; i < s->ntracks; i++)
			if (s->t[i].on && (t == NULL || s->t[i].tick < t->tick))
				t = &s->t[i];
		if (t == NULL) {
			s->done = 1;
			return 0;
		}
		when16 = s->at16 + (long long) (t->tick - s->at_tick) * s->spt16;
		when = (unsigned int) ((when16 + 32768) >> 16);
		if (when > now)
			return 0;
		if (t->pos >= t->end) {
			t->on = 0;
			continue;
		}
		if (*t->pos & 0x80) {
			st = *t->pos++;
			if (st < 0xf0)
				t->run = st;
		} else {
			st = t->run;
		}
		if (st == 0xff) {
			if (t->pos >= t->end) {
				t->on = 0;
				continue;
			}
			mt = *t->pos++;
			ln = Vlq(t);
			if (ln < 0 || ln > t->end - t->pos) {
				t->on = 0;
				continue;
			}
			if (mt == 0x51 && ln == 3) {
				unsigned int tempo = ((unsigned int) t->pos[0] << 16) |
						     ((unsigned int) t->pos[1] << 8) | t->pos[2];

				if (tempo) {
					s->at16 = when16;
					s->at_tick = t->tick;
					SetTempo(s, tempo);
				}
			} else if (mt == 0x2f) {
				t->on = 0;
				continue;
			} else if (mt == 0x7f && ln >= 2 && t->pos[0] == 0) {
				if (t->pos[1] == 0x23) {
					t->jump = t->pos + ln;
				} else if (t->pos[1] == 0x20 && t->jump != NULL) {
					t->pos = t->jump;
					Delta(t);
					continue;
				}
			}
			t->pos += ln;
			Delta(t);
			continue;
		}
		if (st == 0xf0 || st == 0xf7) {
			ln = Vlq(t);
			if (ln < 0 || ln > t->end - t->pos) {
				t->on = 0;
				continue;
			}
			t->pos += ln;
			Delta(t);
			continue;
		}
		if (st < 0x80) {
			t->on = 0;      /* data without a status */
			continue;
		}
		n = ((st & 0xf0) == 0xc0 || (st & 0xf0) == 0xd0) ? 1 : 2;
		if (t->end - t->pos < n) {
			t->on = 0;
			continue;
		}
		ev->status = st;
		ev->d1 = t->pos[0] & 0x7f;
		ev->d2 = n == 2 ? (t->pos[1] & 0x7f) : 0;
		ev->sample = when;
		t->pos += n;
		Delta(t);
		return 1;
	}
	return 0;
}
