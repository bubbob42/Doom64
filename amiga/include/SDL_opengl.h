/*
 * SDL_opengl.h -- Doom 64 for AmigaOS: GL comes from minigl.library.
 *
 * Every gl* call goes through minigl.library's ABI-5 dispatch table
 * (MiniGL 29.1 client SDK), so one binary runs on any minigl.library:
 * RadeonGL on a Radeon 9200/R200, PiStorm3D on a PiStorm's VideoCore.
 * gl_compat.h adds the GL 1.x calls and names the 29.1 SDK lacks.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#ifndef DOOM64_AMIGA_SDL_OPENGL_H
#define DOOM64_AMIGA_SDL_OPENGL_H

#include <proto/minigl.h>
#include "glext_amiga.h"
#include "gl_compat.h"

#endif /* DOOM64_AMIGA_SDL_OPENGL_H */
