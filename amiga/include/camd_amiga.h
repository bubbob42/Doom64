/*
 * camd_amiga.h -- Doom 64 for AmigaOS: the few camd.library calls the music
 * needs (amiga/music_camd.c), for GCC's inline library calls.
 *
 * The toolchain and the NDK 3.2 have no camd.library headers. The offsets
 * are those of camd_lib.fd (bias 30, CAMD 37.1 developer archive) and the
 * values those of its midi/camd.h; both camd.library 37.x (Commodore) and
 * the Aminet reimplementation 40.x keep them.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#ifndef DOOM64_CAMD_AMIGA_H
#define DOOM64_CAMD_AMIGA_H

#include <exec/types.h>
#include <exec/libraries.h>
#include <utility/tagitem.h>
#include <inline/macros.h>

struct MidiNode;
struct MidiLink;

/* a link's direction (AddMidiLinkA's type) */
#define MLTYPE_Receiver 0
#define MLTYPE_Sender   1

/* CreateMidiA tags */
#define MIDI_Base       (TAG_USER + 65)
#define MIDI_Name       (MIDI_Base + 0)     /* the application's name */
#define MIDI_MsgQueue   (MIDI_Base + 6)     /* receive buffer, messages */
#define MIDI_SysExSize  (MIDI_Base + 7)     /* receive buffer, SysEx bytes */
#define MIDI_ErrorCode  (MIDI_Base + 12)    /* ULONG *: a CME_ code on failure */

/* AddMidiLinkA tags */
#define MLINK_Base      (TAG_USER + 65)
#define MLINK_Location  (MLINK_Base + 0)    /* the cluster's name */
#define MLINK_Comment   (MLINK_Base + 4)    /* the cluster's comment */
#define MLINK_ErrorCode (MLINK_Base + 12)   /* ULONG *: a CME_ code on failure */
#define MLINK_Name      (MLINK_Base + 13)   /* the link's name */

/* PutMidi's message: the MidiMsg's first longword (status, data 1,
 * data 2, port), big-endian */
#define CAMD_MSG(status, d1, d2) \
	(((ULONG) (status) << 24) | ((ULONG) (d1) << 16) | ((ULONG) (d2) << 8))

extern struct Library *CamdBase;

#define CreateMidiA(___tags) \
	LP1(0x2a, struct MidiNode *, CreateMidiA, struct TagItem *, ___tags, a0, \
	    , CamdBase)
#define DeleteMidi(___mi) \
	LP1NR(0x30, DeleteMidi, struct MidiNode *, ___mi, a0, \
	      , CamdBase)
#define AddMidiLinkA(___mi, ___type, ___tags) \
	LP3(0x54, struct MidiLink *, AddMidiLinkA, struct MidiNode *, ___mi, a0, \
	    LONG, ___type, d0, struct TagItem *, ___tags, a1, \
	    , CamdBase)
#define RemoveMidiLink(___ml) \
	LP1NR(0x5a, RemoveMidiLink, struct MidiLink *, ___ml, a0, \
	      , CamdBase)
#define MidiLinkConnected(___ml) \
	LP1(0x78, BOOL, MidiLinkConnected, struct MidiLink *, ___ml, a0, \
	    , CamdBase)
#define PutMidi(___ml, ___msg) \
	LP2NR(0x8a, PutMidi, struct MidiLink *, ___ml, a0, ULONG, ___msg, d0, \
	      , CamdBase)
#define PutSysEx(___ml, ___buf) \
	LP2NR(0x9c, PutSysEx, struct MidiLink *, ___ml, a0, UBYTE *, ___buf, a1, \
	      , CamdBase)

#endif /* DOOM64_CAMD_AMIGA_H */
