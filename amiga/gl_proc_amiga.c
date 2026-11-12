/*
 * gl_proc_amiga.c -- Doom 64 for AmigaOS: SDL_GL_GetProcAddress for
 * gl_main.c's extension loader (GL_RegisterProc).
 *
 * MiniGL's entry points are inline wrappers over the dispatch table; their
 * addresses here are this file's copies, with the GL signatures dgl.h
 * expects. Everything MiniGL lacks answers NULL (upstream then logs a
 * warning and never calls it: those extensions are absent from the
 * extension string too).
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include "amiga_port.h"
#include "SDL.h"
#include "SDL_opengl.h"

#include <string.h>

static void ActiveTexture(GLenum unit) { glActiveTextureARB(unit); }
static void ClientActiveTexture(GLenum unit) { glClientActiveTextureARB(unit); }
static void MultiTexCoord2f(GLenum unit, GLfloat s, GLfloat t) { glMultiTexCoord2fARB(unit, s, t); }
static void MultiTexCoord2fv(GLenum unit, const GLfloat *v) { glMultiTexCoord2fvARB(unit, (GLfloat *) v); }
static void LockArrays(GLint first, GLsizei count) { glLockArrays(first, count); }
static void UnlockArrays(void) { glUnlockArrays(); }

struct Proc {
	const char *name;
	void *proc;
};

static const struct Proc procs[] = {
	{ "glActiveTextureARB", (void *) ActiveTexture },
	{ "glClientActiveTextureARB", (void *) ClientActiveTexture },
	{ "glMultiTexCoord2fARB", (void *) MultiTexCoord2f },
	{ "glMultiTexCoord2fvARB", (void *) MultiTexCoord2fv },
	{ "glLockArraysEXT", (void *) LockArrays },
	{ "glUnlockArraysEXT", (void *) UnlockArrays },
	{ NULL, NULL }
};

void *SDL_GL_GetProcAddress(const char *proc)
{
	const struct Proc *p;

	for (p = procs; p->name != NULL; p++)
		if (strcmp(p->name, proc) == 0)
			return p->proc;
	return NULL;
}
