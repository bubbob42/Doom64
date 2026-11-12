/*
 * SDL_endian.h -- Doom 64 for AmigaOS: byte order for i_swap.h.
 *
 * The 68k is big-endian: WAD directories, map lumps, WAV headers and the
 * like are little-endian on disk and get swapped; big-endian data (PNG
 * chunks, MIDI) passes through.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#ifndef DOOM64_AMIGA_SDL_ENDIAN_H
#define DOOM64_AMIGA_SDL_ENDIAN_H

#include "SDL.h"

#define SDL_LIL_ENDIAN 1234
#define SDL_BIG_ENDIAN 4321
#define SDL_BYTEORDER  SDL_BIG_ENDIAN

static inline Uint16 Amiga_Swap16(Uint16 x)
{
	return (Uint16) ((x << 8) | (x >> 8));
}

static inline Uint32 Amiga_Swap32(Uint32 x)
{
	return (x << 24) | ((x << 8) & 0x00ff0000u) | ((x >> 8) & 0x0000ff00u) | (x >> 24);
}

#define SDL_Swap16LE(x) Amiga_Swap16((Uint16) (x))
#define SDL_Swap32LE(x) Amiga_Swap32((Uint32) (x))
#define SDL_Swap16BE(x) ((Uint16) (x))
#define SDL_Swap32BE(x) ((Uint32) (x))

#endif /* DOOM64_AMIGA_SDL_ENDIAN_H */
