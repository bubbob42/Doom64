/*
 * snd_paula.c -- Doom 64 for AmigaOS: sound straight to Paula.
 *
 * The Paula sound driver of the Amiga port of Quake, written by Frank
 * Wille <frank@phoenix.owl.de>, with its audio interrupt
 * (amiga/snd_int68k_gas.s, modified by Matt Hey), as RadeonGL's GLQuake
 * carries it (2026-11-06: the interrupt keeps the time in integers, no FPU
 * in it on a 68060; the channel's own vector restored). Adapted to
 * GLTron's mixer process (GLTron for AmigaOS 0.2, 2026-11-12), and from
 * there to Doom 64's (amiga/i_audio_amiga.c); the way it plays is Frank Wille's:
 *
 * - audio.device allocates a left and a right channel and loops each over
 *   its half of a chip-RAM ring (CMD_WRITE, ioa_Cycles 0: forever);
 * - an interrupt on the left channel notes the time each loop starts; the
 *   play position follows from the time since then and the rate;
 * - the mixer writes ahead of that position (audio_amiga.c).
 *
 * Changed for GLTron (and kept here): the ring holds the mix, converted from 16-bit
 * stereo; the wait for the first interrupt gives up after a second (the
 * caller then plays through AHI); no channel swap option.
 *
 * GNU GPL version 2 or later, as the Quake source and its Amiga port
 * (see COPYING).
 */

#include "snd_paula.h"

void I_Printf(const char *string, ...);     /* i_system.c: the log */

#include <exec/memory.h>
#include <exec/interrupts.h>
#include <devices/audio.h>
#include <devices/timer.h>
#include <hardware/custom.h>
#include <hardware/cia.h>
#include <hardware/intbits.h>
#include <graphics/gfxbase.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/timer.h>
#include <clib/alib_protos.h>

#define NSAMPLES   (PAULA_FRAMES * 2)   /* both channels */
#define CLOCK_PAL  3546895
#define CLOCK_NTSC 3579545
#define WANT_RATE  22050

extern struct Device *TimerBase;        /* sys_amiga.c */

/* custom chip and CIA A base addresses */
static volatile struct Custom *custom = (struct Custom *) 0xdff000;
static volatile struct CIA *cia_a = (struct CIA *) 0xbfe001;

/* what the interrupt writes: the time of the loop start, seconds since
   FirstTime2, microseconds, then a count it raises */
struct AudTime {
	volatile ULONG secs;
	volatile ULONG micro;
	volatile ULONG seq;
};

/* the interrupt's is_Data (snd_int68k_gas.s reads these three in order) */
static struct {
	struct Device *TimerBase;
	int *FirstTime2;
	struct AudTime *aud_start_time;
} IntData;

extern void AudioIntCode(void);

static int FirstTime2;
static UBYTE *dmabuf;
static UWORD period;
static ULONG paula_rate;
static BYTE audio_dev = -1;
static struct MsgPort *audioport1, *audioport2;
static struct IOAudio *audio1, *audio2;
static int started1, started2;
static struct Interrupt AudioInt;
static struct Interrupt *OldInt;
static UWORD OldINTENA;
static int int_on;              /* our channel's interrupt switched on */
static UWORD aud_intflag;
static UBYTE saved_filter;
static int aud_vector = -1;

void Paula_Close(void)
{
	/* Only our channel's interrupt, and its vector back before anything
	 * is switched on again. The driver switched the whole INTENA it found
	 * at open back on and then put the vector back, also a NULL one:
	 * after AHI's paula.audio (which had run before, leaving its audio
	 * bit on) an audio interrupt then reached an empty or stale vector --
	 * switching Doom 64 from AHI to Paula and back froze the PiStorm (the
	 * user, 2026-11-14). Now: ours off, a pending one cleared, the vector
	 * restored, and the bit on again only if it was on and has a handler. */
	if (int_on) {
		cia_a->ciapra &= ~CIAF_LED;
		cia_a->ciapra |= saved_filter;
		custom->intena = aud_intflag;
		custom->intreq = aud_intflag;
	}
	if (aud_vector >= 0)
		SetIntVector(aud_vector, OldInt);
	if (int_on && (OldINTENA & aud_intflag) && OldInt != NULL)
		custom->intena = INTF_SETCLR | aud_intflag;
	int_on = 0;

	if (audio_dev == 0) {
		if (started1 && !CheckIO(&audio1->ioa_Request)) {
			AbortIO(&audio1->ioa_Request);
			WaitPort(audioport1);
			while (GetMsg(audioport1))
				;
		}
		if (started2 && !CheckIO(&audio2->ioa_Request)) {
			AbortIO(&audio2->ioa_Request);
			WaitPort(audioport2);
			while (GetMsg(audioport2))
				;
		}
		CloseDevice(&audio1->ioa_Request);
	}
	if (audio2)
		FreeMem(audio2, sizeof(struct IOAudio));
	if (audio1)
		DeleteIORequest(&audio1->ioa_Request);
	if (audioport2)
		DeleteMsgPort(audioport2);
	if (audioport1)
		DeleteMsgPort(audioport1);
	if (IntData.aud_start_time)
		FreeMem(IntData.aud_start_time, sizeof(struct AudTime));
	if (dmabuf)
		FreeMem(dmabuf, NSAMPLES);

	audio2 = NULL;
	audio1 = NULL;
	audioport2 = NULL;
	audioport1 = NULL;
	IntData.aud_start_time = NULL;
	dmabuf = NULL;
	audio_dev = -1;
	started1 = started2 = 0;
	OldINTENA = 0;
	OldInt = NULL;
	aud_vector = -1;
}

int Paula_Open(ULONG *rate)
{
	/* first try channels 0/1, then 2/3 */
	static const UBYTE channelalloc[2] = { 1 | 2, 4 | 8 };
	struct GfxBase *gfx;
	struct timeval tv;
	ULONG sysclock = CLOCK_PAL;
	int channelnr = 0, n;

	/* the clock opens on its first use (sys_amiga.c), and the sound
	 * starts before anything has asked it the time: without this Paula
	 * never opened at the start -- the PiStorm and FS-UAE went to AHI and
	 * the log blamed Paula's channels (2026-11-14) */
	if (TimerBase == NULL)
		(void) Amiga_Ticks();
	if (TimerBase == NULL) {
		I_Printf("[sound] Paula: no timer.device\n");
		return 0;
	}
	gfx = (struct GfxBase *) OpenLibrary((CONST_STRPTR) "graphics.library", 0);
	if (gfx != NULL) {
		sysclock = (gfx->DisplayFlags & REALLY_PAL) ? CLOCK_PAL : CLOCK_NTSC;
		CloseLibrary((struct Library *) gfx);
	}
	period = (UWORD) (sysclock / WANT_RATE);
	paula_rate = sysclock / period;

	/* the ring (left half, right half) and the interrupt's time */
	dmabuf = AllocMem(NSAMPLES, MEMF_CHIP | MEMF_PUBLIC | MEMF_CLEAR);
	IntData.aud_start_time = AllocMem(sizeof(struct AudTime), MEMF_CHIP | MEMF_CLEAR);
	if (dmabuf == NULL || IntData.aud_start_time == NULL) {
		Paula_Close();
		return 0;
	}

	/* audio.device: one left and one right channel, at once or not at all */
	if ((audioport1 = CreateMsgPort()) != NULL &&
	    (audioport2 = CreateMsgPort()) != NULL &&
	    (audio1 = (struct IOAudio *) CreateIORequest(audioport1, sizeof(struct IOAudio))) != NULL &&
	    (audio2 = AllocMem(sizeof(struct IOAudio), MEMF_PUBLIC | MEMF_CLEAR)) != NULL) {
		audio1->ioa_Request.io_Message.mn_Node.ln_Pri = ADALLOC_MAXPREC;
		audio1->ioa_Request.io_Command = ADCMD_ALLOCATE;
		audio1->ioa_Request.io_Flags = ADIOF_NOWAIT;
		audio1->ioa_AllocKey = 0;
		audio1->ioa_Data = (UBYTE *) channelalloc;
		audio1->ioa_Length = sizeof(channelalloc);
		audio_dev = OpenDevice((CONST_STRPTR) AUDIONAME, 0, &audio1->ioa_Request, 0);
	}
	if (audio_dev != 0) {
		I_Printf("[sound] Paula: audio.device gave no pair of channels (error %d)\n", (int) audio_dev);
		Paula_Close();
		return 0;
	}

	/* the two loops: the left channel (0 or 3) plays the first half */
	audio1->ioa_Request.io_Command = CMD_WRITE;
	audio1->ioa_Request.io_Flags = ADIOF_PERVOL;
	audio1->ioa_Data = dmabuf;
	audio1->ioa_Length = NSAMPLES >> 1;
	audio1->ioa_Period = period;
	audio1->ioa_Volume = 64;
	audio1->ioa_Cycles = 0;     /* loop forever */
	*audio2 = *audio1;
	audio2->ioa_Request.io_Message.mn_ReplyPort = audioport2;
	audio1->ioa_Request.io_Unit = (struct Unit *) ((ULONG) audio1->ioa_Request.io_Unit & 9);
	audio2->ioa_Request.io_Unit = (struct Unit *) ((ULONG) audio2->ioa_Request.io_Unit & 6);
	audio2->ioa_Data = dmabuf + (NSAMPLES >> 1);

	/* the interrupt on the left channel */
	GetSysTime(&tv);
	FirstTime2 = (int) tv.tv_secs;
	IntData.TimerBase = TimerBase;
	IntData.FirstTime2 = &FirstTime2;
	AudioInt.is_Node.ln_Type = NT_INTERRUPT;
	AudioInt.is_Node.ln_Pri = 0;
	AudioInt.is_Node.ln_Name = (char *) "Doom64 Paula";
	AudioInt.is_Data = &IntData;
	AudioInt.is_Code = (void (*)(void)) AudioIntCode;

	switch ((ULONG) audio1->ioa_Request.io_Unit) {
	case 1: channelnr = 0; break;
	case 2: channelnr = 1; break;
	case 4: channelnr = 2; break;
	case 8: channelnr = 3; break;
	}

	BeginIO(&audio1->ioa_Request);
	started1 = 1;
	BeginIO(&audio2->ioa_Request);
	started2 = 1;

	aud_vector = channelnr + 7;     /* INTB_AUD0 + the channel */
	OldInt = SetIntVector(aud_vector, &AudioInt);
	OldINTENA = custom->intenar;
	IntData.aud_start_time->seq = 0;
	aud_intflag = INTF_AUD0 << channelnr;
	/* only our channel's (the old code set the whole INTENA it found
	 * again: see Paula_Close) */
	custom->intena = INTF_SETCLR | INTF_INTEN | aud_intflag;
	int_on = 1;

	/* the first loop start (Frank Wille's driver waits without a limit) */
	for (n = 0; n < 50 && IntData.aud_start_time->seq == 0; n++)
		Delay(1);
	if (IntData.aud_start_time->seq == 0) {
		I_Printf("[sound] Paula: no interrupt from channel %d in 1 s (INTENA was $%04x)\n",
			 channelnr, (unsigned) OldINTENA);
		Paula_Close();
		return 0;
	}

	saved_filter = cia_a->ciapra & CIAF_LED;
	cia_a->ciapra |= CIAF_LED;      /* low-pass filter off while playing */
	*rate = paula_rate;
	return 1;
}

ULONG Paula_Position(void)
{
	struct timeval now;
	ULONG seq, secs, micro;
	LONG us;

	do {
		seq = IntData.aud_start_time->seq;
		secs = IntData.aud_start_time->secs;
		micro = IntData.aud_start_time->micro;
	} while (IntData.aud_start_time->seq != seq);
	GetSysTime(&now);
	us = ((LONG) now.tv_secs - FirstTime2 - (LONG) secs) * 1000000L +
		(LONG) now.tv_micro - (LONG) micro;
	if (us < 0)
		us = 0;
	if (us > 10000000L)             /* no loop start for 10 s: keep it small */
		us = 10000000L;
	/* frames since the loop start: in 100 us steps, no 32-bit overflow */
	return ((ULONG) (us / 100) * paula_rate / 10000) % PAULA_FRAMES;
}

void Paula_Store(ULONG at, const WORD *mix, ULONG frames)
{
	ULONG *l = (ULONG *) (dmabuf + at);
	ULONG *r = (ULONG *) (dmabuf + PAULA_FRAMES + at);
	ULONG i;

	/* the high bytes, four to a longword: chip RAM takes longwords best */
	for (i = 0; i < frames; i += 4, mix += 8) {
		*l++ = ((ULONG) (UBYTE) (mix[0] >> 8) << 24) | ((ULONG) (UBYTE) (mix[2] >> 8) << 16) |
			((ULONG) (UBYTE) (mix[4] >> 8) << 8) | (UBYTE) (mix[6] >> 8);
		*r++ = ((ULONG) (UBYTE) (mix[1] >> 8) << 24) | ((ULONG) (UBYTE) (mix[3] >> 8) << 16) |
			((ULONG) (UBYTE) (mix[5] >> 8) << 8) | (UBYTE) (mix[7] >> 8);
	}
}
