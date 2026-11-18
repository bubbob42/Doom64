/*
 * music_camd.c -- Doom 64 for AmigaOS: the music as MIDI through
 * camd.library (docs/concept-midi-camd.md).
 *
 * The 24 songs between DM_START and DM_END are Standard MIDI Files whose
 * programs 0..53 are the remaster's DLS presets. An mt32-pi with the
 * player's own DOOMSND.DLS converted to a SoundFont (tools/dls2sf2.py)
 * plays them with the original sounds, so the songs go out unchanged; only
 * the channel volumes (CC7) are scaled by Music Volume.
 *
 * A process of its own (priority 10, like the effects mixer) owns
 * camd.library, the MidiNode, the sender link to the cluster s_midicluster
 * ("out.0": camd 37.x's built-in serial driver, or a DEVS:midi driver with
 * 40.x) and a timer request. It sleeps until the next event, a command from
 * the game (Ctrl-F) or the end (Ctrl-C) -- it never spins.
 *
 *   - mt32-pi (s_midi 1): at the start the SoundFont s_midisoundfont
 *     (F0 7D 02 nn F7), 4 s later SoundFont mode (F0 7D 03 01 F7) and the
 *     music. In mt32-pi v0.12.1's source (mt32pi.cpp, soundfontsynth.cpp)
 *     the font command loads the file into the SoundFont synth at once,
 *     also while the MT-32 sounds, and does nothing when that font is
 *     loaded already ("Already selected!"); the mode command loads
 *     nothing (the configured default was loaded at the mt32-pi's boot).
 *     While a font loads, mt32-pi reads no MIDI, and afterwards it drops
 *     the note-ons that waited; 4 s after the font played clean (MEASURED
 *     2026-11-16 on the user's mt32-pi, zz_DOOMSND.SF2, 3.2 MB). The order
 *     font-then-mode keeps the MT-32 sounding until the font is there.
 *     At the end, notes off and MT-32 mode again (F0 7D 03 00 F7).
 *   - General MIDI (s_midi 2): GM System On (F0 7E 7F 09 01 F7) at the
 *     start, then the songs with their program changes through gm_program
 *     below -- a first table from the DLS samples themselves (length,
 *     loop, attack, zero crossings, periodicity, MEASURED 2026-11-16), to
 *     be set by ear (tools/midi_udp.py --gm plays a song so on an
 *     mt32-pi's GeneralUser GS).
 *   - The tracks play as upstream's sequencer reads them (i_audio.c):
 *     each on its own, with Doom 64's loop events (meta 0x7F: 00 23 sets
 *     the track's loop point, 00 20 jumps back), the tempo from FF 51.
 *   - Pause and the menu: every channel's volume to 0 and the song held;
 *     on resume the volumes come back and the held notes still sound.
 *   - A new song or a stop: All Notes Off and reset controllers on all 16
 *     channels.
 *
 * The game task reads a song from the WAD (the zone is not for other
 * tasks) into memory of its own and hands it over; the process frees it.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include "doomdef.h"
#include "doomstat.h"
#include "m_misc.h"
#include "con_cvar.h"
#include "i_system.h"
#include "sounds.h"
#include "w_wad.h"

#include <exec/types.h>
#include <exec/memory.h>
#include <exec/semaphores.h>
#include <exec/io.h>
#include <devices/timer.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/timer.h>

#include <stdio.h>
#include <string.h>

#include "camd_amiga.h"

#define MUS_TRACKS      16
#define MUS_FONT_WAIT   4000000.0   /* us after F0 7D 02 nn F7: the font loaded */
#define MUS_MAX_SLEEP   500000UL    /* the longest sleep: keeps the EClock
				       deltas short and the stages punctual */
#define MUS_EVENTS_MAX  4000        /* events in one go (a loop of zero
				       deltas must not lock the process up) */

struct Library *CamdBase;

/* General MIDI: the remaster's DLS presets 0..53 as GM programs (0-based).
 * A FIRST GUESS from the samples (length, loop, attack, zero crossings and
 * periodicity of each, where the songs use it), not chosen by ear; the
 * other values pass unchanged. tools/midi_check.py and tools/midi_udp.py
 * read this table from here. */
static const UBYTE gm_program[54] = {
	99,     /*  0 SFX_000 dark, half tonal, AMB09: FX 4 atmosphere */
	91,     /*  1 SFX_001 (unused): pad 4 choir */
	91,     /*  2 SFX_001, 6 s swell, AMB02/06: pad 4 choir */
	92,     /*  3 SFX_002, AMB02/11: pad 5 bowed */
	89,     /*  4 SFX_003 (unused): pad 2 warm */
	89,     /*  5 SFX_003 (unused): pad 2 warm */
	103,    /*  6 SFX_004 short noisy loop, AMB02: FX 8 sci-fi */
	50,     /*  7 SFX_005 (unused): synth strings 1 */
	99,     /*  8 SFX_006 noisy, slow, AMB03/10, intro: FX 4 atmosphere */
	89,     /*  9 SFX_007 low tonal drone, five songs: pad 2 warm */
	47,     /* 10 SFX_008 low, decaying, no loop: timpani */
	95,     /* 11 SFX_014 (unused): pad 8 sweep */
	94,     /* 12 SFX_010 bright tonal, AMB04/12/14: pad 7 halo */
	98,     /* 13 SFX_011 very bright tonal, AMB05/13: FX 3 crystal */
	93,     /* 14 SFX_012 bright, low root, AMB04/15: pad 6 metallic */
	95,     /* 15 SFX_013 low drone, AMB06: pad 8 sweep */
	95,     /* 16 SFX_014 low drone, slow attack: pad 8 sweep */
	101,    /* 17 SFX_015 noisy, AMB16 (one note): FX 6 goblins */
	89,     /* 18 SFX_016 sub-bass drone, AMB01/14: pad 2 warm */
	97,     /* 19 SFX_017 AMB01, title: FX 2 soundtrack */
	102,    /* 20 SFX_018 bright, AMB10, intro: FX 7 echoes */
	48,     /* 21 SFX_019 tonal, AMB06: string ensemble 1 */
	91,     /* 22 SFX_001, five songs: pad 4 choir */
	101,    /* 23 SFX_015 noisy, AMB08: FX 6 goblins */
	49,     /* 24 SFX_019, 6 s swell, AMB08/12: string ensemble 2 */
	53,     /* 25 SFX_020 tonal, 6 s swell, AMB09/11/16: voice oohs */
	49,     /* 26 SFX_019, 6 s swell, 20 s release: string ensemble 2 */
	53,     /* 27 SFX_020, 20 s release, AMB13: voice oohs */
	99,     /* 28 SFX_000, AMB15 (one note): FX 4 atmosphere */
	100,    /* 29 SFX_009 bright, AMB17: FX 5 brightness */
	89,     /* 30 SFX_016 sub-bass, AMB17/20: pad 2 warm */
	93,     /* 31 SFX_000, AMB18: pad 6 metallic */
	97,     /* 32 SFX_017, AMB20: FX 2 soundtrack */
	50,     /* 33 SFX_005, AMB20: synth strings 1 */
	47,     /* 34 SFX_008, AMB19: timpani */
	92,     /* 35 SFX_002, AMB19, done: pad 5 bowed */
	95,     /* 36 SFX_014, AMB19: pad 8 sweep */
	117,    /* 37 SFX_020 one-shot, done, title: melodic tom */
	116,    /* 38 SFX_014 one-shot (unused): taiko drum */
	116,    /* 39 SFX_014 one-shot, done, intro: taiko drum */
	11,     /* 40 SFX_021 pure tone, done, intro: vibraphone */
	14,     /* 41 SFX_022 pure bell-like tone, 744 notes: tubular bells */
	118,    /* 42 SFX_023 short, noisy: synth drum */
	116,    /* 43 SFX_024 final: taiko drum */
	119,    /* 44 SFX_025 6.7 s with a 1.6 s swell, done: reverse cymbal */
	119,    /* 45 SFX_025, final: reverse cymbal */
	55,     /* 46 SFX_026 low, 3.9 s, final: orchestra hit */
	117,    /* 47 SFX_027 final: melodic tom */
	55,     /* 48 SFX_028 3.1 s, final: orchestra hit */
	116,    /* 49 SFX_029 low, 5 s, final: taiko drum */
	116,    /* 50 SFX_030 low boom, done, final, intro: taiko drum */
	127,    /* 51 SFX_031 final: gunshot */
	118,    /* 52 SFX_032 low, final: synth drum */
	49      /* 53 SFX_019 slow swell, intro: string ensemble 2 */
};

/* --- settings --- */

static void Amiga_MusicApply(void);

/* the music device: 0 off, 1 an mt32-pi in SoundFont mode, 2 General MIDI,
 * 3 built-in (music_dls.c: DOOMSND.DLS through Paula or AHI) -- the default
 * (the user, 2026-11-18, after the A4000D's numbers: about 7% of a 68060/50
 * in a level, 16% in the intro); without DOOMSND.DLS it stays silent and
 * the menu says "No DLS" */
CVAR_CMD(s_midi, 3) {
	(void) cvar;
	Amiga_MusicApply();
}
/* the built-in music's voices (music_dls.c): 8..24 */
CVAR_CMD(s_synthvoices, 24) {
	Amiga_SynthVoices((int) cvar->value);
}
/* the camd cluster the songs go to */
CVAR(s_midicluster, out.0);
/* the mt32-pi's SoundFont index of DOOMSND.SF2 (its sorted soundfonts
 * folder: GeneralUser GS 0, zz_DOOMSND.SF2 1) */
CVAR(s_midisoundfont, 1);

void Amiga_MusicRegisterCvars(void)
{
	CON_CvarRegister(&s_midi);
	CON_CvarRegister(&s_synthvoices);
	CON_CvarRegister(&s_midicluster);
	CON_CvarRegister(&s_midisoundfont);
}

/* --- shared between the game and the music process (mus_sem) --- */

static struct SignalSemaphore mus_sem;
static struct Process *mus_proc;
static struct Task *mus_parent;
static BYTE mus_done_sig = -1;
static int mus_inited;
static int mus_stuck;           /* a process that never answered: left alone */
static int mus_cur = -1;        /* the song the game asked for last */

static volatile int mus_state;  /* 0 starting, 1 running, 2 failed */
static volatile int mus_fail;   /* 1 camd.library, 2 MidiNode, 3 link, 4 timer */
static volatile int mus_camdver, mus_camdrev;
/* something receives on the cluster (MidiLinkConnected): camd's serial
 * driver (or a DEVS:midi one) took its port. MEASURED 2026-11-16 on the
 * user's PiStorm: serial.device was open in another program, camd's
 * built-in driver could not take the port, and the music went nowhere
 * without a word -- now the log says so and the menu shows No MIDI. */
static volatile int mus_heard;
static char mus_cluster[64];
static int mus_mode;            /* s_midi when the process started */
static int mus_font;

static UBYTE *cmd_song;         /* a song handed over, not yet taken */
static ULONG cmd_len;
static int cmd_new;             /* cmd_song (or a stop: NULL) is new */
static int cmd_paused;
static int cmd_volume = 80;     /* 0..100 */

/* --- the music process --- */

struct Track {
	const UBYTE *pos, *end, *jump;
	ULONG tick;                 /* of the event at pos */
	UBYTE run;                  /* running status */
	UBYTE on;
};

static struct MidiLink *p_link;
static struct Track p_trk[MUS_TRACKS];
static int p_ntrk;
static ULONG p_div;
static double p_us_per_tick, p_at_us;
static ULONG p_at_tick;
static UBYTE *p_song;           /* owned by the process */
static ULONG p_song_len;
static int p_playing, p_paused, p_volume;
static double p_base, p_pause_at;
static UBYTE p_cc7[16];         /* the songs' own channel volumes */

static double p_clock_us;
static ULONG p_clock_last;

/* microseconds since the process started (EClock deltas; the sleeps are
 * short enough that the low longword never wraps between two calls) */
static double Clock(void)
{
	struct EClockVal ev;
	ULONG f = ReadEClock(&ev);

	p_clock_us += (double) (ULONG) (ev.ev_lo - p_clock_last) * 1e6 / (double) f;
	p_clock_last = ev.ev_lo;
	return p_clock_us;
}

static void Send(UBYTE status, UBYTE d1, UBYTE d2)
{
	PutMidi(p_link, CAMD_MSG(status, d1, d2));
}

static void SendSysEx(const UBYTE *bytes, int n)
{
	UBYTE buf[16];

	if (n > (int) sizeof(buf))
		return;
	memcpy(buf, bytes, n);
	PutSysEx(p_link, buf);
}

static UBYTE Scaled(int v)
{
	if (p_paused)
		return 0;
	return (UBYTE) ((v * p_volume + 50) / 100);
}

static void VolumeAll(void)
{
	int ch;

	for (ch = 0; ch < 16; ch++)
		Send(0xb0 | ch, 7, Scaled(p_cc7[ch]));
}

static void NotesOff(void)
{
	int ch;

	for (ch = 0; ch < 16; ch++) {
		Send(0xb0 | ch, 123, 0);    /* all notes off */
		Send(0xb0 | ch, 121, 0);    /* reset all controllers */
	}
}

static int ReadVLQ(struct Track *t, ULONG *v)
{
	ULONG x = 0;
	int i;

	for (i = 0; i < 4; i++) {
		UBYTE b;

		if (t->pos >= t->end)
			return 0;
		b = *t->pos++;
		x = (x << 7) | (b & 0x7f);
		if (!(b & 0x80)) {
			*v = x;
			return 1;
		}
	}
	return 0;
}

/* the next event's tick (the track ends when there is none) */
static void NextDelta(struct Track *t)
{
	ULONG d;

	if (!ReadVLQ(t, &d)) {
		t->on = 0;
		return;
	}
	t->tick += d;
}

static void FreeSong(void)
{
	if (p_song != NULL)
		FreeVec(p_song);
	p_song = NULL;
	p_playing = 0;
	p_ntrk = 0;
}

static ULONG Get32(const UBYTE *p)
{
	return ((ULONG) p[0] << 24) | ((ULONG) p[1] << 16) | ((ULONG) p[2] << 8) | p[3];
}

/* the song's header and tracks; 0 for no Standard MIDI File */
static int ParseSong(const UBYTE *d, ULONG len)
{
	ULONG hl, p, ntr, i;

	p_ntrk = 0;
	if (len < 14 || memcmp(d, "MThd", 4) != 0)
		return 0;
	hl = Get32(d + 4);
	ntr = ((ULONG) d[10] << 8) | d[11];
	p_div = ((ULONG) d[12] << 8) | d[13];
	if (hl < 6 || p_div == 0 || (p_div & 0x8000))
		return 0;
	p = 8 + hl;
	for (i = 0; i < ntr && p_ntrk < MUS_TRACKS; i++) {
		ULONG tl;
		struct Track *t;

		if (p + 8 > len || memcmp(d + p, "MTrk", 4) != 0)
			break;
		tl = Get32(d + p + 4);
		if (p + 8 + tl > len)
			break;
		t = &p_trk[p_ntrk++];
		t->pos = d + p + 8;
		t->end = t->pos + tl;
		t->jump = NULL;
		t->tick = 0;
		t->run = 0;
		t->on = 1;
		NextDelta(t);
		p = p + 8 + tl;
	}
	return p_ntrk > 0;
}

static double TimeOf(ULONG tick)
{
	return p_at_us + (double) (tick - p_at_tick) * p_us_per_tick;
}

static void StartSong(double now)
{
	int ch;

	if (!ParseSong(p_song, p_song_len)) {
		FreeSong();
		return;
	}
	p_at_us = 0.0;
	p_at_tick = 0;
	p_us_per_tick = 500000.0 / (double) p_div;
	for (ch = 0; ch < 16; ch++)
		p_cc7[ch] = 100;
	VolumeAll();
	p_base = now;
	p_playing = 1;
}

/* one event of track t, at its tick */
static void DoEvent(struct Track *t)
{
	UBYTE st, b;

	if (t->pos >= t->end) {
		t->on = 0;
		return;
	}
	b = *t->pos;
	if (b & 0x80) {
		st = b;
		t->pos++;
		if (st < 0xf0)
			t->run = st;
	} else {
		st = t->run;
		if (st == 0) {
			t->on = 0;
			return;
		}
	}
	if (st == 0xff) {
		UBYTE mt;
		ULONG len;
		const UBYTE *data;

		if (t->pos >= t->end) {
			t->on = 0;
			return;
		}
		mt = *t->pos++;
		if (!ReadVLQ(t, &len) || t->pos + len > t->end) {
			t->on = 0;
			return;
		}
		data = t->pos;
		t->pos += len;
		if (mt == 0x51 && len == 3) {
			ULONG tempo = ((ULONG) data[0] << 16) | ((ULONG) data[1] << 8) | data[2];

			if (tempo != 0) {
				p_at_us = TimeOf(t->tick);
				p_at_tick = t->tick;
				p_us_per_tick = (double) tempo / (double) p_div;
			}
		} else if (mt == 0x2f) {
			t->on = 0;
			return;
		} else if (mt == 0x7f && len >= 2 && data[0] == 0) {
			if (data[1] == 0x23)
				t->jump = t->pos;   /* the loop point: the next event */
			else if (data[1] == 0x20 && t->jump != NULL)
				t->pos = t->jump;
		}
	} else if (st == 0xf0 || st == 0xf7) {
		ULONG len;

		if (!ReadVLQ(t, &len) || t->pos + len > t->end) {
			t->on = 0;
			return;
		}
		t->pos += len;              /* the songs have none; not sent */
	} else {
		UBYTE hi = st & 0xf0, d1, d2 = 0;
		int two = !(hi == 0xc0 || hi == 0xd0);

		if (t->pos + (two ? 2 : 1) > t->end) {
			t->on = 0;
			return;
		}
		d1 = *t->pos++ & 0x7f;
		if (two)
			d2 = *t->pos++ & 0x7f;
		if (hi == 0xb0 && d1 == 7) {
			p_cc7[st & 15] = d2;
			d2 = Scaled(d2);
		}
		if (hi == 0xc0 && mus_mode == 2 && d1 < sizeof(gm_program))
			d1 = gm_program[d1];
		Send(st, d1, d2);
	}
	NextDelta(t);
}

/* the events due at song time `us'; returns the time of the next one
 * (or a negative value when the song has ended) */
static double PlayDue(double us)
{
	int n;

	for (n = 0; n < MUS_EVENTS_MAX; n++) {
		struct Track *next = NULL;
		int i;

		for (i = 0; i < p_ntrk; i++)
			if (p_trk[i].on && (next == NULL || p_trk[i].tick < next->tick))
				next = &p_trk[i];
		if (next == NULL) {
			p_playing = 0;
			return -1.0;
		}
		if (TimeOf(next->tick) > us)
			return TimeOf(next->tick);
		DoEvent(next);
	}
	return us;                      /* more due: again after a short sleep */
}

static void MusicProc(void)
{
	struct MsgPort *tport = NULL;
	struct timerequest *treq = NULL;
	int topen = 0, stage = 0, switched = 0;
	struct MidiNode *node = NULL;
	struct TagItem tags[5];
	double now, stage_at = 0.0;
	ULONG tsig;

	p_link = NULL;
	p_song = NULL;
	p_playing = p_paused = 0;
	p_volume = cmd_volume;
	p_clock_us = 0.0;
	{
		int ch;

		/* until a song sets its own: the MIDI default */
		for (ch = 0; ch < 16; ch++)
			p_cc7[ch] = 100;
	}

	CamdBase = OpenLibrary((CONST_STRPTR) "camd.library", 37);
	if (CamdBase == NULL) {
		mus_fail = 1;
		goto done;
	}
	mus_camdver = CamdBase->lib_Version;
	mus_camdrev = CamdBase->lib_Revision;
	tags[0].ti_Tag = MIDI_Name;
	tags[0].ti_Data = (ULONG) "Doom 64";
	tags[1].ti_Tag = TAG_DONE;
	node = CreateMidiA(tags);
	if (node == NULL) {
		mus_fail = 2;
		goto done;
	}
	tags[0].ti_Tag = MLINK_Location;
	tags[0].ti_Data = (ULONG) mus_cluster;
	tags[1].ti_Tag = MLINK_Name;
	tags[1].ti_Data = (ULONG) "Doom 64 music";
	tags[2].ti_Tag = MLINK_Comment;
	tags[2].ti_Data = (ULONG) "Doom 64 music";
	tags[3].ti_Tag = TAG_DONE;
	p_link = AddMidiLinkA(node, MLTYPE_Sender, tags);
	if (p_link == NULL) {
		mus_fail = 3;
		goto done;
	}
	mus_heard = MidiLinkConnected(p_link) ? 1 : 0;
	tport = CreateMsgPort();
	if (tport != NULL)
		treq = (struct timerequest *) CreateIORequest(tport, sizeof(struct timerequest));
	if (treq == NULL || OpenDevice((CONST_STRPTR) TIMERNAME, UNIT_MICROHZ,
				       (struct IORequest *) treq, 0) != 0) {
		mus_fail = 4;
		goto done;
	}
	topen = 1;
	tsig = 1UL << tport->mp_SigBit;
	{
		struct EClockVal ev;

		ReadEClock(&ev);
		p_clock_last = ev.ev_lo;
	}
	mus_state = 1;
	Signal(mus_parent, 1UL << mus_done_sig);

	for (;;) {
		double wake_us, next;
		ULONG sigs, sleep_us;
		int new_song = 0, paused, volume;
		UBYTE *song = NULL;
		ULONG song_len = 0;

		now = Clock();
		mus_heard = MidiLinkConnected(p_link) ? 1 : 0;

		/* the mt32-pi's SoundFont, its SoundFont mode, then the music */
		if (mus_mode == 1) {
			if (stage == 0) {
				UBYTE sf_font[5] = { 0xf0, 0x7d, 0x02, 0x00, 0xf7 };

				sf_font[3] = (UBYTE) (mus_font & 0x7f);
				SendSysEx(sf_font, 5);
				stage = 1;
				stage_at = now + MUS_FONT_WAIT;
			} else if (stage == 1 && now >= stage_at) {
				static const UBYTE sf_mode[5] = { 0xf0, 0x7d, 0x03, 0x01, 0xf7 };

				/* instant on the mt32-pi; the notes after it in the
				 * same stream already sound with the font */
				SendSysEx(sf_mode, 5);
				switched = 1;
				stage = 3;
				if (p_song != NULL && !p_playing)
					StartSong(now);
			}
		} else if (stage == 0) {
			/* General MIDI: GM System On, the device ready 100 ms on */
			static const UBYTE gm_on[6] = { 0xf0, 0x7e, 0x7f, 0x09, 0x01, 0xf7 };

			if (mus_mode == 2)
				SendSysEx(gm_on, 6);
			stage = 2;
			stage_at = now + (mus_mode == 2 ? 100000.0 : 0.0);
		} else if (stage == 2 && now >= stage_at) {
			stage = 3;
			if (p_song != NULL && !p_playing)
				StartSong(now);
		}

		ObtainSemaphore(&mus_sem);
		if (cmd_new) {
			new_song = 1;
			song = cmd_song;
			song_len = cmd_len;
			cmd_song = NULL;
			cmd_new = 0;
		}
		paused = cmd_paused;
		volume = cmd_volume;
		ReleaseSemaphore(&mus_sem);

		if (new_song) {
			if (p_playing)
				NotesOff();
			FreeSong();
			p_song = song;
			p_song_len = song_len;
			if (p_song != NULL && stage == 3) {
				StartSong(now);
				if (p_paused)
					p_pause_at = now;
			}
		}
		if (paused != p_paused) {
			p_paused = paused;
			if (paused) {
				p_pause_at = now;
			} else if (p_playing) {
				p_base += now - p_pause_at;
			}
			VolumeAll();
		}
		if (volume != p_volume) {
			p_volume = volume;
			VolumeAll();
		}

		wake_us = (double) MUS_MAX_SLEEP;
		if (stage == 1 || stage == 2)
			if (stage_at - now < wake_us)
				wake_us = stage_at - now;
		if (p_playing && !p_paused) {
			next = PlayDue(now - p_base);
			if (next >= 0.0 && next - (now - p_base) < wake_us)
				wake_us = next - (now - p_base);
		}
		if (wake_us < 1000.0)
			wake_us = 1000.0;
		sleep_us = (ULONG) wake_us;

		treq->tr_node.io_Command = TR_ADDREQUEST;
		treq->tr_time.tv_secs = sleep_us / 1000000UL;
		treq->tr_time.tv_micro = sleep_us % 1000000UL;
		SendIO((struct IORequest *) treq);
		sigs = Wait(tsig | SIGBREAKF_CTRL_C | SIGBREAKF_CTRL_F);
		if (!CheckIO((struct IORequest *) treq))
			AbortIO((struct IORequest *) treq);
		WaitIO((struct IORequest *) treq);
		SetSignal(0, tsig);
		if (sigs & SIGBREAKF_CTRL_C)
			break;
	}

	/* the end: no note left sounding, the mt32-pi an MT-32 again */
	NotesOff();
	if (switched) {
		static const UBYTE mt32_mode[5] = { 0xf0, 0x7d, 0x03, 0x00, 0xf7 };

		SendSysEx(mt32_mode, 5);
	}
	Delay(10);                      /* ~110 bytes at 3125 bytes/s: sent */

done:
	FreeSong();
	if (topen)
		CloseDevice((struct IORequest *) treq);
	if (treq != NULL)
		DeleteIORequest((struct IORequest *) treq);
	if (tport != NULL)
		DeleteMsgPort(tport);
	if (p_link != NULL)
		RemoveMidiLink(p_link);
	p_link = NULL;
	if (node != NULL)
		DeleteMidi(node);
	if (CamdBase != NULL)
		CloseLibrary(CamdBase);
	CamdBase = NULL;
	if (mus_state != 1)
		mus_state = 2;
	/* gone before the parent runs on: this code is in its seglist */
	Forbid();
	Signal(mus_parent, 1UL << mus_done_sig);
}

/* --- the game's side --- */

static int WaitMusic(int ticks)
{
	ULONG sig = 1UL << mus_done_sig;
	int n;

	for (n = 0; n < ticks; n++) {
		if (SetSignal(0, 0) & sig) {
			SetSignal(0, sig);
			return 1;
		}
		Delay(1);
	}
	return 0;
}

static void StopMusicProc(void)
{
	if (mus_proc == NULL)
		return;
	Signal((struct Task *) mus_proc, SIGBREAKF_CTRL_C);
	if (!WaitMusic(250)) {
		I_Printf("[music] the music process did not end in 5 s: left alone\n");
		mus_stuck = 1;
	}
	mus_proc = NULL;
	ObtainSemaphore(&mus_sem);
	if (cmd_song != NULL)
		FreeVec(cmd_song);
	cmd_song = NULL;
	cmd_new = 0;
	ReleaseSemaphore(&mus_sem);
}

static void StartMusicProc(void)
{
	static const char *why[5] = {
		"", "camd.library (37 or newer) did not open", "camd.library made no MidiNode",
		"camd.library made no link to the cluster", "timer.device did not open"
	};

	strncpy(mus_cluster, s_midicluster.string, sizeof(mus_cluster) - 1);
	mus_cluster[sizeof(mus_cluster) - 1] = 0;
	mus_mode = (int) s_midi.value;
	mus_font = (int) s_midisoundfont.value;
	mus_state = 0;
	mus_fail = 0;
	SetSignal(0, 1UL << mus_done_sig);
	mus_proc = CreateNewProcTags(NP_Entry, (ULONG) MusicProc,
				     NP_Name, (ULONG) "Doom64 music",
				     NP_Priority, 10,
				     NP_StackSize, 8192,
				     TAG_DONE);
	if (mus_proc == NULL) {
		I_Printf("[music] the music process did not start: no music\n");
		return;
	}
	if (!WaitMusic(250)) {
		I_Printf("[music] the music process did not answer in 5 s: no music\n");
		mus_stuck = 1;
		mus_proc = NULL;
		return;
	}
	if (mus_state != 1) {
		I_Printf("[music] %s: no music\n", why[mus_fail > 0 && mus_fail < 5 ? mus_fail : 0]);
		mus_proc = NULL;
		return;
	}
	if (mus_mode == 1)
		I_Printf("[music] camd.library %d.%d, cluster %s: an mt32-pi, SoundFont %d "
			 "(the music after 4 s for the SoundFont to load)\n",
			 mus_camdver, mus_camdrev, mus_cluster, mus_font);
	else if (mus_mode == 2)
		I_Printf("[music] camd.library %d.%d, cluster %s: General MIDI (the programs "
			 "through a first table)\n", mus_camdver, mus_camdrev, mus_cluster);
	else
		I_Printf("[music] camd.library %d.%d, cluster %s\n", mus_camdver, mus_camdrev, mus_cluster);
	if (!mus_heard)
		I_Printf("[music] nothing receives on %s: camd.library's driver did not take its port -- "
			 "is the serial port held by another program (serial.device)? The music goes "
			 "nowhere until it is free\n", mus_cluster);
}

/* the music process as s_midi asks: started, ended, or -- another device
 * while one plays -- ended and started again (the console, the menu, the
 * configuration); the song the game asked for carries on, from its start.
 * (MEASURED 2026-11-16, test/auto/MusicSwitch: mt32-pi to General MIDI
 * while playing used to keep the mt32-pi session.) */
static void Amiga_MusicApply(void)
{
	int want;

	if (!mus_inited || mus_stuck)
		return;
	if (s_midi.value >= 3.0f) {
		/* built-in: no camd; DOOMSND.DLS read and given to the mixer */
		if (mus_proc != NULL)
			StopMusicProc();
		if (M_CheckParm("-nosound")) {
			/* no mixer will run: DOOMSND.DLS is not read */
			I_Printf("[music] built-in: -nosound, so no music\n");
			return;
		}
		if (!Amiga_SynthActive() && Amiga_SynthOn()) {
			Amiga_SynthVolume(cmd_volume);
			Amiga_SynthPause(cmd_paused);
			if (mus_cur >= 0) {
				int cur = mus_cur;

				Amiga_MusicStart(cur);
			}
		}
		return;
	}
	if (Amiga_SynthActive())
		Amiga_SynthOff();
	want = s_midi.value >= 1.0f;
	if (want && mus_proc != NULL && (int) s_midi.value != mus_mode)
		StopMusicProc();
	if (want && mus_proc == NULL) {
		StartMusicProc();
		if (mus_proc != NULL && mus_cur >= 0) {
			int cur = mus_cur;

			Amiga_MusicStart(cur);
		}
	} else if (!want && mus_proc != NULL) {
		StopMusicProc();
	}
}

void Amiga_MusicInit(void)
{
	if (mus_inited)
		return;
	InitSemaphore(&mus_sem);
	mus_done_sig = AllocSignal(-1);
	if (mus_done_sig == -1)
		return;
	mus_parent = FindTask(NULL);
	Amiga_SynthInit();
	mus_inited = 1;
	if (M_CheckParm("-nomusic")) {
		I_Printf("[music] -nomusic: no music\n");
		return;
	}
	if (s_midi.value < 1.0f)
		I_Printf("[music] off (Options > Sound > Music, s_midi)\n");
	Amiga_MusicApply();
}

void Amiga_MusicShutdown(void)
{
	if (!mus_inited)
		return;
	if (!mus_stuck)
		StopMusicProc();
	Amiga_SynthOff();
	if (mus_done_sig != -1)
		FreeSignal(mus_done_sig);
	mus_done_sig = -1;
	mus_inited = 0;
}

/* the song's lump: upstream numbers songs two ways -- MAPINFO's from
 * DM_START (0..23), the code's (mus_title, P_ChangeMusic) by the sound
 * enum (mus_amb01..mus_title); the latter by its lump name */
static int SongLump(int mus_id)
{
	int dm = W_CheckNumForName("DM_START"), dmend = W_CheckNumForName("DM_END");
	char name[9];

	if (dm < 0 || dmend < 0)
		return -1;
	if (mus_id >= mus_amb01 && mus_id <= mus_title) {
		if (mus_id == mus_final)
			strcpy(name, "MUSFINAL");
		else if (mus_id == mus_complete)
			strcpy(name, "MUSDONE");
		else if (mus_id == mus_intro)
			strcpy(name, "MUSINTRO");
		else if (mus_id == mus_title)
			strcpy(name, "MUSTITLE");
		else
			sprintf(name, "MUSAMB%02d", mus_id - mus_amb01 + 1);
		return W_CheckNumForName(name);
	}
	if (mus_id < 0 || dm + 1 + mus_id >= dmend)
		return -1;
	return dm + 1 + mus_id;
}

int Amiga_MusicStart(int mus_id)
{
	static int said = -2;
	int lump, len;
	UBYTE *buf;

	mus_cur = mus_id;
	if (mus_proc == NULL && !Amiga_SynthActive())
		return mus_id;
	lump = SongLump(mus_id);
	if (lump < 0) {
		if (said != mus_id)
			I_Printf("[music] no song for music %d\n", mus_id);
		said = mus_id;
		return mus_id;
	}
	len = W_LumpLength(lump);
	{
		char nm[9];

		memcpy(nm, lumpinfo[lump].name, 8);
		nm[8] = 0;
		I_Printf("[music] %s (music %d)\n", nm, mus_id);
	}
	buf = AllocVec(len > 0 ? len : 1, MEMF_ANY);
	if (buf == NULL)
		return mus_id;
	W_ReadLump(lump, buf);
	if (Amiga_SynthActive()) {
		Amiga_SynthSong(buf, len);      /* music_dls.c owns it now */
		return mus_id;
	}
	ObtainSemaphore(&mus_sem);
	if (cmd_song != NULL)
		FreeVec(cmd_song);
	cmd_song = buf;
	cmd_len = len;
	cmd_new = 1;
	ReleaseSemaphore(&mus_sem);
	Signal((struct Task *) mus_proc, SIGBREAKF_CTRL_F);
	return mus_id;
}

void Amiga_MusicStop(void)
{
	mus_cur = -1;
	if (Amiga_SynthActive())
		Amiga_SynthSong(NULL, 0);
	if (mus_proc == NULL)
		return;
	ObtainSemaphore(&mus_sem);
	if (cmd_song != NULL)
		FreeVec(cmd_song);
	cmd_song = NULL;
	cmd_new = 1;
	ReleaseSemaphore(&mus_sem);
	Signal((struct Task *) mus_proc, SIGBREAKF_CTRL_F);
}

void Amiga_MusicPause(int pause)
{
	Amiga_SynthPause(pause);
	ObtainSemaphore(&mus_sem);
	cmd_paused = pause ? 1 : 0;
	ReleaseSemaphore(&mus_sem);
	if (mus_proc != NULL)
		Signal((struct Task *) mus_proc, SIGBREAKF_CTRL_F);
}

void Amiga_MusicVolume(float volume)
{
	int v = (int) (volume + 0.5f);

	if (v < 0)
		v = 0;
	if (v > 100)
		v = 100;
	Amiga_SynthVolume(v);
	if (!mus_inited) {
		cmd_volume = v;
		return;
	}
	ObtainSemaphore(&mus_sem);
	cmd_volume = v;
	ReleaseSemaphore(&mus_sem);
	if (mus_proc != NULL)
		Signal((struct Task *) mus_proc, SIGBREAKF_CTRL_F);
}

/* Doom64MidiAt=<tic>:<s_midi>[,<tic>:<s_midi>...] (a test aid; up to 16,
 * ',' or '/' between them -- the hardware runner's DENV splits at commas,
 * and in a Shell line ';' starts a comment):
 * s_midi
 * set at those tics of the level, as Options > Sound > Music sets it -- the
 * process started and ended while the game runs, without key presses
 * (test/auto/MusicSwitch; the menu's fades swallow keys when FS-UAE runs
 * slowly). An entry <tic>:<cvar>=<value> sets that variable instead (e.g.
 * s_driver=ahi: Sound Output; quote the SetEnv value, or ReadArgs makes
 * the '=' a space -- taken too). P_Ticker calls it every tic. */
void Amiga_MusicTest(int tic)
{
	static int parsed, n, next;
	static int at[16], val[16];
	static char name[16][16], sval[16][16];

	if (!parsed) {
		char buf[128];
		const char *p = buf;

		parsed = 1;
		if (GetVar((CONST_STRPTR) "Doom64MidiAt", (STRPTR) buf, sizeof(buf), 0) <= 0)
			return;
		while (*p && n < 16) {
			int t = 0, v = 0, k = 0;

			while (*p >= '0' && *p <= '9')
				t = t * 10 + (*p++ - '0');
			if (*p++ != ':')
				break;
			name[n][0] = sval[n][0] = 0;
			if (*p < '0' || *p > '9') {
				/* '=' or a space: an unquoted SetEnv's ReadArgs
				 * turns the '=' into a space */
				while (*p && *p != '=' && *p != ' ' && *p != ',' && *p != '/' && k < 15)
					name[n][k++] = *p++;
				name[n][k] = 0;
				k = 0;
				if (*p == '=' || *p == ' ')
					p++;
				while (*p && *p != ',' && *p != '/' && k < 15)
					sval[n][k++] = *p++;
				sval[n][k] = 0;
			} else {
				while (*p >= '0' && *p <= '9')
					v = v * 10 + (*p++ - '0');
			}
			at[n] = t;
			val[n++] = v;
			if (*p == ',' || *p == '/')
				p++;
		}
	}
	while (next < n && tic >= at[next]) {
		if (name[next][0]) {
			I_Printf("[music] Doom64MidiAt: %s %s at tic %d\n", name[next], sval[next], tic);
			CON_CvarSet(name[next], sval[next]);
		} else {
			I_Printf("[music] Doom64MidiAt: s_midi %d at tic %d\n", val[next], tic);
			CON_CvarSetValue(s_midi.name, (float) val[next]);
		}
		next++;
	}
}

/* Options > Sound: 0 off, 1 mt32-pi, 2 General MIDI, 3 built-in, -1 asked
 * for but camd.library or its link did not open, -2 built-in asked for but
 * no DOOMSND.DLS or no sound output */
int Amiga_MusicDevice(void)
{
	if (s_midi.value < 1.0f)
		return 0;
	if (s_midi.value >= 3.0f)
		return Amiga_SynthActive() && Amiga_AudioOutput() >= 0 ? 3 : -2;
	if (mus_proc == NULL || !mus_heard)
		return -1;
	return s_midi.value >= 2.0f ? 2 : 1;
}
