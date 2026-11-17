/*
 * dls_synth.h -- Doom 64 for AmigaOS: DOOMSND.DLS played by the game
 * (docs/concept-dls-synth.md). Plain C, integer only: the same code runs
 * in the game's mixer and in the host's tests.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#ifndef DLS_SYNTH_H
#define DLS_SYNTH_H

#define DLS_MAX_WAVES    64
#define DLS_MAX_INSTR    128
#define DLS_MAX_REGIONS  1024
#ifndef DLS_VOICES
#define DLS_VOICES       24
#endif
#define DLS_SEGMENT      32         /* frames between envelope steps */

struct DlsWave {
	const short *pcm;           /* native byte order (swapped in place) */
	int frames;
	int rate;
};

struct DlsRegion {
	int key_lo, key_hi, vel_lo, vel_hi;
	int wave;                   /* index into waves[], -1 = none usable */
	int root;                   /* the key the wave sounds at its rate */
	int fine;                   /* cents */
	int atten_cb;
	int loop_start, loop_end;   /* frames; loop_end 0 = played once */
};

struct DlsInstr {
	int first, count;           /* regions */
	int delay_tc, attack_tc, hold_tc, decay_tc, release_tc;
	int sustain_cb;             /* 0 = full */
	int pan;                    /* -500..500 (0.1%) */
	int atten_cb;
};

struct DlsBank {
	struct DlsWave wave[DLS_MAX_WAVES];
	int nwaves;
	struct DlsInstr instr[DLS_MAX_INSTR];
	int ninstr;
	struct DlsRegion region[DLS_MAX_REGIONS];
	int nregions;
	int program[128];           /* program -> instrument, -1 = none */
	int skipped;                /* things the synthesizer does not play */
};

struct DlsVoice {
	int on;
	int chan, key, vel;
	const struct DlsInstr *ins;
	const struct DlsRegion *rg;
	const short *pcm;
	unsigned int idx, frac, step;   /* frames, 16-bit fraction, 16.16 */
	unsigned int end;               /* loop end or the wave's end */
	unsigned int loop_start, loop_len;  /* loop_len 0: once */
	int stage;                      /* DLS_STAGE_... */
	int left;                       /* segments left in delay/hold */
	int env;                        /* Q24, 1 << 24 = full */
	int a_step, d_step, r_step;     /* the envelope per segment (note on) */
	int sus;                        /* the sustain level, Q24 */
	int hold;                       /* hold segments */
	int held;                       /* released while the pedal is down */
	int cb;                         /* the last segment's attenuation */
	int lg, rg_;                    /* the segment's gains, Q15 */
	unsigned int age;
};

struct DlsChannel {
	int program, cc7, cc10, cc11, pedal;
	int bend;                       /* -8192..8191 */
	int bend_range;                 /* cents */
	int rpn_msb, rpn_lsb;
};

struct DlsSynth {
	const struct DlsBank *bank;
	int rate;
	int master;                     /* Q16: the whole music's gain */
	int maxvoices;                  /* voices a new note may take (<= DLS_VOICES) */
	struct DlsVoice v[DLS_VOICES];
	struct DlsChannel ch[16];
	unsigned int age;
	int peak_voices;
};

/* DOOMSND.DLS in memory, parsed in place (its samples turned to native
 * byte order); the bank points into `file', which must stay; 0 = not a
 * DLS file this synthesizer plays */
int Dls_Load(struct DlsBank *bank, unsigned char *file, int len);

void Dls_Init(struct DlsSynth *s, const struct DlsBank *bank, int rate);
void Dls_Event(struct DlsSynth *s, int status, int d1, int d2);
/* every voice into its release (a new song, a stop) */
void Dls_ReleaseAll(struct DlsSynth *s);
/* every voice silent at once */
void Dls_Silence(struct DlsSynth *s);
/* adds DLS_SEGMENT stereo frames (L, R ints) into acc */
void Dls_Segment(struct DlsSynth *s, int *acc);
int Dls_Active(const struct DlsSynth *s);

#endif
