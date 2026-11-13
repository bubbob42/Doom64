// Emacs style mode select   -*- C -*-
//-----------------------------------------------------------------------------
//
// Copyright(C) 1993-1997 Id Software, Inc.
// Copyright(C) 2007-2012 Samuel Villarreal
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program; if not, write to the Free Software
// Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA
// 02111-1307, USA.
//
//-----------------------------------------------------------------------------

#ifndef __M_FIXED__
#define __M_FIXED__

#include "d_keywds.h"

#ifdef __GNUG__
#pragma interface
#endif

//
// Fixed point, 32bit as 16.16.
//
#define FRACBITS        16
#define FRACUNIT        (1<<FRACBITS)

#define INT2F(x)        ((x)<<FRACBITS)
#define F2INT(x)        ((x)>>FRACBITS)
#define FLOATTOFIXED(x) ((fixed_t)((x)*FRACUNIT))
#define F2D3D(x)         (((float)(x))/FRACUNIT)

typedef int fixed_t;

fixed_t FixedMul(fixed_t a, fixed_t b);
fixed_t FixedDiv(fixed_t a, fixed_t b);
fixed_t FixedDiv2(fixed_t a, fixed_t b);
fixed_t FixedDot(fixed_t a1, fixed_t b1, fixed_t c1, fixed_t a2, fixed_t b2, fixed_t c2);

#if defined(DOOM64_AMIGA) && !defined(AMIGA_FIXEDMUL_CALL)
/* FixedMul inlined everywhere instead of a call (the 68060 has no 64-bit
 * product: Amiga_FixedMul is four 16x16 multiplies, and gcc passes a call's
 * arguments on the stack). MEASURED on the A4000D 2026-11-13, -tour, two
 * binaries ABBA: 49.3/49.1 fps against 48.8/48.9 (+0.7%), 21 KB more code.
 * The call again: gmake -B DEFS="-DDOOM64_AMIGA -DNDEBUG -DAMIGA_FIXEDMUL_CALL". */
#include "fixed_amiga.h"
#define FixedMul(a, b) Amiga_FixedMul((a), (b))
#endif

#endif
