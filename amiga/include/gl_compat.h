/*
 * gl_compat.h -- Doom 64 for AmigaOS: GL calls and names Doom 64 EX+ uses
 * that the minigl.library 29.1 SDK lacks.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#ifndef DOOM64_AMIGA_GL_COMPAT_H
#define DOOM64_AMIGA_GL_COMPAT_H

/* glRectf / glRecti: a quad in the current colour (gl_draw.c's fills) */
static __inline__ void Amiga_glRectf(GLfloat x1, GLfloat y1, GLfloat x2, GLfloat y2)
{
	glBegin(GL_QUADS);
	glVertex2f(x1, y1);
	glVertex2f(x2, y1);
	glVertex2f(x2, y2);
	glVertex2f(x1, y2);
	glEnd();
}
#define glRectf(x1, y1, x2, y2) Amiga_glRectf((GLfloat)(x1), (GLfloat)(y1), (GLfloat)(x2), (GLfloat)(y2))
#define glRecti(x1, y1, x2, y2) Amiga_glRectf((GLfloat)(x1), (GLfloat)(y1), (GLfloat)(x2), (GLfloat)(y2))


/* Names the 29.1 SDK does not define. Upstream uses the combiner ones only
 * with ARB/EXT_texture_env_combine in the extension string, which no
 * minigl.library names today (gl_main.c then sets r_texturecombiner 0);
 * anisotropy only with EXT_texture_filter_anisotropic. Standard values. */
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE                  0x812F
#endif
#ifndef GL_MIRRORED_REPEAT
#define GL_MIRRORED_REPEAT                0x8370
#endif
#ifndef GL_COMBINE
#define GL_COMBINE                        0x8570
#endif
#ifndef GL_COMBINE_ARB
#define GL_COMBINE_ARB                    0x8570
#endif
#ifndef GL_COMBINE_RGB
#define GL_COMBINE_RGB                    0x8571
#endif
#ifndef GL_COMBINE_ALPHA
#define GL_COMBINE_ALPHA                  0x8572
#endif
#ifndef GL_RGB_SCALE
#define GL_RGB_SCALE                      0x8573
#endif
#ifndef GL_ADD_SIGNED
#define GL_ADD_SIGNED                     0x8574
#endif
#ifndef GL_INTERPOLATE
#define GL_INTERPOLATE                    0x8575
#endif
#ifndef GL_CONSTANT
#define GL_CONSTANT                       0x8576
#endif
#ifndef GL_PRIMARY_COLOR
#define GL_PRIMARY_COLOR                  0x8577
#endif
#ifndef GL_PREVIOUS
#define GL_PREVIOUS                       0x8578
#endif
#ifndef GL_SOURCE0_RGB
#define GL_SOURCE0_RGB                    0x8580
#define GL_SOURCE1_RGB                    0x8581
#define GL_SOURCE2_RGB                    0x8582
#define GL_SOURCE0_ALPHA                  0x8588
#define GL_SOURCE1_ALPHA                  0x8589
#define GL_SOURCE2_ALPHA                  0x858A
#define GL_OPERAND0_RGB                   0x8590
#define GL_OPERAND1_RGB                   0x8591
#define GL_OPERAND2_RGB                   0x8592
#define GL_OPERAND0_ALPHA                 0x8598
#define GL_OPERAND1_ALPHA                 0x8599
#define GL_OPERAND2_ALPHA                 0x859A
#endif
#ifndef GL_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_TEXTURE_MAX_ANISOTROPY_EXT     0x84FE
#define GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT 0x84FF
#endif

#endif /* DOOM64_AMIGA_GL_COMPAT_H */
