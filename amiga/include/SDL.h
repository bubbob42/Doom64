/*
 * SDL.h -- Doom 64 for AmigaOS: the little of SDL3 the kept engine files
 * use, on AmigaOS.
 *
 * The SDL-heavy files (i_video.c, i_sdlinput.c, i_xinput.c) are replaced
 * by amiga/; this header serves the rest:
 *   - fixed-size types (Uint8 ... Uint64)
 *   - SDL_GetTicks (timer.device milliseconds), SDL_Delay
 *   - SDL_GetBasePath / SDL_GetPrefPath = "PROGDIR:" (i_system.c)
 *   - SDL_GL_GetProcAddress for gl_main.c's extension loader
 *     (amiga/gl_proc_amiga.c: minigl.library's own entry points)
 *   - SDL_Event / SDL_PollEvent for d_net.c's wait loop (no events here;
 *     the loop also checks I_ShutdownWait-style keys through its own path)
 *   - SDL_Window / SDL_Surface as opaque names (i_video.h externs)
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#ifndef DOOM64_AMIGA_SDL_H
#define DOOM64_AMIGA_SDL_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

typedef uint8_t  Uint8;
typedef uint16_t Uint16;
typedef uint32_t Uint32;
typedef uint64_t Uint64;
typedef int8_t   Sint8;
typedef int16_t  Sint16;
typedef int32_t  Sint32;
typedef int64_t  Sint64;

typedef struct SDL_Window SDL_Window;
typedef struct SDL_Surface SDL_Surface;
typedef void *SDL_GLContext;

#define SDL_GetTicks()            ((Uint64) Amiga_Ticks())
#define SDL_Delay(ms)             Amiga_Delay(ms)
#define SDL_GetBasePath()         "PROGDIR:"
#define SDL_GetPrefPath(org, app) "PROGDIR:"

void *SDL_GL_GetProcAddress(const char *proc);

/* d_net.c's network wait polls SDL for Escape; there are no SDL events */
#define SDL_EVENT_QUIT     0x100
#define SDL_EVENT_KEY_DOWN 0x300
#define SDL_EVENT_KEY_UP   0x301
#define SDLK_ESCAPE        27

typedef struct {
	Uint32 key;
	int repeat;
} SDL_KeyboardEvent;

typedef union {
	Uint32 type;
	SDL_KeyboardEvent key;
} SDL_Event;

#define SDL_PollEvent(e) (0)

#endif /* DOOM64_AMIGA_SDL_H */
