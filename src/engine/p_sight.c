// Emacs style mode select   -*- C -*-
//-----------------------------------------------------------------------------
//
// Copyright(C) 1993-1997 Id Software, Inc.
// Copyright(C) 1997 Midway Home Entertainment, Inc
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
//
// DESCRIPTION:
//    LineOfSight/Visibility checks, uses REJECT Lookup Table.
//
//-----------------------------------------------------------------------------

#include "doomdef.h"
#include "m_fixed.h"
#include "i_system.h"
#include "p_local.h"
#include "doomstat.h"
#ifdef DOOM64_AMIGA
#include "z_zone.h"
#endif

//
// P_CheckSight
//
fixed_t     sightzstart;        // eye z of looker
fixed_t     topslope;
fixed_t     bottomslope;        // slopes to top and bottom of target

divline_t   strace;             // from t1 to t2
fixed_t     t2x;
fixed_t     t2y;

int         sightcounts[2];

//
// P_DivlineSide
// Returns side 0 (front), 1 (back), or 2 (on).
//

int P_DivlineSide(fixed_t x, fixed_t y, divline_t* node) {
	fixed_t    dx;
	fixed_t    dy;
	fixed_t    left;
	fixed_t    right;

	if (!node->dx) {
		if (x == node->x) {
			return 2;
		}

		if (x <= node->x) {
			return node->dy > 0;
		}

		return node->dy < 0;
	}

	if (!node->dy) {
		if (x == node->y) {
			return 2;
		}

		if (y <= node->y) {
			return node->dx < 0;
		}

		return node->dx > 0;
	}

	dx = (x - node->x);
	dy = (y - node->y);

	left = F2INT(node->dy) * F2INT(dx);
	right = F2INT(dy) * F2INT(node->dx);

	if (right < left) {
		return 0;    // front side
	}

	if (left == right) {
		return 2;
	}

	return 1;        // back side
}

//
// P_InterceptVector2
// Returns the fractional intercept point
// along the first divline.
// This is only called by the addthings and addlines traversers.
//

fixed_t P_InterceptVector2(divline_t* v2, divline_t* v1) {
	fixed_t    frac;
	fixed_t    num;
	fixed_t    den;

	den = FixedMul(v1->dy >> 8, v2->dx) - FixedMul(v1->dx >> 8, v2->dy);

	if (den == 0) {
		return 0;
	}

	num = FixedMul((v1->x - v2->x) >> 8, v1->dy) +
		FixedMul((v2->y - v1->y) >> 8, v1->dx);

	frac = FixedDiv(num, den);

	return frac;
}

//
// P_CrossSubsector
// Returns true if strace crosses the given subsector successfully.
//

boolean P_CrossSubsector(int num) {
	seg_t* seg;
	line_t* line;
	int             s1;
	int             s2;
	int             count;
	subsector_t* sub;
	sector_t* front;
	sector_t* back;
	fixed_t         opentop;
	fixed_t         openbottom;
	divline_t       divl;
	vertex_t* v1;
	vertex_t* v2;
	fixed_t         frac;
	fixed_t         slope;

#ifdef RANGECHECK
	if (num >= numsubsectors)
		I_Error("P_CrossSubsector: ss %i with numss = %i",
			num,
			numsubsectors);
#endif

	sub = &subsectors[num];

	// check lines
	count = sub->numlines;
	seg = &segs[sub->firstline];

	for (; count; seg++, count--) {
		line = seg->linedef;
		if (!line) { //miniseg!
			continue;
		}

		// allready checked other side?
		if (line->validcount == validcount) {
			continue;
		}

		line->validcount = validcount;

		v1 = line->v1;
		v2 = line->v2;
		s1 = P_DivlineSide(v1->x, v1->y, &strace);
		s2 = P_DivlineSide(v2->x, v2->y, &strace);

		// line isn't crossed?
		if (s1 == s2) {
			continue;
		}

		divl.x = v1->x;
		divl.y = v1->y;
		divl.dx = v2->x - v1->x;
		divl.dy = v2->y - v1->y;
		s1 = P_DivlineSide(strace.x, strace.y, &divl);
		s2 = P_DivlineSide(t2x, t2y, &divl);

		// line isn't crossed?
		if (s1 == s2) {
			continue;
		}

		// stop because it is not two sided anyway
		// might do this after updating validcount?
		if (!(line->flags & ML_TWOSIDED)) {
			return false;
		}

		// crosses a two sided line
		front = seg->frontsector;
		back = seg->backsector;

		// no wall to block sight with?
		if (front->floorheight == back->floorheight
			&& front->ceilingheight == back->ceilingheight) {
			continue;
		}

		// possible occluder
		// because of ceiling height differences
		if (front->ceilingheight < back->ceilingheight) {
			opentop = front->ceilingheight;
		}
		else {
			opentop = back->ceilingheight;
		}

		// because of ceiling height differences
		if (front->floorheight > back->floorheight) {
			openbottom = front->floorheight;
		}
		else {
			openbottom = back->floorheight;
		}

		// quick test for totally closed doors
		if (openbottom >= opentop) {
			return false;    // stop
		}

		frac = P_InterceptVector2(&strace, &divl);

		if (front->floorheight != back->floorheight) {
			slope = FixedDiv(openbottom - sightzstart, frac);
			if (slope > bottomslope) {
				bottomslope = slope;
			}
		}

		if (front->ceilingheight != back->ceilingheight) {
			slope = FixedDiv(opentop - sightzstart, frac);
			if (slope < topslope) {
				topslope = slope;
			}
		}

		if (topslope <= bottomslope) {
			return false;    // stop
		}
	}

	// passed the subsector ok
	return true;
}

//
// P_CrossBSPNode
// Returns true if strace crosses the given node successfully.
//

boolean P_CrossBSPNode(int bspnum) {
	node_t* bsp;
	int     side;

	if (bspnum & NF_SUBSECTOR) {
		if (bspnum == -1) {
			return P_CrossSubsector(0);
		}
		else {
			return P_CrossSubsector(bspnum & (~NF_SUBSECTOR));
		}
	}

	bsp = &nodes[bspnum];

	// decide which side the start point is on
	side = P_DivlineSide(strace.x, strace.y, (divline_t*)bsp);
	if (side == 2) {
		side = 0;    // an "on" should cross both sides
	}

	// cross the starting side
	if (!P_CrossBSPNode(bsp->children[side])) {
		return false;
	}

	// the partition plane is crossed here
	if (side == P_DivlineSide(t2x, t2y, (divline_t*)bsp)) {
		// the line doesn't touch the other side
		return true;
	}

	// cross the ending side
	return P_CrossBSPNode(bsp->children[side ^ 1]);
}

#ifdef DOOM64_AMIGA
//
// The sight check with P_DivlineSide inlined: the same code, generated from
// upstream's functions above. Its calls were a large part of the ~9% the
// sight checks took on the A4000D (PC profile, 2026-11-12); the results are
// identical. Doom64Tune=S: upstream's path (A/B in one binary).
//

static inline __attribute__((always_inline)) int Amiga_DivlineSide(fixed_t x, fixed_t y, divline_t* node) {
	fixed_t    dx;
	fixed_t    dy;
	fixed_t    left;
	fixed_t    right;

	if (!node->dx) {
		if (x == node->x) {
			return 2;
		}

		if (x <= node->x) {
			return node->dy > 0;
		}

		return node->dy < 0;
	}

	if (!node->dy) {
		if (x == node->y) {
			return 2;
		}

		if (y <= node->y) {
			return node->dx < 0;
		}

		return node->dx > 0;
	}

	dx = (x - node->x);
	dy = (y - node->y);

	left = F2INT(node->dy) * F2INT(dx);
	right = F2INT(dy) * F2INT(node->dx);

	if (right < left) {
		return 0;    // front side
	}

	if (left == right) {
		return 2;
	}

	return 1;        // back side
}

//
// P_CrossSubsector
// Returns true if strace crosses the given subsector successfully.
//

static boolean Amiga_CrossSubsector(int num) {
	seg_t* seg;
	line_t* line;
	int             s1;
	int             s2;
	int             count;
	subsector_t* sub;
	sector_t* front;
	sector_t* back;
	fixed_t         opentop;
	fixed_t         openbottom;
	divline_t       divl;
	vertex_t* v1;
	vertex_t* v2;
	fixed_t         frac;
	fixed_t         slope;

#ifdef RANGECHECK
	if (num >= numsubsectors)
		I_Error("P_CrossSubsector: ss %i with numss = %i",
			num,
			numsubsectors);
#endif

	sub = &subsectors[num];

	// check lines
	count = sub->numlines;
	seg = &segs[sub->firstline];

	for (; count; seg++, count--) {
		line = seg->linedef;
		if (!line) { //miniseg!
			continue;
		}

		// allready checked other side?
		if (line->validcount == validcount) {
			continue;
		}

		line->validcount = validcount;

		v1 = line->v1;
		v2 = line->v2;
		s1 = Amiga_DivlineSide(v1->x, v1->y, &strace);
		s2 = Amiga_DivlineSide(v2->x, v2->y, &strace);

		// line isn't crossed?
		if (s1 == s2) {
			continue;
		}

		divl.x = v1->x;
		divl.y = v1->y;
		divl.dx = v2->x - v1->x;
		divl.dy = v2->y - v1->y;
		s1 = Amiga_DivlineSide(strace.x, strace.y, &divl);
		s2 = Amiga_DivlineSide(t2x, t2y, &divl);

		// line isn't crossed?
		if (s1 == s2) {
			continue;
		}

		// stop because it is not two sided anyway
		// might do this after updating validcount?
		if (!(line->flags & ML_TWOSIDED)) {
			return false;
		}

		// crosses a two sided line
		front = seg->frontsector;
		back = seg->backsector;

		// no wall to block sight with?
		if (front->floorheight == back->floorheight
			&& front->ceilingheight == back->ceilingheight) {
			continue;
		}

		// possible occluder
		// because of ceiling height differences
		if (front->ceilingheight < back->ceilingheight) {
			opentop = front->ceilingheight;
		}
		else {
			opentop = back->ceilingheight;
		}

		// because of ceiling height differences
		if (front->floorheight > back->floorheight) {
			openbottom = front->floorheight;
		}
		else {
			openbottom = back->floorheight;
		}

		// quick test for totally closed doors
		if (openbottom >= opentop) {
			return false;    // stop
		}

		frac = P_InterceptVector2(&strace, &divl);

		if (front->floorheight != back->floorheight) {
			slope = FixedDiv(openbottom - sightzstart, frac);
			if (slope > bottomslope) {
				bottomslope = slope;
			}
		}

		if (front->ceilingheight != back->ceilingheight) {
			slope = FixedDiv(opentop - sightzstart, frac);
			if (slope < topslope) {
				topslope = slope;
			}
		}

		if (topslope <= bottomslope) {
			return false;    // stop
		}
	}

	// passed the subsector ok
	return true;
}

//
// P_CrossBSPNode
// Returns true if strace crosses the given node successfully.
//

static boolean Amiga_CrossBSPNode(int bspnum) {
	node_t* bsp;
	int     side;

	if (bspnum & NF_SUBSECTOR) {
		if (bspnum == -1) {
			return Amiga_CrossSubsector(0);
		}
		else {
			return Amiga_CrossSubsector(bspnum & (~NF_SUBSECTOR));
		}
	}

	bsp = &nodes[bspnum];

	// decide which side the start point is on
	side = Amiga_DivlineSide(strace.x, strace.y, (divline_t*)bsp);
	if (side == 2) {
		side = 0;    // an "on" should cross both sides
	}

	// cross the starting side
	if (!Amiga_CrossBSPNode(bsp->children[side])) {
		return false;
	}

	// the partition plane is crossed here
	if (side == Amiga_DivlineSide(t2x, t2y, (divline_t*)bsp)) {
		// the line doesn't touch the other side
		return true;
	}

	// cross the ending side
	return Amiga_CrossBSPNode(bsp->children[side ^ 1]);
}

//
// The same walk without the recursion, and with the trace in registers
// (2026-11-13; the tour profile on the A4000D: Amiga_CrossSubsector 6.2%,
// Amiga_CrossBSPNode 4.2% of the running samples).
//
// Amiga_SideOf is Amiga_DivlineSide on values instead of a divline in
// memory: the trace's fields are then loop invariants the compiler keeps in
// registers (through divline_t pointers every store, line->validcount
// included, made it load them again). Upstream's quirk stays: with dy 0 it
// compares x against the line's y.
//
// Amiga_CrossBSPTree visits the subsectors in the recursion's order: down
// the start point's side first; the other side, when the end point is not
// on the start point's side, waits on a stack and comes after the subtree
// (last pushed, first visited, as the recursion returns). A stack that is
// full hands the subtree to the recursive version, which keeps the order.
// Doom64Tune=K runs upstream's and this walk on every check and counts
// the checks where the result or the final slopes differ (printed at
// -quitafter).
//

static inline __attribute__((always_inline)) int Amiga_SideOf(fixed_t x, fixed_t y, fixed_t nx, fixed_t ny,
	fixed_t ndx, fixed_t ndy) {
	fixed_t    left;
	fixed_t    right;

	if (!ndx) {
		if (x == nx) {
			return 2;
		}

		if (x <= nx) {
			return ndy > 0;
		}

		return ndy < 0;
	}

	if (!ndy) {
		if (x == ny) {
			return 2;
		}

		if (y <= ny) {
			return ndx < 0;
		}

		return ndx > 0;
	}

	left = F2INT(ndy) * F2INT(x - nx);
	right = F2INT(y - ny) * F2INT(ndx);

	if (right < left) {
		return 0;    // front side
	}

	if (left == right) {
		return 2;
	}

	return 1;        // back side
}

static boolean Amiga_CrossSubsectorV(int num, fixed_t sx, fixed_t sy, fixed_t sdx, fixed_t sdy,
	fixed_t ex, fixed_t ey) {
	seg_t* seg;
	line_t* line;
	int             s1;
	int             s2;
	int             count;
	int             vc;
	subsector_t* sub;
	sector_t* front;
	sector_t* back;
	fixed_t         opentop;
	fixed_t         openbottom;
	fixed_t         v1x;
	fixed_t         v1y;
	fixed_t         ldx;
	fixed_t         ldy;
	divline_t       divl;
	fixed_t         frac;
	fixed_t         slope;

	sub = &subsectors[num];
	vc = validcount;

	// check lines
	count = sub->numlines;
	seg = &segs[sub->firstline];

	for (; count; seg++, count--) {
		line = seg->linedef;
		if (!line) { //miniseg!
			continue;
		}

		// allready checked other side?
		if (line->validcount == vc) {
			continue;
		}

		line->validcount = vc;

		v1x = line->v1->x;
		v1y = line->v1->y;
		s1 = Amiga_SideOf(v1x, v1y, sx, sy, sdx, sdy);
		s2 = Amiga_SideOf(line->v2->x, line->v2->y, sx, sy, sdx, sdy);

		// line isn't crossed?
		if (s1 == s2) {
			continue;
		}

		ldx = line->v2->x - v1x;
		ldy = line->v2->y - v1y;
		s1 = Amiga_SideOf(sx, sy, v1x, v1y, ldx, ldy);
		s2 = Amiga_SideOf(ex, ey, v1x, v1y, ldx, ldy);

		// line isn't crossed?
		if (s1 == s2) {
			continue;
		}

		// stop because it is not two sided anyway
		if (!(line->flags & ML_TWOSIDED)) {
			return false;
		}

		// crosses a two sided line
		front = seg->frontsector;
		back = seg->backsector;

		// no wall to block sight with?
		if (front->floorheight == back->floorheight
			&& front->ceilingheight == back->ceilingheight) {
			continue;
		}

		// possible occluder
		// because of ceiling height differences
		if (front->ceilingheight < back->ceilingheight) {
			opentop = front->ceilingheight;
		}
		else {
			opentop = back->ceilingheight;
		}

		// because of ceiling height differences
		if (front->floorheight > back->floorheight) {
			openbottom = front->floorheight;
		}
		else {
			openbottom = back->floorheight;
		}

		// quick test for totally closed doors
		if (openbottom >= opentop) {
			return false;    // stop
		}

		divl.x = v1x;
		divl.y = v1y;
		divl.dx = ldx;
		divl.dy = ldy;
		frac = P_InterceptVector2(&strace, &divl);

		if (front->floorheight != back->floorheight) {
			slope = FixedDiv(openbottom - sightzstart, frac);
			if (slope > bottomslope) {
				bottomslope = slope;
			}
		}

		if (front->ceilingheight != back->ceilingheight) {
			slope = FixedDiv(opentop - sightzstart, frac);
			if (slope < topslope) {
				topslope = slope;
			}
		}

		if (topslope <= bottomslope) {
			return false;    // stop
		}
	}

	// passed the subsector ok
	return true;
}

#define AMIGA_SIGHT_STACK 256

static boolean Amiga_CrossBSPTree(void) {
	unsigned short stack[AMIGA_SIGHT_STACK];
	int sp = 0;
	int bspnum = numnodes - 1;
	const fixed_t sx = strace.x;
	const fixed_t sy = strace.y;
	const fixed_t sdx = strace.dx;
	const fixed_t sdy = strace.dy;
	const fixed_t ex = t2x;
	const fixed_t ey = t2y;

	for (;;) {
		while (!(bspnum & NF_SUBSECTOR)) {
			node_t* bsp = &nodes[bspnum];
			int side;

			// decide which side the start point is on
			side = Amiga_SideOf(sx, sy, bsp->x, bsp->y, bsp->dx, bsp->dy);
			if (side == 2) {
				side = 0;    // an "on" should cross both sides
			}

			if (side == Amiga_SideOf(ex, ey, bsp->x, bsp->y, bsp->dx, bsp->dy)) {
				// the line doesn't touch the other side
				bspnum = bsp->children[side];
				continue;
			}

			if (sp < AMIGA_SIGHT_STACK) {
				stack[sp++] = bsp->children[side ^ 1];
				bspnum = bsp->children[side];
				continue;
			}

			// a deeper tree than the stack: this subtree recursively
			if (!Amiga_CrossBSPNode(bsp->children[side])) {
				return false;
			}
			bspnum = bsp->children[side ^ 1];
		}

		if (!Amiga_CrossSubsectorV(bspnum == -1 ? 0 : (bspnum & (~NF_SUBSECTOR)), sx, sy, sdx, sdy, ex, ey)) {
			return false;
		}
		if (sp == 0) {
			return true;
		}
		bspnum = stack[--sp];
	}
}

//
// The walk on compact copies (2026-11-13). The A4000D's tour profile put
// most of Amiga_CrossBSPTree's samples (8.1% of the running time) right
// after loads that miss the 060's data cache: per seg the seg (36 bytes),
// the line twice (v1/v2 at offset 0, validcount at 56 of 68 bytes) and both
// vertices; per node x/y/dx/dy and the children 48 bytes apart. At level
// setup (Amiga_SightSetup, after P_GroupLines) every seg gets its line and
// that line's vertices in 20 bytes, in seg order, so a subsector's segs are
// read in sequence; every node gets 16 bytes on a 16-byte boundary (one
// cache line). Only the line's validcount (read and written as upstream
// does) and, for a crossed two-sided line, the seg's sectors are read from
// the level's own structures. Vertices, lines' vertex pointers, segs'
// lines and the nodes are written only while a level loads, so the copies
// hold the same values. Node partitions are whole map units (INT2F of the
// lump's shorts, P_LoadNodes), so dx/dy fit shorts and F2INT of them is the
// short itself: Amiga_SideOfNode is Amiga_SideOf on those. A level whose
// nodes do not fit (none do not) or a failed allocation keeps the walk on
// the full structures, as does Doom64Tune=R (A/B in one binary).
//

typedef struct {
	line_t* line;        /* NULL: a miniseg */
	fixed_t v1x;         /* the LINE's vertices (not the seg's) */
	fixed_t v1y;
	fixed_t v2x;
	fixed_t v2y;
} amiga_sseg_t;

typedef struct {
	fixed_t x;
	fixed_t y;
	short   dx;          /* the partition in whole map units */
	short   dy;
	unsigned short children[2];
} amiga_snode_t;

static amiga_sseg_t* amiga_ssegs;
static amiga_snode_t* amiga_snodes;
static boolean amiga_sight_compact;

void Amiga_SightReset(void);

void Amiga_SightSetup(void) {
	int i;
	byte* mem;
	unsigned long a;
	const node_t* no;
	amiga_snode_t* sn;
	const seg_t* sg;
	amiga_sseg_t* ss;

	Amiga_SightReset();
	amiga_sight_compact = false;
	amiga_ssegs = NULL;
	amiga_snodes = NULL;

	if (Amiga_Tune('R') || numnodes <= 0) {
		return;
	}

	for (i = 0, no = nodes; i < numnodes; i++, no++) {
		if (INT2F(F2INT(no->dx)) != no->dx || INT2F(F2INT(no->dy)) != no->dy
			|| F2INT(no->dx) < -32768 || F2INT(no->dx) > 32767
			|| F2INT(no->dy) < -32768 || F2INT(no->dy) > 32767) {
			I_Printf("[sight] node %d is not in whole units: the full structures\n", i);
			return;
		}
	}

	/* freed with the level (PU_LEVEL) */
	mem = (byte*)Z_Malloc(numnodes * sizeof(amiga_snode_t) + 16
		+ numsegs * sizeof(amiga_sseg_t), PU_LEVEL, NULL);
	if (!mem) {
		return;
	}
	a = ((unsigned long)mem + 15) & ~15UL;
	amiga_snodes = (amiga_snode_t*)a;
	amiga_ssegs = (amiga_sseg_t*)(amiga_snodes + numnodes);

	for (i = 0, no = nodes, sn = amiga_snodes; i < numnodes; i++, no++, sn++) {
		sn->x = no->x;
		sn->y = no->y;
		sn->dx = (short)F2INT(no->dx);
		sn->dy = (short)F2INT(no->dy);
		sn->children[0] = no->children[0];
		sn->children[1] = no->children[1];
	}

	for (i = 0, sg = segs, ss = amiga_ssegs; i < numsegs; i++, sg++, ss++) {
		ss->line = sg->linedef;
		if (sg->linedef) {
			ss->v1x = sg->linedef->v1->x;
			ss->v1y = sg->linedef->v1->y;
			ss->v2x = sg->linedef->v2->x;
			ss->v2y = sg->linedef->v2->y;
		}
		else {
			ss->v1x = ss->v1y = ss->v2x = ss->v2y = 0;
		}
	}

	amiga_sight_compact = true;
}

static inline __attribute__((always_inline)) int Amiga_SideOfNode(fixed_t x, fixed_t y,
	const amiga_snode_t* n) {
	fixed_t    left;
	fixed_t    right;
	int        ndx = n->dx;
	int        ndy = n->dy;

	if (!ndx) {
		if (x == n->x) {
			return 2;
		}

		if (x <= n->x) {
			return ndy > 0;
		}

		return ndy < 0;
	}

	if (!ndy) {
		if (x == n->y) {
			return 2;
		}

		if (y <= n->y) {
			return ndx < 0;
		}

		return ndx > 0;
	}

	left = ndy * F2INT(x - n->x);
	right = F2INT(y - n->y) * ndx;

	if (right < left) {
		return 0;    // front side
	}

	if (left == right) {
		return 2;
	}

	return 1;        // back side
}

static boolean Amiga_CrossSubsectorC(int num, fixed_t sx, fixed_t sy, fixed_t sdx, fixed_t sdy,
	fixed_t ex, fixed_t ey) {
	const amiga_sseg_t* ss;
	const seg_t* seg;
	line_t* line;
	int             s1;
	int             s2;
	int             count;
	int             vc;
	const subsector_t* sub;
	sector_t* front;
	sector_t* back;
	fixed_t         opentop;
	fixed_t         openbottom;
	fixed_t         v1x;
	fixed_t         v1y;
	fixed_t         ldx;
	fixed_t         ldy;
	divline_t       divl;
	fixed_t         frac;
	fixed_t         slope;

	sub = &subsectors[num];
	vc = validcount;

	// check lines
	count = sub->numlines;
	ss = amiga_ssegs + sub->firstline;
	seg = segs + sub->firstline;

	for (; count; ss++, seg++, count--) {
		line = ss->line;
		if (!line) { //miniseg!
			continue;
		}

		// allready checked other side?
		if (line->validcount == vc) {
			continue;
		}

		line->validcount = vc;

		v1x = ss->v1x;
		v1y = ss->v1y;
		s1 = Amiga_SideOf(v1x, v1y, sx, sy, sdx, sdy);
		s2 = Amiga_SideOf(ss->v2x, ss->v2y, sx, sy, sdx, sdy);

		// line isn't crossed?
		if (s1 == s2) {
			continue;
		}

		ldx = ss->v2x - v1x;
		ldy = ss->v2y - v1y;
		s1 = Amiga_SideOf(sx, sy, v1x, v1y, ldx, ldy);
		s2 = Amiga_SideOf(ex, ey, v1x, v1y, ldx, ldy);

		// line isn't crossed?
		if (s1 == s2) {
			continue;
		}

		// stop because it is not two sided anyway
		if (!(line->flags & ML_TWOSIDED)) {
			return false;
		}

		// crosses a two sided line
		front = seg->frontsector;
		back = seg->backsector;

		// no wall to block sight with?
		if (front->floorheight == back->floorheight
			&& front->ceilingheight == back->ceilingheight) {
			continue;
		}

		// possible occluder
		// because of ceiling height differences
		if (front->ceilingheight < back->ceilingheight) {
			opentop = front->ceilingheight;
		}
		else {
			opentop = back->ceilingheight;
		}

		// because of ceiling height differences
		if (front->floorheight > back->floorheight) {
			openbottom = front->floorheight;
		}
		else {
			openbottom = back->floorheight;
		}

		// quick test for totally closed doors
		if (openbottom >= opentop) {
			return false;    // stop
		}

		divl.x = v1x;
		divl.y = v1y;
		divl.dx = ldx;
		divl.dy = ldy;
		frac = P_InterceptVector2(&strace, &divl);

		if (front->floorheight != back->floorheight) {
			slope = FixedDiv(openbottom - sightzstart, frac);
			if (slope > bottomslope) {
				bottomslope = slope;
			}
		}

		if (front->ceilingheight != back->ceilingheight) {
			slope = FixedDiv(opentop - sightzstart, frac);
			if (slope < topslope) {
				topslope = slope;
			}
		}

		if (topslope <= bottomslope) {
			return false;    // stop
		}
	}

	// passed the subsector ok
	return true;
}

static boolean Amiga_CrossBSPTreeC(void) {
	unsigned short stack[AMIGA_SIGHT_STACK];
	int sp = 0;
	int bspnum = numnodes - 1;
	const amiga_snode_t* const sn = amiga_snodes;
	const fixed_t sx = strace.x;
	const fixed_t sy = strace.y;
	const fixed_t sdx = strace.dx;
	const fixed_t sdy = strace.dy;
	const fixed_t ex = t2x;
	const fixed_t ey = t2y;

	for (;;) {
		while (!(bspnum & NF_SUBSECTOR)) {
			const amiga_snode_t* bsp = sn + bspnum;
			int side;

			// decide which side the start point is on
			side = Amiga_SideOfNode(sx, sy, bsp);
			if (side == 2) {
				side = 0;    // an "on" should cross both sides
			}

			if (side == Amiga_SideOfNode(ex, ey, bsp)) {
				// the line doesn't touch the other side
				bspnum = bsp->children[side];
				continue;
			}

			if (sp < AMIGA_SIGHT_STACK) {
				stack[sp++] = bsp->children[side ^ 1];
				bspnum = bsp->children[side];
				continue;
			}

			// a deeper tree than the stack: this subtree recursively
			if (!Amiga_CrossBSPNode(bsp->children[side])) {
				return false;
			}
			bspnum = bsp->children[side ^ 1];
		}

		if (!Amiga_CrossSubsectorC(bspnum == -1 ? 0 : (bspnum & (~NF_SUBSECTOR)), sx, sy, sdx, sdy, ex, ey)) {
			return false;
		}
		if (sp == 0) {
			return true;
		}
		bspnum = stack[--sp];
	}
}

/* the walk on the compact copies, or on the full structures (Doom64Tune=R,
 * or a level without the copies) */
static boolean Amiga_SightWalk(void) {
	if (amiga_sight_compact) {
		return Amiga_CrossBSPTreeC();
	}
	return Amiga_CrossBSPTree();
}

static unsigned long amiga_sight_checks, amiga_sight_bad;

static unsigned long amiga_sight_noted, amiga_sight_paid;

void Amiga_SightReport(void) {
	if (amiga_sight_noted) {
		I_Printf("[sight] the monsters' checks: %lu due, %lu made\n", amiga_sight_noted, amiga_sight_paid);
	}
	if (amiga_sight_checks) {
		I_Printf("[sight] Doom64Tune=K: %lu checks against upstream's, %lu different\n",
			amiga_sight_checks, amiga_sight_bad);
	}
}

#endif

//
// P_CheckSight
// Returns true if a straight line between t1 and t2 is unobstructed.
// Uses REJECT.
//

#ifdef DOOM64_AMIGA
static boolean Amiga_SightFrom(const amiga_sight_t* si);

static void Amiga_SightState(amiga_sight_t* si, const mobj_t* t1, const mobj_t* t2) {
	si->sec1 = t1->subsector->sector - sectors;
	si->sec2 = t2->subsector->sector - sectors;
	si->x1 = t1->x;
	si->y1 = t1->y;
	si->z1 = t1->z;
	si->height1 = t1->height;
	si->x2 = t2->x;
	si->y2 = t2->y;
	si->z2 = t2->z;
	si->height2 = t2->height;
}

boolean P_CheckSight(mobj_t* t1, mobj_t* t2) {
	amiga_sight_t si;

	Amiga_SightState(&si, t1, t2);
	return Amiga_SightFrom(&si);
}

static boolean Amiga_SightFrom(const amiga_sight_t* si) {
#else
boolean P_CheckSight(mobj_t* t1, mobj_t* t2) {
#endif
	int     s1;
	int     s2;
	int     pnum;
	int     bytenum;
	int     bitnum;

	// First check for trivial rejection.

	// Determine subsector entries in REJECT table.
#ifdef DOOM64_AMIGA
	s1 = si->sec1;
	s2 = si->sec2;
#else
	s1 = (t1->subsector->sector - sectors);
	s2 = (t2->subsector->sector - sectors);
#endif
	pnum = s1 * numsectors + s2;
	bytenum = pnum >> 3;
	bitnum = 1 << (pnum & 7);

	// Check in REJECT table.
	if (rejectmatrix[bytenum] & bitnum) {
		sightcounts[0]++;

		// can't possibly be connected
		return false;
	}

	// An unobstructed LOS is possible.
	// Now look from eyes of t1 to any part of t2.
	sightcounts[1]++;

	validcount++;

#ifdef DOOM64_AMIGA
	sightzstart = si->z1 + si->height1 - (si->height1 >> 2);
	topslope = (si->z2 + si->height2) - sightzstart;
	bottomslope = si->z2 - sightzstart;
#else
	sightzstart = t1->z + t1->height - (t1->height >> 2);
	topslope = (t2->z + t2->height) - sightzstart;
	bottomslope = (t2->z) - sightzstart;
#endif

#ifdef DOOM64_AMIGA
	strace.x = si->x1;
	strace.y = si->y1;
	t2x = si->x2;
	t2y = si->y2;
	strace.dx = si->x2 - si->x1;
	strace.dy = si->y2 - si->y1;
#else
	strace.x = t1->x;
	strace.y = t1->y;
	t2x = t2->x;
	t2y = t2->y;
	strace.dx = t2->x - t1->x;
	strace.dy = t2->y - t1->y;
#endif

	// the head node is the last node output
#ifdef DOOM64_AMIGA
	{
		static int mode = -1;     /* 0 the walk, 1 upstream (S), 2 both (K) */

		if (mode < 0)
			mode = Amiga_Tune('S') ? 1 : Amiga_Tune('K') ? 2 : 0;
		if (mode == 0)
			return Amiga_SightWalk();
		if (mode == 2) {
			fixed_t ts = topslope, bs = bottomslope, ta, ba;
			boolean a, b;

			a = P_CrossBSPNode(numnodes - 1);
			ta = topslope;
			ba = bottomslope;
			validcount++;
			topslope = ts;
			bottomslope = bs;
			b = Amiga_SightWalk();
			amiga_sight_checks++;
			if (a != b || ta != topslope || ba != bottomslope) {
				amiga_sight_bad++;
			}
			topslope = ta;
			bottomslope = ba;
			return a;
		}
	}
#endif
	return P_CrossBSPNode(numnodes - 1);
}

#ifdef DOOM64_AMIGA
//
// The sight checks of P_ScanSights, made when their answer is read
// (2027-01-01). Upstream checks in every tic for every monster with a target
// whether it sees it, and the next tic's check overwrites the answer: only a
// monster that acts reads it, every few tics, and a corpse never. On MAP37
// that was about half of the A4000D's time.
//
// So P_ScanSights only notes where the two are (mobj->sight) and that the
// answer is due; whoever reads MF_SEETARGET (SEES_TARGET, the saved game,
// the world hash) has it worked out first, from those places. What else the
// check reads can change before the next scan only in one way: a floor or a
// ceiling moves. Its heights at the scan are kept (Amiga_SightMoves, called
// before every move) and put back for the check. A note that the next scan
// does not replace is paid there, before the heights are forgotten. So every
// answer is the one upstream had; the world hash, which has the flag in it, is
// the same. Doom64Tune=e: every check in the scan, as upstream.
//

#define AMIGA_SIGHT_MOVES 64

static struct {
	sector_t* sector;
	fixed_t floor;
	fixed_t ceiling;
} amiga_moves[AMIGA_SIGHT_MOVES];
static int amiga_nmoves;

static void Amiga_SwapMoves(void) {
	int i;

	for (i = 0; i < amiga_nmoves; i++) {
		sector_t* s = amiga_moves[i].sector;
		fixed_t f = s->floorheight;
		fixed_t c = s->ceilingheight;

		s->floorheight = amiga_moves[i].floor;
		s->ceilingheight = amiga_moves[i].ceiling;
		amiga_moves[i].floor = f;
		amiga_moves[i].ceiling = c;
	}
}

void Amiga_SightPay(mobj_t* mobj) {
	mobj->sightdue = 0;
	amiga_sight_paid++;
	if (amiga_nmoves) {
		Amiga_SwapMoves();
	}
	if (Amiga_SightFrom(&mobj->sight)) {
		mobj->flags |= MF_SEETARGET;
	}
	else {
		mobj->flags &= ~MF_SEETARGET;
	}
	if (amiga_nmoves) {
		Amiga_SwapMoves();
	}
}

void Amiga_SightPayAll(void) {
	mobj_t* mobj;

	for (mobj = mobjhead.next; mobj != &mobjhead; mobj = mobj->next) {
		if (mobj->sightdue) {
			Amiga_SightPay(mobj);
		}
	}
}

// sector's floor or ceiling is about to move
void Amiga_SightMoves(sector_t* sector) {
	int i;

	for (i = 0; i < amiga_nmoves; i++) {
		if (amiga_moves[i].sector == sector) {
			return;
		}
	}
	if (amiga_nmoves == AMIGA_SIGHT_MOVES) {
		// no room: nothing may be due any more, then none of them matters
		Amiga_SightPayAll();
		amiga_nmoves = 0;
	}
	amiga_moves[amiga_nmoves].sector = sector;
	amiga_moves[amiga_nmoves].floor = sector->floorheight;
	amiga_moves[amiga_nmoves].ceiling = sector->ceilingheight;
	amiga_nmoves++;
}

// a new level: its sectors are others
void Amiga_SightReset(void) {
	amiga_nmoves = 0;
}

static void Amiga_ScanSights(void) {
	mobj_t* mobj;

	// what the last scan left due and this one will not note anew; the
	// heights as they were then
	if (amiga_nmoves) {
		for (mobj = mobjhead.next; mobj != &mobjhead; mobj = mobj->next) {
			if (mobj->sightdue && (mobj->tics == 1 || !(mobj->flags & MF_COUNTKILL))) {
				Amiga_SightPay(mobj);
			}
		}
		amiga_nmoves = 0;
	}

	for (mobj = mobjhead.next; mobj != &mobjhead; mobj = mobj->next) {
		if (!(mobj->flags & MF_COUNTKILL) || mobj->tics == 1) {
			if (mobj->sightdue) {
				Amiga_SightPay(mobj);
			}
			continue;
		}
		if (!mobj->target) {
			mobj->sightdue = 0;
			mobj->flags &= ~MF_SEETARGET;
			continue;
		}
		Amiga_SightState(&mobj->sight, mobj, mobj->target);
		mobj->sightdue = 1;
		amiga_sight_noted++;
	}
}
#endif

//
// P_ScanSights
// Optimal mobj sight checking that check sights
// in main tick loop rather from multiple
// mobj action routines
//

void P_ScanSights(void) {
	mobj_t* mobj;

#ifdef DOOM64_AMIGA
	static int eager = -1;

	if (eager < 0) {
		eager = Amiga_Tune('e');
	}
	if (!eager) {
		Amiga_ScanSights();
		return;
	}
#endif

	for (mobj = mobjhead.next; mobj != &mobjhead; mobj = mobj->next) {
		// must be killable
		if (!(mobj->flags & MF_COUNTKILL)) {
			continue;
		}

		// must have longer tics
		if (mobj->tics == 1) {
			continue;
		}

		mobj->flags &= ~MF_SEETARGET;

		// must have a target
		if (!mobj->target) {
			continue;
		}

		if (!P_CheckSight(mobj, mobj->target)) {
			continue;
		}

		mobj->flags |= MF_SEETARGET;
	}
}
