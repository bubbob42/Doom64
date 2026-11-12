/*
 * snd_paula.h -- Doom 64 for AmigaOS: sound straight to Paula, Frank
 * Wille's driver from the Amiga port of Quake (amiga/snd_paula.c).
 *
 * GNU GPL version 2 or later (see COPYING).
 */
#ifndef SND_PAULA_H
#define SND_PAULA_H

#include <exec/types.h>

/* the ring Paula loops over: one half per channel, 8-bit signed */
#define PAULA_FRAMES 16384

/* allocate a left and a right channel and start the loop; 1 if it plays,
   *rate = its real rate (the clock over the period: 22,168 Hz on PAL,
   22,096 on NTSC).
   Called by the mixer process; it waits for Paula's first interrupt. */
int Paula_Open(ULONG *rate);

/* the frame Paula plays now, 0 .. PAULA_FRAMES - 1 */
ULONG Paula_Position(void);

/* frames of 16-bit interleaved stereo into the ring at frame 'at' (a
   multiple of 4; at + frames <= PAULA_FRAMES) */
void Paula_Store(ULONG at, const WORD *mix, ULONG frames);

/* stop, give the channels back, put interrupt and filter back */
void Paula_Close(void);

#endif
