/*
 * gx_dls2sf2.h -- GOGExtract: the remaster's DOOMSND.DLS as a SoundFont 2
 * for an mt32-pi (Doom 64's MIDI music, docs/concept-midi-camd.md).
 *
 * The same conversion as tools/dls2sf2.py, byte for byte (gmake
 * gogextract-sf2check compares the two on the host).
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */
#ifndef GX_DLS2SF2_H
#define GX_DLS2SF2_H

#include "gx_sys.h"

/* the name on the mt32-pi's SD card: after its own GeneralUser GS in the
 * sorted soundfonts drawer, so its SoundFont number is 1 */
#define GX_SF2_NAME "zz_DOOMSND.SF2"

#define GX_SF2_OK       0
#define GX_SF2_NOTDLS   1   /* not a RIFF "DLS " file */
#define GX_SF2_BROKEN   2   /* a chunk outside the file, a missing wave */
#define GX_SF2_FORMAT   3   /* a wave that is not mono 8/16-bit PCM */
#define GX_SF2_TOOBIG   4   /* more instruments/regions/waves than the tables */
#define GX_SF2_NOMEM    5

/* what came out (for the messages) */
struct gx_sf2_info {
	int presets, waves, samples;
	int unconverted;            /* DLS connections without a SoundFont generator */
};

/* the DLS in memory as a SoundFont in memory (*out from gx_alloc, the
 * caller frees it with gx_free); GX_SF2_OK or an error above */
int gx_dls2sf2(const unsigned char *dls, gx_u32 len, unsigned char **out, gx_u32 *outlen,
	       struct gx_sf2_info *info);

/* the file dls_name in the destination drawer (gx_out_load) as
 * GX_SF2_NAME there (written as GX_SF2_NAME.part, then renamed); GX_SF2_OK,
 * an error above, or GX_SF2_NOFILE / GX_SF2_WRITE */
#define GX_SF2_NOFILE   6
#define GX_SF2_WRITE    7
int gx_make_sf2(const char *dls_name, struct gx_sf2_info *info);

#endif
