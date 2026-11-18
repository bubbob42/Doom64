/*
 * i_audio_amiga.c -- Doom 64 for AmigaOS: the audio layer.
 *
 * Replaces src/engine/i_audio.c and i_fmod_sfx.c (FMOD) behind the same
 * entry points s_sound.c and the menus call.
 *
 * Sound effects: the remaster's own samples, the RIFF WAV lumps between
 * DS_START and DS_END of the player's DOOM64.WAD (92 of them mono, 16 bit,
 * 22,050 Hz, one at 44,100 Hz). The sound id is the lump's index in that
 * range, as upstream's Seq_RegisterSounds numbers them. s_sound.c computes
 * volume (0..127) and stereo separation (0..255, 128 = centre) the classic
 * Doom way; the pan law is linuxdoom's.
 *
 * How (GLTron for AmigaOS's mixer, adapted): a process of its own ("Doom64
 * sound", priority 10) mixes 16-bit stereo at ~22 kHz in buffers of 1,024
 * frames, integer only (16.16 positions, linear interpolation). The game's
 * task sets each voice's sample, volumes and loop flag under a semaphore.
 * Output (cvar s_driver "paula" or "ahi"; -ahi / -paula for one run):
 *   - Paula (the default): Frank Wille's driver from the Amiga port of
 *     Quake (snd_paula.c, via RadeonGL-GLQuake and GLTron): a chip-RAM ring
 *     on two channels, 8 bit, the mixer writes up to two buffers ahead of
 *     the play position (GLTron MEASURED this at +2.4% of a frame on the
 *     A4000D against +4.2% through AHI);
 *   - AHI: ahi.device (default unit), two linked requests, 16-bit stereo.
 * Paula's channels taken by another program: AHI instead, said once.
 *
 * Music: the 24 MIDI tracks between DM_START and DM_END use the
 * remaster's DLS presets 0..53; amiga/music_camd.c sends them through
 * camd.library (Options > Sound > Music, the cvar s_midi), to an mt32-pi
 * with the player's DOOMSND.DLS as a SoundFont (tools/dls2sf2.py) -- or,
 * Music: Built-in, amiga/music_dls.c plays DOOMSND.DLS itself, mixed here
 * into the same buffers before the effects.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include "doomdef.h"
#include "doomstat.h"
#include "m_misc.h"
#include "con_cvar.h"
#include "i_system.h"
#include "i_audio.h"
#include "w_wad.h"
#include "z_zone.h"
#include "snd_paula.h"
#include "amiga_port.h"

#include <exec/types.h>
#include <exec/memory.h>
#include <exec/semaphores.h>
#include <exec/io.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <devices/ahi.h>
#include <proto/exec.h>
#include <proto/dos.h>

#include <stdio.h>
#include <string.h>

#define MIX_RATE     22050
#define MIX_FRAMES   1024           /* a buffer: 46 ms */
#define MIX_BYTES    (MIX_FRAMES * 4)
#define NUM_VOICES   16             /* positional and plain effects */
#define LOOP_SFX     NUM_VOICES     /* FMOD_StartSFXLoop's voice */
#define LOOP_PLASMA  (NUM_VOICES + 1)
#define ALL_VOICES   (NUM_VOICES + 2)
#define VOL_ONE      256

#define OUT_PAULA    0
#define OUT_AHI      1
#define PAULA_CHUNKS (PAULA_FRAMES / MIX_FRAMES)
#define PAULA_LEAD   2

static void RestartMixer(void);

/* upstream's audio driver cvar: "paula" or "ahi" here. Set while the game
 * runs (Options > Sound > Sound Output, or the console), it changes the
 * output at once (RestartMixer). */
CVAR_CMD(s_driver, paula) {
	(void) cvar;
	RestartMixer();
}

CVAR_EXTERNAL(s_sfxvol);

/* the effects in the intro (the title map, a demo playing), as a share of
 * Sound Volume in percent: its fights sum up 6-7 dB louder than the game
 * (MEASURED 2026-11-18, test/auto/MixLevels: 100 ms RMS median -14.1 dBFS
 * against MAP01's -20.0, the busiest tenth -7.1 against -14.5, clipping),
 * and neither the mt32-pi nor the built-in music came through (the user:
 * "neither MT-32 nor Paula-music can compete against sheer effects' volume
 * in intro. It's ok in game though") -- 45% is the game's balance, and
 * the user wanted them lower still ("FX in intro could be come lower in
 * volume still"): 30% */
CVAR(s_sfxintro, 30);

/* a sample: mono, 16 bit, native byte order, one guard frame at the end */
struct Sample {
	WORD *data;
	ULONG frames;
	ULONG rate;
};

/* what the game hands the mixer, per voice */
struct VoiceParm {
	int sfx;            /* -1 = silent */
	ULONG serial;       /* changes on every (re)start */
	LONG lvol, rvol;    /* 0..VOL_ONE, global volume included */
	int loop;
};

/* the mixer's own state of a voice */
struct VoiceMix {
	ULONG pos;          /* 16.16 frames */
	ULONG serial;
	int active;
};

static struct Sample *sfx;
static int num_sfx;

static struct SignalSemaphore parm_sem;
static struct VoiceParm parm[ALL_VOICES];
static volatile UBYTE voice_done[ALL_VOICES];  /* the mixer: this serial ended */
static int parm_paused;

static struct VoiceMix vmix[ALL_VOICES];

/* game side */
static int audio_ok;            /* a mixer runs: sounds are played */
static int snd_ready;           /* samples and buffers there: an output can be (re)started */
static sndsrc_t *origin[ALL_VOICES];
static int vol_raw[ALL_VOICES], sep_raw[ALL_VOICES];
static ULONG started[ALL_VOICES];       /* start order, for stealing */
static ULONG start_count;
static float sfx_volume = 56.0f;        /* 0..100 (s_sfxvol, default 56) */

/* the mixer process */
static struct Process *mix_proc;
static struct Task *mix_parent;
static BYTE mix_done_sig = -1;
static volatile int mix_opened;
static volatile int mix_gone;     /* the mixer past its last line of ours (under Forbid) */
static WORD *mix_buf[2];
static int *mix_acc;            /* stereo: L, R per frame */
static int mix_want;
static volatile int ahi_err;    /* ahi.device's OpenDevice error, for the log */
static volatile int mix_out;
static volatile ULONG mix_rate = MIX_RATE;

/* ------------------------------------------------------------------ */
/* the samples */

static ULONG WavLE32(const byte *p)
{
	return (ULONG) p[0] | ((ULONG) p[1] << 8) | ((ULONG) p[2] << 16) | ((ULONG) p[3] << 24);
}

static UWORD WavLE16(const byte *p)
{
	return (UWORD) (p[0] | (p[1] << 8));
}

/* a WAV lump into a Sample; 0 = not a PCM WAV we read */
static int LoadWav(const byte *w, int len, struct Sample *s)
{
	const byte *p = w + 12, *end = w + len, *data = NULL;
	UWORD channels = 0, bits = 0, tag = 0;
	ULONG rate = 0, size = 0, n, i;

	memset(s, 0, sizeof(*s));
	if (len < 12 || memcmp(w, "RIFF", 4) || memcmp(w + 8, "WAVE", 4))
		return 0;
	while (end - p >= 8) {
		ULONG cl = WavLE32(p + 4);

		if (!memcmp(p, "fmt ", 4) && cl >= 16 && (ULONG) (end - p - 8) >= 16) {
			tag = WavLE16(p + 8);
			channels = WavLE16(p + 10);
			rate = WavLE32(p + 12);
			bits = WavLE16(p + 22);
		} else if (!memcmp(p, "data", 4)) {
			data = p + 8;
			size = cl;
			if (size > (ULONG) (end - data))
				size = (ULONG) (end - data);
			break;
		}
		if (cl > (ULONG) (end - p - 8))
			break;
		p += 8 + cl + (cl & 1);
	}
	if (tag != 1 || data == NULL || rate == 0 || (channels != 1 && channels != 2) ||
	    (bits != 8 && bits != 16))
		return 0;
	n = size / (channels * (bits / 8));
	s->data = AllocVec((n + 1) * sizeof(WORD), MEMF_ANY | MEMF_CLEAR);
	if (s->data == NULL)
		return 0;
	for (i = 0; i < n; i++) {
		LONG v;

		if (bits == 16) {
			const byte *q = data + i * channels * 2;

			v = (WORD) WavLE16(q);
			if (channels == 2)
				v = (v + (WORD) WavLE16(q + 2)) >> 1;
		} else {
			const byte *q = data + i * channels;

			v = (q[0] - 128) << 8;
			if (channels == 2)
				v = (v + ((q[1] - 128) << 8)) >> 1;
		}
		s->data[i] = (WORD) v;
	}
	s->data[n] = 0;     /* the guard frame: one-shots fade into silence */
	s->frames = n;
	s->rate = rate;
	return 1;
}

static void LoadSounds(void)
{
	int start, end, i, ok = 0;

	start = W_CheckNumForName("DS_START");
	end = W_CheckNumForName("DS_END");
	if (start < 0 || end <= start + 1) {
		I_Printf("[sound] no DS_START/DS_END in the WAD: no sound effects\n");
		return;
	}
	start++;
	num_sfx = end - start;
	sfx = AllocVec(num_sfx * sizeof(struct Sample), MEMF_ANY | MEMF_CLEAR);
	if (sfx == NULL) {
		num_sfx = 0;
		return;
	}
	/* 4.4 MB from the WAD: seconds on a slow disk (the PiStorm's SD
	 * card), so the loading screen counts them */
	Amiga_LoadStep("Loading the sound effects");
	for (i = 0; i < num_sfx; i++) {
		byte *w = W_CacheLumpNum(start + i, PU_STATIC);
		int len = W_LumpLength(start + i);

		Amiga_LoadProgress(i, num_sfx);

		if (w != NULL && LoadWav(w, len, &sfx[i]))
			ok++;
		if (w != NULL)
			Z_Free(w);
	}
	I_Printf("[sound] %d of %d sound effects loaded\n", ok, num_sfx);
}

static void FreeSounds(void)
{
	int i;

	if (sfx == NULL)
		return;
	for (i = 0; i < num_sfx; i++)
		if (sfx[i].data != NULL)
			FreeVec(sfx[i].data);
	FreeVec(sfx);
	sfx = NULL;
	num_sfx = 0;
}

/* ------------------------------------------------------------------ */
/* the mixer (its own process; integer only) */

/* add one mono voice into acc (frames x 2 LONGs); 0 when a one-shot ended */
static int MixVoice(int *acc, const struct Sample *s, struct VoiceMix *v, LONG lvol, LONG rvol,
		    int loop)
{
	ULONG pos = v->pos, end, step, idx, frac;
	const WORD *d = s->data;
	LONG a, x;
	int i;

	end = s->frames << 16;
	step = (s->rate << 16) / mix_rate;
	for (i = 0; i < MIX_FRAMES; i++) {
		if (pos >= end) {
			if (!loop) {
				v->pos = pos;
				return 0;
			}
			pos -= end;
			if (pos >= end)
				pos = 0;
		}
		idx = pos >> 16;
		frac = (pos >> 8) & 0xFF;
		a = d[idx];
		x = a + (((d[idx + 1] - a) * (LONG) frac) >> 8);
		acc[i * 2] += (x * lvol) >> 8;
		acc[i * 2 + 1] += (x * rvol) >> 8;
		pos += step;
	}
	v->pos = pos;
	return 1;
}

/* Doom64MixDump=<file>,<seconds> (a test aid): the mix as it goes out
 * (16-bit stereo, the effects and the built-in music, before Paula's 8
 * bits), from the mixer's start, written when the sound shuts down -- for
 * measuring how loud the effects are against the music */
static UBYTE *mixdump;
static ULONG mixdump_len, mixdump_max;
static char mixdump_path[128];

static void MixDumpOpen(void)
{
	char var[160];
	char *comma;
	int secs;

	if (GetVar((CONST_STRPTR) "Doom64MixDump", (STRPTR) var, sizeof(var), 0) <= 0)
		return;
	comma = strchr(var, ',');
	secs = comma != NULL ? atoi(comma + 1) : 30;
	if (comma != NULL)
		*comma = 0;
	if (secs < 1 || secs > 300)
		secs = 30;
	strncpy(mixdump_path, var, sizeof(mixdump_path) - 1);
	mixdump_path[sizeof(mixdump_path) - 1] = 0;
	mixdump_max = (ULONG) secs * 22168 * 4;
	mixdump = AllocVec(mixdump_max, MEMF_ANY);
	mixdump_len = 0;
	I_Printf("[sound] Doom64MixDump: %d s into %s%s\n", secs, mixdump_path,
		 mixdump == NULL ? " -- no memory" : "");
}

static void MixDumpAdd(const WORD *out)
{
	UBYTE *p;
	int i;

	if (mixdump == NULL || mixdump_len + MIX_BYTES > mixdump_max)
		return;
	p = mixdump + mixdump_len;
	for (i = 0; i < MIX_FRAMES * 2; i++) {
		*p++ = (UBYTE) out[i];
		*p++ = (UBYTE) (out[i] >> 8);
	}
	mixdump_len += MIX_BYTES;
}

static void MixDumpWrite(void)
{
	UBYTE h[44];
	ULONG rate = mix_rate;
	BPTR fh;
	int i;
	static const UBYTE fmt[16] = { 16, 0, 0, 0, 1, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0 };

	if (mixdump == NULL)
		return;
	memcpy(h, "RIFF", 4);
	memcpy(h + 8, "WAVEfmt ", 8);
	memcpy(h + 16, fmt, 16);
	memcpy(h + 36, "data", 4);
	for (i = 0; i < 4; i++) {
		h[4 + i] = (UBYTE) ((36 + mixdump_len) >> (8 * i));
		h[24 + i] = (UBYTE) (rate >> (8 * i));
		h[28 + i] = (UBYTE) ((rate * 4) >> (8 * i));
		h[40 + i] = (UBYTE) (mixdump_len >> (8 * i));
	}
	h[32] = 4;
	h[33] = 0;
	h[34] = 16;
	h[35] = 0;
	fh = Open((CONST_STRPTR) mixdump_path, MODE_NEWFILE);
	if (fh != 0) {
		Write(fh, h, 44);
		Write(fh, mixdump, (LONG) mixdump_len);
		Close(fh);
		I_Printf("[sound] Doom64MixDump: %lu frames at %lu Hz written to %s\n",
			 (unsigned long) (mixdump_len / 4), (unsigned long) rate, mixdump_path);
	}
	FreeVec(mixdump);
	mixdump = NULL;
}

static void MixBuffer(WORD *out)
{
	struct VoiceParm p[ALL_VOICES];
	int paused, i, any = 0, music;
	LONG x;

	ObtainSemaphore(&parm_sem);
	memcpy(p, parm, sizeof(p));
	paused = parm_paused;
	ReleaseSemaphore(&parm_sem);

	for (i = 0; i < ALL_VOICES; i++) {
		if (p[i].sfx < 0 || p[i].sfx >= num_sfx || sfx[p[i].sfx].data == NULL) {
			vmix[i].active = 0;
			continue;
		}
		if (vmix[i].serial != p[i].serial) {
			vmix[i].serial = p[i].serial;
			vmix[i].pos = 0;
			vmix[i].active = 1;
		}
		if (vmix[i].active)
			any = 1;
	}
	memset(mix_acc, 0, MIX_FRAMES * 2 * sizeof(int));
	/* the music first (music_dls.c: Music: Built-in), then the effects */
	music = Amiga_SynthMix(mix_acc, MIX_FRAMES, (int) mix_rate);
	if ((!any || paused) && !music) {
		memset(out, 0, MIX_BYTES);
		MixDumpAdd(out);
		return;
	}
	for (i = 0; i < ALL_VOICES && !paused; i++) {
		if (!vmix[i].active)
			continue;
		if (!MixVoice(mix_acc, &sfx[p[i].sfx], &vmix[i], p[i].lvol, p[i].rvol, p[i].loop)) {
			vmix[i].active = 0;
			voice_done[i] = 1;
		}
	}
	for (i = 0; i < MIX_FRAMES * 2; i++) {
		x = mix_acc[i];
		if (x > 32767)
			x = 32767;
		else if (x < -32768)
			x = -32768;
		out[i] = (WORD) x;
	}
	MixDumpAdd(out);
}

static void SendAhi(struct AHIRequest *req, WORD *buf, ULONG bytes, ULONG type, LONG position,
		    struct AHIRequest *link)
{
	req->ahir_Std.io_Command = CMD_WRITE;
	req->ahir_Std.io_Data = buf;
	req->ahir_Std.io_Length = bytes;
	req->ahir_Std.io_Offset = 0;
	req->ahir_Type = type;
	req->ahir_Frequency = MIX_RATE;
	req->ahir_Volume = 0x10000;
	req->ahir_Position = position;
	req->ahir_Link = link;
	SendIO((struct IORequest *) req);
}

/* the channels of AHI's unit from ENV:Sys/ahi.prefs (FORM PREF, one AHIU
 * chunk a unit: UBYTE unit, UBYTE -, UWORD channels, ...); 0: not known */
static int AhiUnitChannels(int unit)
{
	UBYTE buf[512];
	BPTR fh;
	LONG n, p;
	ULONG len;
	int ch = 0;

	fh = Open((CONST_STRPTR) "ENV:Sys/ahi.prefs", MODE_OLDFILE);
	if (fh == 0)
		return 0;
	n = Read(fh, buf, sizeof(buf));
	Close(fh);
	if (n < 12 || memcmp(buf, "FORM", 4) != 0 || memcmp(buf + 8, "PREF", 4) != 0)
		return 0;
	for (p = 12; p + 12 <= n; p += 8 + len + (len & 1)) {
		len = ((ULONG) buf[p + 4] << 24) | ((ULONG) buf[p + 5] << 16) |
		      ((ULONG) buf[p + 6] << 8) | buf[p + 7];
		if (memcmp(buf + p, "AHIU", 4) == 0 && len >= 4 && buf[p + 8] == unit)
			ch = (buf[p + 10] << 8) | buf[p + 11];
	}
	return ch;
}

/* AHI's output: two buffers in turn, linked (double buffering).
 * Stereo goes as two mono streams, the left one placed hard left (0), the
 * right one hard right (0x10000), when the unit has two channels or more:
 * a stereo mode without panning places a sound only hard left or hard
 * right, so one stereo stream at the centre played on one side (the
 * user's A4000D, unit 0 "Paula:DMA 8 bit stereo", 2026-11-18: "with AHI,
 * sound only comes from the right speaker"). With one channel: one stereo
 * stream at the centre, as before. */
static int ahi_sides;           /* what the mixer chose: 1 or 2 streams */
static ULONG ahi_played;        /* buffers AHI has played back (for the log) */
static int ahi_channels;        /* the unit's channels from its prefs, 0 unknown */

static void AhiLoop(void)
{
	struct MsgPort *port;
	struct AHIRequest *req[2][2] = { { NULL, NULL }, { NULL, NULL } };   /* [stream][buffer] */
	WORD *mono = NULL, *half[2][2];
	int opened = 0, sent[2] = { 0, 0 }, cur, quit = 0, sides = 1, s, b, i;
	ULONG sigs;

	port = CreateMsgPort();
	if (port != NULL)
		req[0][0] = (struct AHIRequest *) CreateIORequest(port, sizeof(struct AHIRequest));
	if (req[0][0] != NULL) {
		BYTE err;

		req[0][0]->ahir_Version = 4;
		err = OpenDevice((CONST_STRPTR) AHINAME, AHI_DEFAULT_UNIT, (struct IORequest *) req[0][0], 0);
		if (err == 0)
			opened = 1;
		else
			ahi_err = err;
	}
	if (opened) {
		ahi_channels = AhiUnitChannels(AHI_DEFAULT_UNIT);
		if (ahi_channels >= 2) {
			mono = AllocVec(4 * MIX_FRAMES * sizeof(WORD), MEMF_ANY | MEMF_CLEAR);
			if (mono != NULL)
				sides = 2;
		}
		for (s = 0; s < sides; s++) {
			for (b = 0; b < 2; b++) {
				if (s == 0 && b == 0)
					continue;
				req[s][b] = (struct AHIRequest *) CreateIORequest(port, sizeof(struct AHIRequest));
				if (req[s][b] != NULL) {
					CopyMem(req[0][0], req[s][b], sizeof(struct AHIRequest));
					req[s][b]->ahir_Std.io_Message.mn_ReplyPort = port;
				}
			}
		}
		if (mono != NULL)
			for (s = 0; s < 2; s++)
				for (b = 0; b < 2; b++)
					half[s][b] = mono + (s * 2 + b) * MIX_FRAMES;
	}
	ahi_sides = sides;
	mix_rate = MIX_RATE;
	mix_out = OUT_AHI;
	mix_opened = (opened && req[0][1] != NULL && (sides == 1 || (req[1][0] != NULL && req[1][1] != NULL)))
		     ? 1 : -1;
	Signal(mix_parent, 1UL << mix_done_sig);

	if (mix_opened == 1) {
		for (cur = 0; cur < 2; cur++) {
			MixBuffer(mix_buf[cur]);
			if (sides == 1) {
				SendAhi(req[0][cur], mix_buf[cur], MIX_BYTES, AHIST_S16S, 0x8000,
					cur ? req[0][0] : NULL);
			} else {
				for (i = 0; i < MIX_FRAMES; i++) {
					half[0][cur][i] = mix_buf[cur][2 * i];
					half[1][cur][i] = mix_buf[cur][2 * i + 1];
				}
				SendAhi(req[0][cur], half[0][cur], MIX_FRAMES * sizeof(WORD), AHIST_M16S, 0,
					cur ? req[0][0] : NULL);
				SendAhi(req[1][cur], half[1][cur], MIX_FRAMES * sizeof(WORD), AHIST_M16S, 0x10000,
					cur ? req[1][0] : NULL);
			}
			sent[cur] = 1;
		}
		cur = 0;
		while (!quit) {
			sigs = Wait((1UL << port->mp_SigBit) | SIGBREAKF_CTRL_C);
			if (sigs & SIGBREAKF_CTRL_C)
				quit = 1;
			while (!quit && CheckIO((struct IORequest *) req[0][cur]) &&
			       (sides == 1 || CheckIO((struct IORequest *) req[1][cur]))) {
				for (s = 0; s < sides; s++)
					WaitIO((struct IORequest *) req[s][cur]);
				ahi_played++;
				MixBuffer(mix_buf[cur]);
				if (sides == 1) {
					SendAhi(req[0][cur], mix_buf[cur], MIX_BYTES, AHIST_S16S, 0x8000,
						req[0][cur ^ 1]);
				} else {
					for (i = 0; i < MIX_FRAMES; i++) {
						half[0][cur][i] = mix_buf[cur][2 * i];
						half[1][cur][i] = mix_buf[cur][2 * i + 1];
					}
					SendAhi(req[0][cur], half[0][cur], MIX_FRAMES * sizeof(WORD), AHIST_M16S, 0,
						req[0][cur ^ 1]);
					SendAhi(req[1][cur], half[1][cur], MIX_FRAMES * sizeof(WORD), AHIST_M16S,
						0x10000, req[1][cur ^ 1]);
				}
				cur ^= 1;
			}
		}
		for (b = 0; b < 2; b++) {
			if (!sent[b])
				continue;
			for (s = 0; s < sides; s++) {
				if (!CheckIO((struct IORequest *) req[s][b]))
					AbortIO((struct IORequest *) req[s][b]);
				WaitIO((struct IORequest *) req[s][b]);
			}
		}
	}
	for (s = 0; s < 2; s++)
		for (b = 0; b < 2; b++)
			if ((s || b) && req[s][b] != NULL)
				DeleteIORequest((struct IORequest *) req[s][b]);
	if (opened)
		CloseDevice((struct IORequest *) req[0][0]);
	if (req[0][0] != NULL)
		DeleteIORequest((struct IORequest *) req[0][0]);
	if (mono != NULL)
		FreeVec(mono);
	if (port != NULL)
		DeleteMsgPort(port);
}

static void PaulaLoop(void)
{
	int next = -1, p, d;

	while (!(SetSignal(0, 0) & SIGBREAKF_CTRL_C)) {
		p = (int) (Paula_Position() / MIX_FRAMES);
		d = (next - p) & (PAULA_CHUNKS - 1);
		if (next < 0 || d == 0 || d > PAULA_LEAD + 1)
			next = (p + 1) & (PAULA_CHUNKS - 1);
		while (((next - p) & (PAULA_CHUNKS - 1)) <= PAULA_LEAD) {
			MixBuffer(mix_buf[0]);
			Paula_Store((ULONG) next * MIX_FRAMES, mix_buf[0], MIX_FRAMES);
			next = (next + 1) & (PAULA_CHUNKS - 1);
		}
		Delay(1);
	}
}

static void MixerProc(void)
{
	ULONG rate;

	if (mix_want == OUT_PAULA && Paula_Open(&rate)) {
		mix_rate = rate;
		mix_out = OUT_PAULA;
		mix_opened = 1;
		Signal(mix_parent, 1UL << mix_done_sig);
		PaulaLoop();
		Paula_Close();
	} else {
		AhiLoop();
	}
	/* gone before the parent runs on: this code is in its seglist */
	Forbid();
	mix_gone = 1;
	Signal(mix_parent, 1UL << mix_done_sig);
}

/* the mixer's signal, waited for at most `ticks' fiftieths of a second:
 * an output whose open never returns (AHI's unit, a Paula driver) must not
 * hang the game at its grey screen (the PiStorm, 2026-11-14) */
static int mix_stuck;           /* a mixer that never answered: left alone */

static int WaitMixer(int ticks)
{
	ULONG sig = 1UL << mix_done_sig;
	int n;

	for (n = 0; n < ticks; n++) {
		if (SetSignal(0, 0) & sig) {
			SetSignal(0, sig);
			return 1;
		}
		Delay(1);
		Amiga_LoadTick();       /* the loading screen moves on meanwhile */
	}
	return 0;
}

/* the mixer's end after an output that did not open: its flag, not its
 * signal. The process signals twice in a row then (the open's answer, its
 * end) before this task runs again -- priority 10 against the game's -- and
 * two signals of one bit are one: waiting for a second one took the whole
 * 5 s every time (on the PiStorm "Opening AHI" took 12 s for an
 * ahi.device that answers error -1, 2026-11-16) */
static void WaitMixerGone(int ticks)
{
	int n;

	for (n = 0; n < ticks && !mix_gone; n++) {
		Delay(1);
		Amiga_LoadTick();
	}
	SetSignal(0, 1UL << mix_done_sig);
}

static int StartMixer(void)
{
	unsigned long t0, ms;

	mix_opened = 0;
	mix_gone = 0;
	SetSignal(0, 1UL << mix_done_sig);
	t0 = Amiga_Ticks();
	mix_proc = CreateNewProcTags(NP_Entry, (ULONG) MixerProc,
				     NP_Name, (ULONG) "Doom64 sound",
				     NP_Priority, 10,
				     NP_StackSize, 8192,
				     TAG_DONE);
	if (mix_proc == NULL) {
		I_Printf("[sound] the mixer process did not start: no sound\n");
		return 0;
	}
	I_Printf("[sound] opening %s\n", mix_want == OUT_AHI ? "AHI" : "Paula");
	Amiga_LoadStep(mix_want == OUT_AHI ? "Opening AHI" : "Opening Paula");
	if (!WaitMixer(250)) {
		I_Printf("[sound] the %s output did not answer in 5 s: no sound\n",
			 mix_want == OUT_AHI ? "AHI" : "Paula");
		mix_stuck = 1;
		mix_proc = NULL;
		return 0;
	}
	ms = Amiga_Ticks() - t0;
	if (mix_opened != 1) {
		WaitMixerGone(250);
		mix_proc = NULL;
		I_Printf("[sound] %sahi.device (unit 0) did not open (error %d, %lu ms): no sound\n",
			 mix_want == OUT_PAULA ? "Paula did not open and " : "", ahi_err, ms);
		return 0;
	}
	if (mix_out == OUT_PAULA)
		I_Printf("[sound] Paula, %lu Hz 8-bit stereo (Frank Wille's driver; %lu ms)\n",
			 (unsigned long) mix_rate, ms);
	else
		I_Printf("[sound] %sAHI, %d Hz 16-bit stereo, %s (unit 0: %d channels; %lu ms)\n",
			 mix_want == OUT_PAULA ? "Paula did not open: " : "", MIX_RATE,
			 ahi_sides == 2 ? "two mono streams, hard left and right" : "one stereo stream",
			 ahi_channels, ms);
	return 1;
}

/* The other output while the game runs (s_driver changed): the mixer's
 * process ends (closing its output: Paula's channels or ahi.device) and
 * starts again on the one asked for; the samples stay loaded. If that does
 * not open, the one that ran; if neither, no sound. The sounds playing are
 * cut, as at a level's start. */
static void RestartMixer(void)
{
	int want;

	/* also after a start without sound: the samples stay loaded, so the
	 * menu can try the other output (it showed "None" and could not change
	 * it -- the user, 2026-11-14) */
	if (!snd_ready || mix_stuck)
		return;
	want = (dstricmp(s_driver.string, "ahi") == 0) ? OUT_AHI : OUT_PAULA;
	I_Printf("[sound] output asked for: %s\n", want == OUT_AHI ? "AHI" : "Paula");
	if (audio_ok && mix_proc != NULL && want == mix_out) {
		mix_want = want;    /* already there (AHI in place of a taken Paula) */
		return;
	}
	if (audio_ok && mix_proc != NULL) {
		Signal((struct Task *) mix_proc, SIGBREAKF_CTRL_C);
		Wait(1UL << mix_done_sig);
		mix_proc = NULL;
	}
	audio_ok = 0;
	mix_want = want;
	if (StartMixer()) {
		audio_ok = 1;
		return;
	}
	if (mix_stuck)
		return;
	mix_want = (want == OUT_AHI) ? OUT_PAULA : OUT_AHI;
	if (StartMixer()) {
		audio_ok = 1;
		return;
	}
	I_Printf("[sound] neither output opened: no sound\n");
}

/* the output in use: 0 Paula, 1 AHI, -1 none (Options > Sound) */
int Amiga_AudioOutput(void)
{
	if (!audio_ok || mix_proc == NULL)
		return -1;
	return mix_out == OUT_AHI ? 1 : 0;
}

/* ------------------------------------------------------------------ */
/* game side */

/* linuxdoom's pan law: sep 0 = left, 128 = centre, 255 = right */
static void SetVolumes(int c)
{
	LONG vol, sep, l, r, g;

	vol = vol_raw[c];
	if (vol < 0)
		vol = 0;
	if (vol > 127)
		vol = 127;
	sep = sep_raw[c] + 1;
	l = vol - ((vol * sep * sep) >> 16);
	sep -= 257;
	r = vol - ((vol * sep * sep) >> 16);
	g = (LONG) (sfx_volume * 2.56f);        /* 0..256 */
	if (demoplayback) {
		LONG pc = (LONG) s_sfxintro.value;

		if (pc < 0)
			pc = 0;
		if (pc > 100)
			pc = 100;
		g = g * pc / 100;
	}
	parm[c].lvol = (l * 2 * g) >> 8;        /* 127 * 2 = 254 ~ VOL_ONE */
	parm[c].rvol = (r * 2 * g) >> 8;
}

static int Playing(int c)
{
	return parm[c].sfx >= 0 && !voice_done[c];
}

static void StartVoice(int c, int sfx_id, int volume, int sep, int loop)
{
	ObtainSemaphore(&parm_sem);
	vol_raw[c] = volume;
	sep_raw[c] = sep;
	SetVolumes(c);
	parm[c].sfx = sfx_id;
	parm[c].serial++;
	parm[c].loop = loop;
	voice_done[c] = 0;
	ReleaseSemaphore(&parm_sem);
	started[c] = ++start_count;
}

static void StopVoice(int c)
{
	ObtainSemaphore(&parm_sem);
	parm[c].sfx = -1;
	ReleaseSemaphore(&parm_sem);
	origin[c] = NULL;
}

void I_InitSequencer(void)
{
	int i;

	Amiga_MusicInit();      /* also with -nosound: music is its own */
	if (audio_ok)
		return;
	InitSemaphore(&parm_sem);
	for (i = 0; i < ALL_VOICES; i++)
		parm[i].sfx = -1;
	if (M_CheckParm("-nosound"))
		return;
	LoadSounds();
	if (num_sfx == 0)
		return;
	MixDumpOpen();
	mix_buf[0] = AllocVec(MIX_BYTES, MEMF_ANY | MEMF_CLEAR);
	mix_buf[1] = AllocVec(MIX_BYTES, MEMF_ANY | MEMF_CLEAR);
	mix_acc = AllocVec(MIX_FRAMES * 2 * sizeof(int), MEMF_ANY);
	mix_done_sig = AllocSignal(-1);
	if (mix_buf[0] == NULL || mix_buf[1] == NULL || mix_acc == NULL || mix_done_sig == -1) {
		I_Printf("[sound] no memory for the mixer: no sound\n");
		I_ShutdownSound();
		return;
	}
	mix_want = (dstricmp(s_driver.string, "ahi") == 0) ? OUT_AHI : OUT_PAULA;
	if (M_CheckParm("-ahi"))
		mix_want = OUT_AHI;
	if (M_CheckParm("-paula"))
		mix_want = OUT_PAULA;
	mix_parent = FindTask(NULL);
	snd_ready = 1;
	if (!StartMixer()) {
		/* the other output, as Sound Output's switch does (RestartMixer):
		 * AHI's unit 0 that does not open must not leave the game silent
		 * (MEASURED 2026-11-16 on the user's PiStorm: s_driver ahi,
		 * ahi.device unit 0 error -1, no sound effects at all) */
		if (mix_stuck)
			return;
		mix_want = (mix_want == OUT_AHI) ? OUT_PAULA : OUT_AHI;
		if (!StartMixer()) {
			I_Printf("[sound] neither output opened: no sound\n");
			return;     /* Sound Output can try again */
		}
	}
	audio_ok = 1;
}

void I_ShutdownSound(void)
{
	if (mix_proc != NULL && !mix_stuck) {
		Signal((struct Task *) mix_proc, SIGBREAKF_CTRL_C);
		Wait(1UL << mix_done_sig);
		mix_proc = NULL;
	}
	MixDumpWrite();
	if (ahi_played) {
		I_Printf("[sound] AHI played %lu buffers (%lu s)\n", (unsigned long) ahi_played,
			 (unsigned long) (ahi_played * MIX_FRAMES / MIX_RATE));
		ahi_played = 0;
	}
	audio_ok = 0;
	snd_ready = 0;
	if (mix_done_sig != -1) {
		FreeSignal(mix_done_sig);
		mix_done_sig = -1;
	}
	if (mix_buf[0] != NULL)
		FreeVec(mix_buf[0]);
	if (mix_buf[1] != NULL)
		FreeVec(mix_buf[1]);
	if (mix_acc != NULL)
		FreeVec(mix_acc);
	mix_buf[0] = mix_buf[1] = NULL;
	mix_acc = NULL;
	FreeSounds();
}

void Amiga_AudioShutdown(void)
{
	Amiga_MusicShutdown();
	I_ShutdownSound();
}

int I_GetMaxChannels(void)
{
	return audio_ok ? NUM_VOICES : 0;
}

int I_GetVoiceCount(void)
{
	int c, n = 0;

	for (c = 0; c < NUM_VOICES; c++)
		if (Playing(c))
			n++;
	return n;
}

sndsrc_t *I_GetSoundSource(int c)
{
	if (c < 0 || c >= NUM_VOICES)
		return NULL;
	if (!Playing(c))
		origin[c] = NULL;
	return origin[c];
}

void I_RemoveSoundSource(int c)
{
	if (c >= 0 && c < NUM_VOICES)
		origin[c] = NULL;
}

void I_UpdateChannel(int c, int volume, int pan, fixed_t x, fixed_t y)
{
	(void) x;
	(void) y;
	if (!audio_ok || c < 0 || c >= NUM_VOICES)
		return;
	ObtainSemaphore(&parm_sem);
	vol_raw[c] = volume;
	sep_raw[c] = pan;
	SetVolumes(c);
	ReleaseSemaphore(&parm_sem);
}

int FMOD_StartSound(int sfx_id, sndsrc_t *orig, int volume, int pan)
{
	int c, best = 0;

	if (!audio_ok || sfx_id < 0 || sfx_id >= num_sfx || sfx[sfx_id].data == NULL)
		return -1;
	/* a free voice, else the oldest */
	for (c = 0; c < NUM_VOICES; c++) {
		if (!Playing(c))
			break;
		if (started[c] < started[best])
			best = c;
	}
	if (c == NUM_VOICES)
		c = best;
	origin[c] = orig;
	StartVoice(c, sfx_id, volume, pan, 0);
	return c;
}

int FMOD_StartSoundPlasma(int sfx_id)
{
	return FMOD_StartSound(sfx_id, NULL, 127, 128);
}

void FMOD_StopSound(sndsrc_t *orig, int sfx_id)
{
	int c;

	if (!audio_ok)
		return;
	for (c = 0; c < NUM_VOICES; c++)
		if (Playing(c) && origin[c] == orig && (sfx_id < 0 || parm[c].sfx == sfx_id))
			StopVoice(c);
}

void I_StopSound(sndsrc_t *orig, int sfx_id)
{
	FMOD_StopSound(orig, sfx_id);
}

int FMOD_StartSFXLoop(int sfx_id, int volume)
{
	if (!audio_ok || sfx_id < 0 || sfx_id >= num_sfx)
		return -1;
	StartVoice(LOOP_SFX, sfx_id, volume, 128, 1);
	return sfx_id;
}

int FMOD_StopSFXLoop(void)
{
	if (audio_ok)
		StopVoice(LOOP_SFX);
	return 0;
}

int FMOD_StartPlasmaLoop(int sfx_id, int volume)
{
	if (!audio_ok || sfx_id < 0 || sfx_id >= num_sfx)
		return -1;
	StartVoice(LOOP_PLASMA, sfx_id, volume, 128, 1);
	return sfx_id;
}

void FMOD_StopPlasmaLoop(void)
{
	if (audio_ok)
		StopVoice(LOOP_PLASMA);
}

void FMOD_PauseSFXLoop(void) { }
void FMOD_ResumeSFXLoop(void) { }

void I_PauseSound(void)
{
	Amiga_MusicPause(1);
	if (!audio_ok)
		return;
	ObtainSemaphore(&parm_sem);
	parm_paused = 1;
	ReleaseSemaphore(&parm_sem);
}

void I_ResumeSound(void)
{
	Amiga_MusicPause(0);
	if (!audio_ok)
		return;
	ObtainSemaphore(&parm_sem);
	parm_paused = 0;
	ReleaseSemaphore(&parm_sem);
}

void I_ResetSound(void)
{
	int c;

	if (!audio_ok)
		return;
	for (c = 0; c < ALL_VOICES; c++)
		StopVoice(c);
}

void I_SetSoundVolume(float volume)
{
	int c;

	if (volume < 0.0f)
		volume = 0.0f;
	if (volume > 100.0f)
		volume = 100.0f;
	sfx_volume = volume;
	if (!audio_ok)
		return;
	ObtainSemaphore(&parm_sem);
	for (c = 0; c < ALL_VOICES; c++)
		SetVolumes(c);
	ReleaseSemaphore(&parm_sem);
}

void Chan_SetSoundVolume(float volume) { I_SetSoundVolume(volume); }

/* --- music: amiga/music_camd.c (see the top) --- */

int FMOD_StartMusic(int mus_id) { return Amiga_MusicStart(mus_id); }
void FMOD_StopMusic(sndsrc_t *orig, int mus_id) { (void) orig; (void) mus_id; Amiga_MusicStop(); }
void FMOD_PauseMusic(void) { Amiga_MusicPause(1); }
void FMOD_ResumeMusic(void) { Amiga_MusicPause(0); }
void FMOD_CreateMusicTracksInit(void) { }
void FMOD_CreateSfxTracksInit(void) { }
void I_StartMusic(int mus_id) { FMOD_StartMusic(mus_id); }
void I_SetMusicVolume(float volume) { Amiga_MusicVolume(volume); }
void Chan_SetMusicVolume(float volume) { Amiga_MusicVolume(volume); }
void Seq_SetGain(float db) { (void) db; }
void I_SetGain(float db) { (void) db; }

void I_UpdateListenerPosition(fixed_t player_world_x, fixed_t player_world_y_depth,
	fixed_t player_eye_world_z_height, angle_t view_angle)
{
	(void) player_world_x; (void) player_world_y_depth;
	(void) player_eye_world_z_height; (void) view_angle;
}
