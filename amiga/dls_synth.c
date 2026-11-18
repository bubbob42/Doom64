/*
 * dls_synth.c -- Doom 64 for AmigaOS: DOOMSND.DLS played by the game
 * (docs/concept-dls-synth.md).
 *
 * A small sample player for what the remaster's DLS uses (MEASURED
 * 2026-11-17: 33 waves of 16-bit mono at 22,050 Hz, key-split regions with
 * root keys and forward loops, an instrument-level volume envelope and pan,
 * nothing else), played the way FluidSynth plays the SoundFont that
 * tools/dls2sf2.py makes from the same file -- which sounded right on the
 * user's mt32-pi:
 *   - the volume envelope: delay, attack linear in amplitude, hold, decay
 *     and release linear in decibels over 96 dB (FluidSynth's volenv), the
 *     sustain level as attenuation; times in time cents as the SoundFont's
 *     generators (the DLS values rounded as dls2sf2.py rounds them);
 *   - loudness from the SoundFont's default modulators: velocity, CC7 and
 *     CC11 through the concave curve (960 cB), plus the instrument's and
 *     the region's attenuation; pan from CC10 and the instrument, sine law;
 *   - pitch from the region's root key and fine tune, the pitch wheel with
 *     RPN 0's range, the wave's rate against the output's;
 *   - the sustain pedal (CC64), All Notes Off (123), All Sound Off (120),
 *     Reset All Controllers (121).
 * Not played: filters (FluidSynth's default velocity-to-cutoff modulator),
 * LFOs, EG2, reverb and chorus -- the DLS and the songs use none of them.
 *
 * Integer only, every curve from tools/gen_synth_tables.py's tables, so the
 * game's mixer and the host's tests give the same bytes. The envelopes and
 * gains step every DLS_SEGMENT frames (1.5 ms at 22 kHz); the samples are
 * interpolated linearly, as the sound effects are.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include <string.h>

#include "dls_synth.h"
#include "synth_tables.h"

#define ENV_ONE     (1 << 24)
#define TC_NONE     (-12000)
#define KILL_CB     600         /* a releasing voice this far down ends */

enum { ST_DELAY, ST_ATTACK, ST_HOLD, ST_DECAY, ST_SUSTAIN, ST_RELEASE };

/* DLS connection destinations (DLS Level 1/2) */
#define DST_ATTENUATION       0x0001
#define DST_PAN               0x0004
#define DST_EG1_ATTACKTIME    0x0206
#define DST_EG1_DECAYTIME     0x0207
#define DST_EG1_RELEASETIME   0x0209
#define DST_EG1_SUSTAINLEVEL  0x020A
#define DST_EG1_DELAYTIME     0x020B
#define DST_EG1_HOLDTIME      0x020C
#define DST_LFO_FREQUENCY     0x0104
#define DST_LFO_STARTDELAY    0x0105

/* ------------------------------------------------------------------ */
/* reading the file */

static unsigned int Le32(const unsigned char *p)
{
	return (unsigned int) p[0] | ((unsigned int) p[1] << 8) |
	       ((unsigned int) p[2] << 16) | ((unsigned int) p[3] << 24);
}

static int Le16s(const unsigned char *p)
{
	return (short) (p[0] | (p[1] << 8));
}

static int Id(const unsigned char *p, const char *id)
{
	return p[0] == (unsigned char) id[0] && p[1] == (unsigned char) id[1] &&
	       p[2] == (unsigned char) id[2] && p[3] == (unsigned char) id[3];
}

/* the next chunk at *p before end: its id at *cid, its data, its length */
static int NextChunk(const unsigned char **p, const unsigned char *end, const unsigned char **cid,
		     const unsigned char **data, unsigned int *len)
{
	unsigned int ln;

	if (end - *p < 8)
		return 0;
	ln = Le32(*p + 4);
	if (ln > (unsigned int) (end - *p - 8))
		return 0;
	*cid = *p;
	*data = *p + 8;
	*len = ln;
	*p += 8 + ln + (ln & 1);
	return 1;
}

/* DLS value x / 65536, rounded as tools/dls2sf2.py's r16 */
static int R16(int x)
{
	return (int) (((long long) x + 32768) >> 16);
}

static int Clamp(int x, int lo, int hi)
{
	return x < lo ? lo : (x > hi ? hi : x);
}

/* DLS time (time cents x 65536) -> time cents, as dls2sf2.py's tc() */
static int TimeCents(int scale)
{
	if (scale == (int) 0x80000000)
		return TC_NONE;
	return Clamp(R16(scale), TC_NONE, 8000);
}

/* the attenuation in centibels whose amplitude is amp (Q16): the first
 * table entry at or below it */
static int AmpToCb(unsigned int amp)
{
	int lo = 0, hi = 1440, mid;

	if (amp >= synth_cb_amp[0])
		return 0;
	while (lo < hi) {
		mid = (lo + hi) / 2;
		if (synth_cb_amp[mid] <= amp)
			hi = mid;
		else
			lo = mid + 1;
	}
	return lo;
}

struct WaveSmp {
	int unity, fine, gain;
	int loop_start, loop_len;   /* loop_len 0: none */
	int have;
};

static void ReadWsmp(const unsigned char *q, unsigned int len, struct WaveSmp *w)
{
	unsigned int cb, nloops;

	memset(w, 0, sizeof(*w));
	w->unity = 60;
	if (len < 20)
		return;
	cb = Le32(q);
	w->unity = q[4] | (q[5] << 8);
	w->fine = Le16s(q + 6);
	w->gain = (int) Le32(q + 8);
	nloops = Le32(q + 16);
	if (nloops && cb + 16 <= len) {
		w->loop_start = (int) Le32(q + cb + 8);
		w->loop_len = (int) Le32(q + cb + 12);
	}
	w->have = 1;
}

/* an art1/art2 chunk's connections without a source into the instrument */
static void ReadArt(const unsigned char *q, unsigned int len, struct DlsInstr *ins, int *skipped)
{
	unsigned int cb, n, i;
	const unsigned char *c;
	int src, ctl, dst, scale, permille;

	if (len < 8)
		return;
	cb = Le32(q);
	n = Le32(q + 4);
	for (i = 0; i < n && cb + 12 * (i + 1) <= len; i++) {
		c = q + cb + 12 * i;
		src = c[0] | (c[1] << 8);
		ctl = c[2] | (c[3] << 8);
		dst = c[4] | (c[5] << 8);
		scale = (int) Le32(c + 8);
		if (src != 0 || ctl != 0) {
			(*skipped)++;
			continue;
		}
		switch (dst) {
		case DST_EG1_ATTACKTIME: ins->attack_tc = TimeCents(scale); break;
		case DST_EG1_DECAYTIME: ins->decay_tc = TimeCents(scale); break;
		case DST_EG1_RELEASETIME: ins->release_tc = TimeCents(scale); break;
		case DST_EG1_DELAYTIME: ins->delay_tc = TimeCents(scale); break;
		case DST_EG1_HOLDTIME: ins->hold_tc = TimeCents(scale); break;
		case DST_EG1_SUSTAINLEVEL:
			permille = Clamp(R16(scale), 0, 1000);
			ins->sustain_cb = permille <= 0 ? 1440 :
				AmpToCb((unsigned int) ((65535LL * permille + 500) / 1000));
			break;
		case DST_PAN: ins->pan = Clamp(R16(scale), -500, 500); break;
		case DST_ATTENUATION: ins->atten_cb = Clamp(R16(-scale), 0, 1440); break;
		case DST_LFO_FREQUENCY:
		case DST_LFO_STARTDELAY:
			break;          /* no LFO depth anywhere: nothing to hear */
		default:
			(*skipped)++;
			break;
		}
	}
}

static void ReadLart(const unsigned char *p, const unsigned char *end, struct DlsInstr *ins, int *skipped)
{
	const unsigned char *cid, *q;
	unsigned int ln;

	while (NextChunk(&p, end, &cid, &q, &ln))
		if (Id(cid, "art1") || Id(cid, "art2"))
			ReadArt(q, ln, ins, skipped);
}

int Dls_Load(struct DlsBank *bank, unsigned char *file, int len)
{
	static struct WaveSmp wsmp[DLS_MAX_WAVES];
	static unsigned int wave_off[DLS_MAX_WAVES];
	static unsigned int cue_off[DLS_MAX_REGIONS];
	const unsigned char *p, *end = file + len, *cid, *q, *wvpl = NULL, *wvpl_end = NULL;
	const unsigned char *lins = NULL, *lins_end = NULL;
	unsigned int ln, ncues = 0, i;
	int w, k;

	memset(bank, 0, sizeof(*bank));
	for (k = 0; k < 128; k++)
		bank->program[k] = -1;
	if (len < 12 || !Id(file, "RIFF") || !Id(file + 8, "DLS "))
		return 0;
	p = file + 12;
	while (NextChunk(&p, end, &cid, &q, &ln)) {
		if (Id(cid, "LIST") && ln >= 4 && Id(q, "wvpl")) {
			wvpl = q + 4;
			wvpl_end = q + ln;
		} else if (Id(cid, "LIST") && ln >= 4 && Id(q, "lins")) {
			lins = q + 4;
			lins_end = q + ln;
		} else if (Id(cid, "ptbl") && ln >= 8) {
			unsigned int cb = Le32(q);

			ncues = Le32(q + 4);
			if (ncues > DLS_MAX_REGIONS)
				ncues = DLS_MAX_REGIONS;
			for (i = 0; i < ncues && cb + 4 * (i + 1) <= ln; i++)
				cue_off[i] = Le32(q + cb + 4 * i);
			ncues = i;
		}
	}
	if (wvpl == NULL || lins == NULL)
		return 0;

	/* the waves */
	p = wvpl;
	while (NextChunk(&p, wvpl_end, &cid, &q, &ln)) {
		const unsigned char *wp = q + 4, *wend = q + ln, *c2, *q2;
		unsigned int l2;
		int tag = 0, chans = 0, rate = 0, bits = 0;
		unsigned char *pcm = NULL;
		unsigned int pcm_len = 0;

		if (!Id(cid, "LIST") || ln < 4 || !Id(q, "wave"))
			continue;
		if (bank->nwaves >= DLS_MAX_WAVES) {
			bank->skipped++;
			continue;
		}
		w = bank->nwaves++;
		wave_off[w] = (unsigned int) (cid - wvpl);
		memset(&wsmp[w], 0, sizeof(wsmp[w]));
		while (NextChunk(&wp, wend, &c2, &q2, &l2)) {
			if (Id(c2, "fmt ") && l2 >= 16) {
				tag = q2[0] | (q2[1] << 8);
				chans = q2[2] | (q2[3] << 8);
				rate = (int) Le32(q2 + 4);
				bits = q2[14] | (q2[15] << 8);
			} else if (Id(c2, "data")) {
				pcm = (unsigned char *) q2;
				pcm_len = l2;
			} else if (Id(c2, "wsmp")) {
				ReadWsmp(q2, l2, &wsmp[w]);
			}
		}
		bank->wave[w].pcm = NULL;
		if (tag != 1 || chans != 1 || bits != 16 || rate <= 0 || pcm == NULL ||
		    ((pcm - file) & 1)) {
			bank->skipped++;        /* only 16-bit mono PCM is played */
			continue;
		}
#if defined(__mc68000__) || defined(__m68k__) || defined(mc68000)
		for (i = 0; i + 1 < pcm_len; i += 2) {
			unsigned char t = pcm[i];

			pcm[i] = pcm[i + 1];
			pcm[i + 1] = t;
		}
#endif
		bank->wave[w].pcm = (const short *) pcm;
		bank->wave[w].frames = (int) (pcm_len / 2);
		bank->wave[w].rate = rate;
	}

	/* the instruments */
	p = lins;
	while (NextChunk(&p, lins_end, &cid, &q, &ln)) {
		const unsigned char *ip = q + 4, *iend = q + ln, *c2, *q2;
		unsigned int l2;
		struct DlsInstr *ins;
		int program = -1;

		if (!Id(cid, "LIST") || ln < 4 || !Id(q, "ins "))
			continue;
		if (bank->ninstr >= DLS_MAX_INSTR) {
			bank->skipped++;
			continue;
		}
		ins = &bank->instr[bank->ninstr];
		memset(ins, 0, sizeof(*ins));
		ins->delay_tc = ins->attack_tc = ins->hold_tc = TC_NONE;
		ins->decay_tc = ins->release_tc = TC_NONE;
		ins->first = bank->nregions;
		while (NextChunk(&ip, iend, &c2, &q2, &l2)) {
			if (Id(c2, "insh") && l2 >= 12) {
				unsigned int bnk = Le32(q2 + 4);

				program = (bnk & 0x80000000u) ? -1 : (int) (Le32(q2 + 8) & 0x7f);
				if (bnk & 0x80000000u)
					bank->skipped++;        /* drum kits: none in the file */
			} else if (Id(c2, "LIST") && l2 >= 4 && (Id(q2, "lart") || Id(q2, "lar2"))) {
				ReadLart(q2 + 4, q2 + l2, ins, &bank->skipped);
			} else if (Id(c2, "LIST") && l2 >= 4 && Id(q2, "lrgn")) {
				const unsigned char *rp = q2 + 4, *rend = q2 + l2, *c3, *q3;
				unsigned int l3;

				while (NextChunk(&rp, rend, &c3, &q3, &l3)) {
					const unsigned char *gp = q3 + 4, *gend = q3 + l3, *c4, *q4;
					unsigned int l4, cue = 0xffffffffu;
					struct DlsRegion *rg;
					struct WaveSmp rws;

					if (!Id(c3, "LIST") || l3 < 4 || !(Id(q3, "rgn ") || Id(q3, "rgn2")))
						continue;
					if (bank->nregions >= DLS_MAX_REGIONS) {
						bank->skipped++;
						continue;
					}
					rg = &bank->region[bank->nregions];
					memset(rg, 0, sizeof(*rg));
					memset(&rws, 0, sizeof(rws));
					rg->key_hi = rg->vel_hi = 127;
					while (NextChunk(&gp, gend, &c4, &q4, &l4)) {
						if (Id(c4, "rgnh") && l4 >= 8) {
							rg->key_lo = q4[0] | (q4[1] << 8);
							rg->key_hi = q4[2] | (q4[3] << 8);
							rg->vel_lo = q4[4] | (q4[5] << 8);
							rg->vel_hi = q4[6] | (q4[7] << 8);
						} else if (Id(c4, "wsmp")) {
							ReadWsmp(q4, l4, &rws);
						} else if (Id(c4, "wlnk") && l4 >= 12) {
							cue = Le32(q4 + 8);
						} else if (Id(c4, "LIST") && l4 >= 4 &&
							   (Id(q4, "lart") || Id(q4, "lar2"))) {
							bank->skipped++;  /* region articulation: none in the file */
						}
					}
					/* the cue -> the wave (by the pool table's offsets) */
					rg->wave = -1;
					if (ncues) {
						if (cue < ncues)
							for (w = 0; w < bank->nwaves; w++)
								if (wave_off[w] == cue_off[cue])
									rg->wave = w;
					} else if (cue < (unsigned int) bank->nwaves) {
						rg->wave = (int) cue;
					}
					if (rg->wave >= 0 && bank->wave[rg->wave].pcm == NULL)
						rg->wave = -1;
					if (rg->wave < 0) {
						bank->skipped++;
						continue;
					}
					if (!rws.have)
						rws = wsmp[rg->wave];
					if (!rws.have)
						rws.unity = 60;
					rg->root = Clamp(rws.unity, 0, 127);
					rg->fine = Clamp(rws.fine, -99, 99);
					rg->atten_cb = rws.gain ? Clamp(R16(-rws.gain), 0, 1440) : 0;
					if (rws.loop_len > 0 && rws.loop_start >= 0 &&
					    rws.loop_start + rws.loop_len <= bank->wave[rg->wave].frames) {
						rg->loop_start = rws.loop_start;
						rg->loop_end = rws.loop_start + rws.loop_len;
					}
					bank->nregions++;
				}
			}
		}
		ins->count = bank->nregions - ins->first;
		if (program >= 0 && bank->program[program] < 0)
			bank->program[program] = bank->ninstr;
		bank->ninstr++;
	}
	return bank->ninstr > 0 && bank->nwaves > 0;
}

/* ------------------------------------------------------------------ */
/* the synthesizer */

/* x * 2^(cents / 1200) */
static unsigned int Pow2Mul(unsigned int x, int cents)
{
	int oct, c;
	long long r;

	oct = cents >= 0 ? cents / 1200 : -((-cents + 1199) / 1200);
	c = cents - oct * 1200;
	r = ((long long) x * synth_pow2_cents[c]) >> 16;
	if (oct > 0)
		r <<= (oct > 24 ? 24 : oct);
	else if (oct < 0)
		r = oct < -40 ? 0 : (r >> -oct);
	if (r > 0x7fffffffLL)
		r = 0x7fffffffLL;
	return (unsigned int) r;
}

/* a time in segments: 0 allowed (delay, hold) or at least 1 */
static int Segments(const struct DlsSynth *s, int tc, int zero_ok)
{
	unsigned int n;

	if (tc <= TC_NONE)
		return zero_ok ? 0 : 1;
	n = (Pow2Mul((unsigned int) s->rate, tc) + DLS_SEGMENT / 2) / DLS_SEGMENT;
	if (n < 1)
		return zero_ok ? 0 : 1;
	return n > 0x7fffffffu ? 0x7fffffff : (int) n;
}

static void SetStep(struct DlsSynth *s, struct DlsVoice *v)
{
	const struct DlsChannel *c = &s->ch[v->chan];
	unsigned int ratio;
	int cents;

	ratio = (unsigned int) (((long long) s->bank->wave[v->rg->wave].rate << 16) / s->rate);
	cents = (v->key - v->rg->root) * 100 + v->rg->fine + c->bend * c->bend_range / 8192;
	v->step = Pow2Mul(ratio, cents);
}

static void Release(struct DlsVoice *v)
{
	unsigned int amp;
	int cb;

	if (v->stage == ST_DELAY) {
		v->on = 0;
		return;
	}
	if (v->stage == ST_ATTACK) {
		/* the same loudness on in decibels, as FluidSynth turns its
		 * attack's linear value into the release's */
		amp = (unsigned int) (v->env >> 8);
		cb = amp ? AmpToCb(amp) : 960;
		v->env = cb >= 960 ? 0 : ENV_ONE - (int) (((long long) cb << 24) / 960);
	}
	v->stage = ST_RELEASE;
	v->held = 0;
}

/* a voice for a new note among the first maxvoices: a free one, else the
 * quietest releasing one, else the oldest (voices beyond a lowered limit
 * end on their own) */
static struct DlsVoice *Alloc(struct DlsSynth *s)
{
	struct DlsVoice *best = NULL;
	int i, n = s->maxvoices;

	if (n < 1 || n > DLS_VOICES)
		n = DLS_VOICES;
	for (i = 0; i < n; i++)
		if (!s->v[i].on)
			return &s->v[i];
	for (i = 0; i < n; i++)
		if (s->v[i].stage == ST_RELEASE && (best == NULL || s->v[i].cb > best->cb))
			best = &s->v[i];
	if (best != NULL)
		return best;
	best = &s->v[0];
	for (i = 1; i < n; i++)
		if (s->v[i].age < best->age)
			best = &s->v[i];
	return best;
}

static void NoteOn(struct DlsSynth *s, int chan, int key, int vel)
{
	const struct DlsBank *b = s->bank;
	const struct DlsInstr *ins;
	const struct DlsRegion *rg = NULL;
	struct DlsVoice *v;
	int n, i;

	n = b->program[s->ch[chan].program];
	if (n < 0)
		return;
	ins = &b->instr[n];
	for (i = 0; i < ins->count; i++) {
		const struct DlsRegion *r = &b->region[ins->first + i];

		if (key >= r->key_lo && key <= r->key_hi && vel >= r->vel_lo && vel <= r->vel_hi) {
			rg = r;
			break;
		}
	}
	if (rg == NULL)
		return;
	v = Alloc(s);
	memset(v, 0, sizeof(*v));
	v->on = 1;
	v->chan = chan;
	v->key = key;
	v->vel = vel;
	v->ins = ins;
	v->rg = rg;
	v->pcm = b->wave[rg->wave].pcm;
	if (rg->loop_end > rg->loop_start) {
		v->end = (unsigned int) rg->loop_end;
		v->loop_start = (unsigned int) rg->loop_start;
		v->loop_len = (unsigned int) (rg->loop_end - rg->loop_start);
	} else {
		v->end = (unsigned int) b->wave[rg->wave].frames;
	}
	v->age = ++s->age;
	v->a_step = ENV_ONE / Segments(s, ins->attack_tc, 0);
	v->d_step = ENV_ONE / Segments(s, ins->decay_tc, 0);
	v->r_step = ENV_ONE / Segments(s, ins->release_tc, 0);
	v->sus = ENV_ONE - (int) (((long long) ins->sustain_cb << 24) / 960);
	if (v->sus < 0)
		v->sus = 0;
	v->hold = Segments(s, ins->hold_tc, 1);
	v->left = Segments(s, ins->delay_tc, 1);
	v->stage = v->left > 0 ? ST_DELAY : ST_ATTACK;
	v->cb = 1440;
	SetStep(s, v);
}

static void NoteOff(struct DlsSynth *s, int chan, int key)
{
	int i;

	for (i = 0; i < DLS_VOICES; i++) {
		struct DlsVoice *v = &s->v[i];

		if (!v->on || v->chan != chan || v->key != key || v->stage == ST_RELEASE || v->held)
			continue;
		if (s->ch[chan].pedal)
			v->held = 1;
		else
			Release(v);
	}
}

static void Rebend(struct DlsSynth *s, int chan)
{
	int i;

	for (i = 0; i < DLS_VOICES; i++)
		if (s->v[i].on && s->v[i].chan == chan)
			SetStep(s, &s->v[i]);
}

static void PedalUp(struct DlsSynth *s, int chan)
{
	int i;

	for (i = 0; i < DLS_VOICES; i++)
		if (s->v[i].on && s->v[i].chan == chan && s->v[i].held)
			Release(&s->v[i]);
}

static void Control(struct DlsSynth *s, int chan, int cc, int val)
{
	struct DlsChannel *c = &s->ch[chan];
	int i;

	switch (cc) {
	case 7: c->cc7 = val; break;
	case 10: c->cc10 = val; break;
	case 11: c->cc11 = val; break;
	case 64:
		c->pedal = val >= 64;
		if (!c->pedal)
			PedalUp(s, chan);
		break;
	case 101: c->rpn_msb = val; break;
	case 100: c->rpn_lsb = val; break;
	case 99: case 98: c->rpn_msb = c->rpn_lsb = 127; break;
	case 6:
		if (c->rpn_msb == 0 && c->rpn_lsb == 0) {
			c->bend_range = val * 100 + c->bend_range % 100;
			Rebend(s, chan);
		}
		break;
	case 38:
		if (c->rpn_msb == 0 && c->rpn_lsb == 0) {
			c->bend_range = (c->bend_range / 100) * 100 + (val < 100 ? val : 99);
			Rebend(s, chan);
		}
		break;
	case 120:
		for (i = 0; i < DLS_VOICES; i++)
			if (s->v[i].on && s->v[i].chan == chan)
				s->v[i].on = 0;
		break;
	case 121:
		c->bend = 0;
		c->cc11 = 127;
		c->pedal = 0;
		c->rpn_msb = c->rpn_lsb = 127;
		PedalUp(s, chan);
		Rebend(s, chan);
		break;
	case 123:
		for (i = 0; i < DLS_VOICES; i++)
			if (s->v[i].on && s->v[i].chan == chan && s->v[i].stage != ST_RELEASE)
				Release(&s->v[i]);
		break;
	default:
		break;
	}
}

void Dls_Init(struct DlsSynth *s, const struct DlsBank *bank, int rate)
{
	int i;

	memset(s, 0, sizeof(*s));
	s->bank = bank;
	s->rate = rate > 0 ? rate : 22050;
	s->master = 65536;
	s->maxvoices = DLS_VOICES;
	for (i = 0; i < 16; i++) {
		s->ch[i].cc7 = 100;
		s->ch[i].cc10 = 64;
		s->ch[i].cc11 = 127;
		s->ch[i].bend_range = 200;
		s->ch[i].rpn_msb = s->ch[i].rpn_lsb = 127;
	}
}

void Dls_Event(struct DlsSynth *s, int status, int d1, int d2)
{
	int chan = status & 15;

	switch (status & 0xf0) {
	case 0x90:
		if (d2 > 0) {
			NoteOn(s, chan, d1, d2);
			break;
		}
		/* fall through: note on with velocity 0 */
	case 0x80:
		NoteOff(s, chan, d1);
		break;
	case 0xb0:
		Control(s, chan, d1, d2);
		break;
	case 0xc0:
		s->ch[chan].program = d1;
		break;
	case 0xe0:
		s->ch[chan].bend = ((d2 << 7) | d1) - 8192;
		Rebend(s, chan);
		break;
	default:
		break;
	}
}

void Dls_ReleaseAll(struct DlsSynth *s)
{
	int i;

	for (i = 0; i < DLS_VOICES; i++)
		if (s->v[i].on && s->v[i].stage != ST_RELEASE)
			Release(&s->v[i]);
}

void Dls_Silence(struct DlsSynth *s)
{
	int i;

	for (i = 0; i < DLS_VOICES; i++)
		s->v[i].on = 0;
}

int Dls_Active(const struct DlsSynth *s)
{
	int i, n = 0;

	for (i = 0; i < DLS_VOICES; i++)
		if (s->v[i].on)
			n++;
	return n;
}

/* one segment of the envelope; 0: the voice has ended */
static int Envelope(struct DlsVoice *v)
{
	switch (v->stage) {
	case ST_DELAY:
		if (--v->left > 0)
			break;
		v->stage = ST_ATTACK;
		/* fall through */
	case ST_ATTACK:
		v->env += v->a_step;
		if (v->env < ENV_ONE)
			break;
		v->env = ENV_ONE;
		v->left = v->hold;
		v->stage = ST_HOLD;
		if (v->left > 0)
			break;
		/* fall through */
	case ST_HOLD:
		if (v->stage == ST_HOLD && v->left > 0 && --v->left > 0)
			break;
		v->stage = ST_DECAY;
		/* fall through */
	case ST_DECAY:
		if (v->env > v->sus) {
			v->env -= v->d_step;
			if (v->env > v->sus)
				break;
		}
		v->env = v->sus;
		v->stage = ST_SUSTAIN;
		break;
	case ST_SUSTAIN:
		break;
	case ST_RELEASE:
		v->env -= v->r_step;
		if (v->env <= 0)
			return 0;
		break;
	}
	return 1;
}

static void Gains(struct DlsSynth *s, struct DlsVoice *v)
{
	const struct DlsChannel *c = &s->ch[v->chan];
	int cb, pan;
	unsigned int amp, gain;

	cb = synth_concave_cb[v->vel] + synth_concave_cb[c->cc7] + synth_concave_cb[c->cc11] +
	     v->ins->atten_cb + v->rg->atten_cb;
	if (v->stage >= ST_DECAY)
		cb += (960 * ((ENV_ONE - v->env) >> 10)) >> 14;
	v->cb = cb;
	amp = cb > 1440 ? 0 : synth_cb_amp[cb];
	if (v->stage == ST_ATTACK)
		amp = (amp * (unsigned int) (v->env >> 9)) >> 15;
	else if (v->stage == ST_DELAY)
		amp = 0;
	gain = (amp * ((unsigned int) s->master >> 1)) >> 15;     /* master <= 65536 */
	if (gain > 65535)
		gain = 65535;
	pan = Clamp(v->ins->pan + (c->cc10 - 64) * 500 / 64, -500, 500);
	v->lg = (int) ((gain * (unsigned int) synth_pan_q15[500 - pan]) >> 16);
	v->rg_ = (int) ((gain * (unsigned int) synth_pan_q15[500 + pan]) >> 16);
}

/* n (>= 1) samples whose next one is inside the wave, from base at the
 * 16.16 position pos, into acc (stereo); the position after them.
 *
 * The C is the reference (the host's renders). On a 68060 the same
 * arithmetic, scheduled by hand from the M68060 User's Manual (section 10):
 * GCC's loop took about 30 cycles a sample (MEASURED 2026-11-18 on the
 * A4000D: 7.6 ms per 46 ms buffer, 12 voices on average) -- BFEXTU for the
 * fraction is 6 cycles in the primary pipeline only, and the index shifted
 * right before its use as Xi.l*2 stalls 3 more. Here the fraction comes from
 * MOVEQ/MOVE.W/LSR.W (both pipelines), the next sample's index is ready long
 * before the loads, one pointer runs through acc, the shifts pair: about 17
 * cycles by the manual's tables. The checksums of gmake synth-bench prove
 * the bytes (SynthBench on the Amiga against synth_test on the host). */
#if defined(__GNUC__) && defined(__mc68060__)
#define DLS_RUN_060 1
#endif

static unsigned int Run(const short *base, unsigned int pos, unsigned int step, int *acc, int n,
			int lg, int rg)
{
#ifdef DLS_RUN_060
	int *end = acc + 2 * n;
	unsigned int idx;
	int f, t;
	const short *sa, *sb;

	if (lg == rg) {
		/* in the middle: one product for both sides */
		__asm__ volatile (
			"	move.l	%[pos],%[idx]\n"
			"	lsr.l	#8,%[idx]\n"
			"	lsr.l	#8,%[idx]\n"
			"1:	movea.w	(%[base],%[idx].l*2),%[sa]\n"
			"	moveq	#0,%[f]\n"
			"	movea.w	(2,%[base],%[idx].l*2),%[sb]\n"
			"	move.w	%[pos],%[f]\n"
			"	lsr.w	#8,%[f]\n"
			"	move.l	%[sb],%[t]\n"
			"	sub.l	%[sa],%[t]\n"
			"	add.l	%[step],%[pos]\n"
			"	muls.l	%[f],%[t]\n"
			"	move.l	%[pos],%[idx]\n"
			"	asr.l	#8,%[t]\n"
			"	lsr.l	#8,%[idx]\n"
			"	add.l	%[sa],%[t]\n"
			"	lsr.l	#8,%[idx]\n"
			"	muls.l	%[lg],%[t]\n"
			"	asr.l	#8,%[t]\n"
			"	asr.l	#7,%[t]\n"
			"	add.l	%[t],(%[acc])+\n"
			"	add.l	%[t],(%[acc])+\n"
			"	cmpa.l	%[acc],%[end]\n"
			"	bne.s	1b\n"
			: [pos] "+d" (pos), [acc] "+a" (acc), [idx] "=&d" (idx), [f] "=&d" (f),
			  [t] "=&d" (t), [sa] "=&a" (sa), [sb] "=&a" (sb)
			: [base] "a" (base), [step] "d" (step), [lg] "d" (lg), [end] "a" (end)
			: "cc", "memory");
	} else {
		__asm__ volatile (
			"	move.l	%[pos],%[idx]\n"
			"	lsr.l	#8,%[idx]\n"
			"	lsr.l	#8,%[idx]\n"
			"1:	movea.w	(%[base],%[idx].l*2),%[sa]\n"
			"	moveq	#0,%[f]\n"
			"	movea.w	(2,%[base],%[idx].l*2),%[sb]\n"
			"	move.w	%[pos],%[f]\n"
			"	lsr.w	#8,%[f]\n"
			"	move.l	%[sb],%[t]\n"
			"	sub.l	%[sa],%[t]\n"
			"	add.l	%[step],%[pos]\n"
			"	muls.l	%[f],%[t]\n"
			"	move.l	%[pos],%[idx]\n"
			"	asr.l	#8,%[t]\n"
			"	lsr.l	#8,%[idx]\n"
			"	add.l	%[sa],%[t]\n"
			"	lsr.l	#8,%[idx]\n"
			"	move.l	%[t],%[f]\n"
			"	muls.l	%[lg],%[f]\n"
			"	muls.l	%[rg],%[t]\n"
			"	asr.l	#8,%[f]\n"
			"	asr.l	#8,%[t]\n"
			"	asr.l	#7,%[f]\n"
			"	asr.l	#7,%[t]\n"
			"	add.l	%[f],(%[acc])+\n"
			"	add.l	%[t],(%[acc])+\n"
			"	cmpa.l	%[acc],%[end]\n"
			"	bne.s	1b\n"
			: [pos] "+d" (pos), [acc] "+a" (acc), [idx] "=&d" (idx), [f] "=&d" (f),
			  [t] "=&d" (t), [sa] "=&a" (sa), [sb] "=&a" (sb)
			: [base] "a" (base), [step] "d" (step), [lg] "d" (lg), [rg] "d" (rg),
			  [end] "a" (end)
			: "cc", "memory");
	}
	return pos;
#else
	const short *q;
	int k, a, x;

	for (k = 0; k < n; k++) {
		q = base + (pos >> 16);
		a = q[0];
		x = a + (((q[1] - a) * (int) ((pos >> 8) & 0xff)) >> 8);
		acc[0] += (x * lg) >> 15;
		acc[1] += (x * rg) >> 15;
		acc += 2;
		pos += step;
	}
	return pos;
#endif
}

/* one segment of a voice into acc; 0: a wave played once has ended.
 * The samples whose next one (for the interpolation) is still inside the
 * wave run without checks (Run); the one at the loop's end or the wave's
 * end takes the careful way -- the same numbers as one loop that checks
 * every sample (gmake synth-check's renders, byte for byte). */
static int Mix(struct DlsVoice *v, int *acc)
{
	const short *d = v->pcm;
	unsigned int idx = v->idx, frac = v->frac, end = v->end, step = v->step;
	unsigned int n, pos, room;
	int lg = v->lg, rg = v->rg_;
	int left = DLS_SEGMENT, a, b, x;

	while (left > 0) {
		/* how many samples from here keep idx + 1 < end */
		n = 0;
		if (idx + 1 < end) {
			room = end - 1 - idx;
			if (room > 0x7fff)
				room = 0x7fff;  /* pos below stays within 32 bits */
			room <<= 16;
			n = step ? (room - frac - 1) / step + 1 : (unsigned int) left;
			if (n > (unsigned int) left)
				n = (unsigned int) left;
		}
		if (n > 0) {
			pos = Run(d + idx, frac, step, acc, (int) n, lg, rg);
			acc += 2 * n;
			idx += pos >> 16;
			frac = pos & 0xffff;
			left -= (int) n;
		} else {
			/* the last sample before the end: the next one is the
			 * loop's start, or silence */
			a = d[idx];
			b = v->loop_len ? d[v->loop_start] : 0;
			x = a + (((b - a) * (int) (frac >> 8)) >> 8);
			acc[0] += (x * lg) >> 15;
			acc[1] += (x * rg) >> 15;
			acc += 2;
			frac += step & 0xffff;
			idx += (step >> 16) + (frac >> 16);
			frac &= 0xffff;
			left--;
		}
		if (idx >= end) {
			if (!v->loop_len)
				return 0;
			do
				idx -= v->loop_len;
			while (idx >= end);
		}
	}
	v->idx = idx;
	v->frac = frac;
	return 1;
}

void Dls_Segment(struct DlsSynth *s, int *acc)
{
	int i, n = 0;

	for (i = 0; i < DLS_VOICES; i++) {
		struct DlsVoice *v = &s->v[i];

		if (!v->on)
			continue;
		if (!Envelope(v)) {
			v->on = 0;
			continue;
		}
		Gains(s, v);
		if (v->stage == ST_RELEASE && v->cb >= KILL_CB) {
			v->on = 0;
			continue;
		}
		n++;
		if (v->stage != ST_DELAY && !Mix(v, acc))
			v->on = 0;
	}
	if (n > s->peak_voices)
		s->peak_voices = n;
}
