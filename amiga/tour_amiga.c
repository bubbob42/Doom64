/*
 * tour_amiga.c -- Doom 64 for AmigaOS: -tour, a camera tour for timing.
 *
 * -autopilot walks a fixed course, but much of it stares at a wall from up
 * close, which says little about the frame rate (the user, 2026-11-12).
 * -tour stands the player on a few open spots of the level and turns the
 * view once around on each, 200 game tics (6.7 s) per spot:
 *
 *   spot 0  the player start (the opening view of the reference picture)
 *   spot 1+ the most open spots: per sector (128+ units high) the grid
 *           point farthest from all its lines, the sectors with the
 *           largest such clearance first
 *
 * -lighttrace (test aid): the light of the player's sector every 10 tics.
 *
 * Everything follows the level tic (leveltime), never the frame rate, so
 * every run on every machine draws the same scenes. The player is
 * invulnerable during the tour (god mode): a death cannot end it early and
 * no damage flash tints frames. Monsters behave as usual.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include "doomdef.h"
#include "doomstat.h"
#include "m_misc.h"
#include "p_local.h"
#include "r_local.h"
#include "d_player.h"
#include "i_system.h"
#include "r_lights.h"

#include <limits.h>
#include <math.h>
#include <stdlib.h>

#define TOUR_SPOTS      3
#define TOUR_TICS       200
#define TOUR_MINHEIGHT  (128 * FRACUNIT)

static int tour_on = -1;
static int tour_count;
static fixed_t tour_x[TOUR_SPOTS], tour_y[TOUR_SPOTS];
static angle_t tour_angle0;

/* distance from (px, py) to the segment a-b, map units (floats) */
static float SegDist(float px, float py, float ax, float ay, float bx, float by)
{
	float dx = bx - ax, dy = by - ay, t, qx, qy;
	float len2 = dx * dx + dy * dy;

	t = len2 > 0.0f ? ((px - ax) * dx + (py - ay) * dy) / len2 : 0.0f;
	if (t < 0.0f) t = 0.0f;
	if (t > 1.0f) t = 1.0f;
	qx = ax + t * dx - px;
	qy = ay + t * dy - py;
	return (float) sqrt(qx * qx + qy * qy);
}

/* inside the sector: an odd number of its boundary lines (lines with the
 * sector on one side only) right of the point. R_PointInSubsector answers
 * for ANY point, also outside the level: a spot out in the void passed
 * that test in MAP01 and the turn showed a building floating in space. */
static int InSector(fixed_t px, fixed_t py, const int *own, int n, sector_t *sec)
{
	int i, c = 0;

	for (i = 0; i < n; i++) {
		line_t *l = &lines[own[i]];
		fixed_t ax = l->v1->x, ay = l->v1->y, bx = l->v2->x, by = l->v2->y;

		if (l->frontsector == sec && l->backsector == sec)
			continue;   /* both sides: not a boundary */
		if ((ay > py) != (by > py)) {
			double xc = (double) ax + ((double) py - ay) * ((double) bx - ax) / ((double) by - ay);

			if ((double) px < xc)
				c++;
		}
	}
	return c & 1;
}

/* The most open spots after the player start: per sector (at least 128
 * units floor to ceiling) the point of a 12 x 12 grid over its bounding
 * box that lies farthest from every line of the sector -- its walls and
 * any pillar inside it -- and so the sectors with the largest clearance.
 * A bounding-box centre was next to a pillar in MAP01 (the turn there
 * showed a wall from up close). Spots closer than 256 units to one already
 * chosen are skipped. */
#define TOUR_GRID   12
static void Tour_Plan(mobj_t *mo)
{
	float best_clear[TOUR_SPOTS * 8];
	fixed_t best_x[TOUR_SPOTS * 8], best_y[TOUR_SPOTS * 8];
	int nbest = 0;
	int *own;
	int s, i, k, n;

	tour_x[0] = mo->x;
	tour_y[0] = mo->y;
	tour_angle0 = mo->angle;
	tour_count = 1;
	own = (int *) malloc(numlines * sizeof(int));
	if (own == NULL)
		return;
	for (s = 0; s < numsectors; s++) {
		sector_t *sec = &sectors[s];
		fixed_t x0 = INT_MAX, y0 = INT_MAX, x1 = INT_MIN, y1 = INT_MIN;
		float clear = 0.0f;
		fixed_t bx = 0, by = 0;
		int gx, gy;

		if (sec->ceilingheight - sec->floorheight < TOUR_MINHEIGHT)
			continue;
		for (i = 0, n = 0; i < numlines; i++) {
			line_t *l = &lines[i];

			if (l->frontsector != sec && l->backsector != sec)
				continue;
			own[n++] = i;
			if (l->v1->x < x0) x0 = l->v1->x;
			if (l->v2->x < x0) x0 = l->v2->x;
			if (l->v1->x > x1) x1 = l->v1->x;
			if (l->v2->x > x1) x1 = l->v2->x;
			if (l->v1->y < y0) y0 = l->v1->y;
			if (l->v2->y < y0) y0 = l->v2->y;
			if (l->v1->y > y1) y1 = l->v1->y;
			if (l->v2->y > y1) y1 = l->v2->y;
		}
		if (n == 0)
			continue;
		for (gy = 0; gy < TOUR_GRID; gy++) {
			for (gx = 0; gx < TOUR_GRID; gx++) {
				fixed_t px = x0 + (fixed_t) (((double) (x1 - x0)) * (gx + 0.5) / TOUR_GRID);
				fixed_t py = y0 + (fixed_t) (((double) (y1 - y0)) * (gy + 0.5) / TOUR_GRID);
				float fx = (float) px / FRACUNIT, fy = (float) py / FRACUNIT, d = 1.0e9f;

				if (!InSector(px, py, own, n, sec) || R_PointInSubsector(px, py)->sector != sec)
					continue;
				for (i = 0; i < n; i++) {
					line_t *l = &lines[own[i]];
					float e = SegDist(fx, fy, (float) l->v1->x / FRACUNIT, (float) l->v1->y / FRACUNIT,
						(float) l->v2->x / FRACUNIT, (float) l->v2->y / FRACUNIT);

					if (e < d)
						d = e;
				}
				if (d > clear) {
					clear = d;
					bx = px;
					by = py;
				}
			}
		}
		if (clear <= 0.0f)
			continue;
		/* keep the TOUR_SPOTS * 8 most open, sorted by clearance */
		for (k = 0; k < nbest && best_clear[k] >= clear; k++)
			;
		if (k < TOUR_SPOTS * 8) {
			int j;

			if (nbest < TOUR_SPOTS * 8)
				nbest++;
			for (j = nbest - 1; j > k; j--) {
				best_clear[j] = best_clear[j - 1];
				best_x[j] = best_x[j - 1];
				best_y[j] = best_y[j - 1];
			}
			best_clear[k] = clear;
			best_x[k] = bx;
			best_y[k] = by;
		}
	}
	free(own);
	for (k = 0; k < nbest && tour_count < TOUR_SPOTS; k++) {
		int j, near = 0;

		for (j = 0; j < tour_count; j++) {
			float dx = (float) (best_x[k] - tour_x[j]) / FRACUNIT, dy = (float) (best_y[k] - tour_y[j]) / FRACUNIT;

			if (dx * dx + dy * dy < 256.0f * 256.0f)
				near = 1;
		}
		if (near)
			continue;
		tour_x[tour_count] = best_x[k];
		tour_y[tour_count] = best_y[k];
		I_Printf("[tour] spot %d: %d, %d, clearance %d\n", tour_count, best_x[k] >> FRACBITS,
			 best_y[k] >> FRACBITS, (int) best_clear[k]);
		tour_count++;
	}
	I_Printf("[tour] spot 0: %d, %d (the player start)\n", tour_x[0] >> FRACBITS, tour_y[0] >> FRACBITS);
}

/* test aid: -lighttrace prints the player sector's thing light every 10
 * tics (it found the tone curve's table[255] wrap, 2026-11-12) */
static void Tour_LightTrace(mobj_t *mo)
{
	static int on = -1;
	sector_t *sec;
	light_t *l;
	int idx;

	if (on < 0)
		on = M_CheckParm("-lighttrace") != 0;
	if (!on || mo == NULL || (leveltime % 10) != 0)
		return;
	sec = mo->subsector->sector;
	idx = sec->colors[LIGHT_THING];
	l = &lights[idx];
	I_Printf("[light] tic %d sector %d thing idx %d raw %d,%d,%d base %d,%d,%d active %d,%d,%d tag %d\n",
		 leveltime, (int) (sec - sectors), idx, l->r, l->g, l->b, l->base_r, l->base_g, l->base_b,
		 l->active_r, l->active_g, l->active_b, l->tag);
}

/* called by P_Ticker before anything else of the tic */
void Amiga_Tour(void)
{
	player_t *p = &players[consoleplayer];
	mobj_t *mo = p->mo;
	int spot, t;

	if (gamestate == GS_LEVEL)
		Tour_LightTrace(mo);

	if (tour_on < 0)
		tour_on = M_CheckParm("-tour") != 0;
	if (!tour_on || mo == NULL || paused || gamestate != GS_LEVEL)
		return;
	if (leveltime == 0) {
		Tour_Plan(mo);
		p->cheats |= CF_GODMODE;
	}
	spot = (leveltime / TOUR_TICS) % tour_count;
	t = leveltime % TOUR_TICS;
	if (t == 0 && leveltime > 0) {
		if (P_TeleportMove(mo, tour_x[spot], tour_y[spot])) {
			mo->z = mo->floorz;
			mo->momx = mo->momy = mo->momz = 0;
			mo->frame_x = mo->x;
			mo->frame_y = mo->y;
			mo->frame_z = mo->z;
		} else {
			I_Printf("[tour] spot %d is blocked at tic %d\n", spot, leveltime);
		}
	}
	/* once around per spot, starting where the start faced */
	mo->angle = tour_angle0 + (angle_t) t * (0xFFFFFFFFUL / TOUR_TICS);
}
