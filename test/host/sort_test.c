/* sort_test.c -- host test of r_drawlist.c's Amiga_SortDrawList (the
 * function text is extracted from the source by the Makefile-less recipe in
 * the header of this file: tools copy, never retyped). Random lists against
 * qsort by texid descending: same multiset, texid descending, empty entries
 * last, equal texids grouped by params, stable inside a (texid, params). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef int boolean;
#define true 1
#define false 0
typedef unsigned int dtexture;
typedef void (*vtxlist_callback_t)(void);
typedef struct { void* data; vtxlist_callback_t callback; dtexture texid; int flags; int params; } vtxlist_t;
typedef struct { vtxlist_t* list; int index; int max; } drawlist_t;
static vtxlist_t* amiga_sortbuf;
static int amiga_sortcap;
static int* amiga_counts;
static int amiga_countcap;

static boolean Amiga_CountPass(vtxlist_t* src, vtxlist_t* dst, int n, int pass, int buckets) {
	int i, k, sum;

	for (k = 0; k < buckets; k++) {
		amiga_counts[k] = 0;
	}
	for (i = 0; i < n; i++) {
		k = pass == 0 ? src[i].params : pass == 1 ? (int)(src[i].texid & 0xffff) : (int)(src[i].texid >> 16);
		amiga_counts[k]++;
	}
	// descending keys, each bucket keeping its input order (stable)
	sum = 0;
	for (k = buckets - 1; k >= 0; k--) {
		int c = amiga_counts[k];

		amiga_counts[k] = sum;
		sum += c;
	}
	for (i = 0; i < n; i++) {
		k = pass == 0 ? src[i].params : pass == 1 ? (int)(src[i].texid & 0xffff) : (int)(src[i].texid >> 16);
		dst[amiga_counts[k]++] = src[i];
	}
	return true;
}

static boolean Amiga_SortDrawList(drawlist_t* dl) {
	int n = dl->index;
	int i;
	int maxp = 0, maxt = 0, maxf = 0, need;
	vtxlist_t* list = dl->list;

	if (n < 2) {
		return true;
	}
	for (i = 0; i < n; i++) {
		int p = list[i].params;
		unsigned int t = (unsigned int)list[i].texid;

		if (p < 0 || p > 255 || (t >> 16) > 255) {
			return false;
		}
		if (p > maxp) maxp = p;
		if ((int)(t & 0xffff) > maxt) maxt = (int)(t & 0xffff);
		if ((int)(t >> 16) > maxf) maxf = (int)(t >> 16);
	}
	need = maxt + 1;
	if (need < 256) {
		need = 256;
	}
	if (n > amiga_sortcap) {
		vtxlist_t* b = (vtxlist_t*)realloc(amiga_sortbuf, n * sizeof(vtxlist_t));

		if (b == NULL) {
			return false;
		}
		amiga_sortbuf = b;
		amiga_sortcap = n;
	}
	if (need > amiga_countcap) {
		int* c = (int*)realloc(amiga_counts, need * sizeof(int));

		if (c == NULL) {
			return false;
		}
		amiga_counts = c;
		amiga_countcap = need;
	}
	// least significant first: params, texture, flags
	Amiga_CountPass(list, amiga_sortbuf, n, 0, maxp + 1);
	Amiga_CountPass(amiga_sortbuf, list, n, 1, maxt + 1);
	if (maxf > 0) {
		Amiga_CountPass(list, amiga_sortbuf, n, 2, maxf + 1);
		memcpy(list, amiga_sortbuf, n * sizeof(vtxlist_t));
	}
	return true;
}

static unsigned rnd(void) { static unsigned s = 12345; s = s * 1103515245u + 12345u; return s >> 8; }
int main(void)
{
	int run, n, i, errors = 0;
	for (run = 0; run < 20000; run++) {
		vtxlist_t *l, *orig;
		drawlist_t dl;
		n = rnd() % 900;
		l = malloc((n + 1) * sizeof(*l)); orig = malloc((n + 1) * sizeof(*l));
		for (i = 0; i < n; i++) {
			int tex = rnd() % (run % 3 ? 40 : 600), fl = (rnd() % 5 == 0) ? (rnd() % 0x3f) : 0;
			l[i].data = (rnd() % 50 == 0) ? NULL : (void *)(size_t)(i + 1);
			l[i].texid = l[i].data ? ((unsigned)fl << 16 | tex) : 0;
			l[i].params = (rnd() % 4 == 0) ? rnd() % 256 : 0;
			l[i].flags = i;     /* the original position, for stability */
			l[i].callback = 0;
		}
		memcpy(orig, l, n * sizeof(*l));
		dl.list = l; dl.index = n; dl.max = n;
		if (!Amiga_SortDrawList(&dl)) { printf("refused run %d\n", run); errors++; continue; }
		for (i = 1; i < n; i++) {
			if (l[i - 1].texid < l[i].texid) { errors++; printf("order run %d at %d\n", run, i); break; }
			if (l[i - 1].texid == l[i].texid && l[i - 1].params != l[i].params) {
				int j;  /* the earlier params must not reappear later in this texid */
				for (j = i + 1; j < n && l[j].texid == l[i].texid; j++)
					if (l[j].params == l[i - 1].params) { errors++; printf("interleave run %d\n", run); break; }
			}
			if (l[i - 1].texid == l[i].texid && l[i - 1].params == l[i].params && l[i - 1].flags > l[i].flags) {
				errors++; printf("unstable run %d at %d\n", run, i); break;
			}
		}
		{   /* same multiset: every original position exactly once */
			char *seen = calloc(n + 1, 1);
			for (i = 0; i < n; i++) { if (seen[l[i].flags]++) { errors++; printf("dup run %d\n", run); break; } }
			for (i = 0; i < n; i++) if (memcmp(&orig[l[i].flags].texid, &l[i].texid, sizeof(dtexture)) || orig[l[i].flags].params != l[i].params) { errors++; printf("changed run %d\n", run); break; }
			free(seen);
		}
		/* empty entries (texid 0) last */
		for (i = 0; i < n; i++) if (!l[i].data) { int j; for (j = i; j < n; j++) if (l[j].texid != 0) { errors++; printf("empty not last run %d\n", run); break; } break; }
		free(l); free(orig);
	}
	printf("%s: %d errors\n", errors ? "FAIL" : "ok", errors);
	return errors != 0;
}
