# Concept: music through camd.library (MIDI out, MT-32 first)

Status: concept, 2026-11-15; route decided 2026-11-16 (below); built
2026-11-16 on four branches, waiting for the user's review; played in the
game on the user's PiStorm through camd.library and the serial MIDI
interface the same day ("sound works!").

## Built (2026-11-16, one branch a milestone, unmerged)

- `midi-m1`: `amiga/music_camd.c` -- Options > Sound > Music (s_midi):
  the songs through camd.library, the mt32-pi switching (now the font, 4 s
  later the mode: see below),
  CC7 x Music Volume, the pause holding the song, notes off and MT-32 mode
  at the end; `-config` fixed. FS-UAE: MusicCamd, MusicCamdTitle (with a
  song switch and MUSFINAL's loops) identical to the reference player.
- `midi-m2`: GOGExtract `SF2` / `DLS` (`gx_dls2sf2.c`, byte for byte as
  `tools/dls2sf2.py`), the Installer's mt32-pi question. FS-UAE:
  GOGExtractSF2, InstallGOG, InstallRun, GOGExtractRun.
- `midi-m3`: General MIDI (s_midi 2, a first table from the samples, not
  yet by ear), `tools/midi_udp.py` (a song on the mt32-pi from the host),
  MusicPause, MusicSwitch (which found and now covers the device switch
  while playing).

- `midi-m4`: GOGExtract uploads zz_DOOMSND.SF2 to the mt32-pi over its FTP
  (docs/concept-mt32pi-upload.md); a warning when nothing receives on the
  cluster (the serial port held by another program); the sound effects
  fall back to the other output when the configured one does not open;
  the loading screen moves through the sound's steps; the mt32-pi switch
  reordered (16 s -> 4 s).

On the real Amiga (the user's PiStorm, camd.library 37.14, 2026-11-16):
silent at first -- serial.device was held open by an earlier program, so
camd's built-in driver could not take the port; after a reboot the music
played (MUSINTRO, MUSTITLE, the levels' songs). A normal start (legal
screen, title, intro) with music and effects ran clean.

The 4 s order (font, then mode) on the mt32-pi: "timing was perfect"
(the user, 2026-11-17).

Open: the General MIDI table by ear, an MT-32 timbre table only on
request.

## Decided (the user, 2026-11-16)

The user's MT-32 is an **mt32-pi** (MT-32 emulation plus FluidSynth). mt32-pi
cannot load DOOMSND.DLS: its SoundFont scan accepts only RIFF "sfbk" files
and it builds FluidSynth with libinstpatch off. So:

- **The SF2 route first:** `tools/dls2sf2.py` turns the player's own
  DOOMSND.DLS into DOOMSND.SF2 for mt32-pi's `soundfonts` folder; the game
  switches mt32-pi to SoundFont mode (`F0 7D 03 01 F7`) and selects the file
  (`F0 7D 02 xx F7`), then sends the songs unchanged: the original
  presets, no instrument table, no channel moves, no bend-range SysEx.
  The MT-32 table below becomes the choice for a real MT-32.
- **The converter:** a host tool first, later the same in GOGExtract (the
  SoundFont is made from the player's files and never shipped).
- **FluidSynth on the Mac** to render the converted file before it goes to
  the SD card (2.6.2 via Homebrew).
- **The music process at priority 10**, sleeping on timer.device, never
  spinning.
- **The SoundFont's index** comes from a setting (default 0): the game sends
  `F0 7D 03 01 F7` and `F0 7D 02 <index> F7`; the player places DOOMSND.SF2
  at that index in mt32-pi's sorted `soundfonts` folder.
- **On quit** the game switches mt32-pi back to MT-32 mode (`F0 7D 03 00
  F7`), only if it switched it to SoundFont mode at the start.
- **Pause and menu:** the channel volumes go to 0 and the song stops
  advancing; on resume the volumes come back and the held notes still
  sound.
- **Volume:** the Music Volume slider scales every CC7 the songs send.
- **Menu:** Sound > `Music: Off / mt32-pi` (Off until chosen); `General
  MIDI` joins when its table exists.
- **Other devices:** a General MIDI table after the SF2 route works; an
  MT-32 timbre table only on request.
- **The first Amiga test** waits for the user's signal (DOOMSND.SF2 on the
  SD card, the user at the mt32-pi). mt32-pi's network (FTP upload, raw
  UDP MIDI on port 1999) would let the SoundFont be tried from the Mac
  first: depends on the Pi model, firmware 0.11+ and `[network]` in
  mt32-pi.cfg.

MEASURED 2026-11-16: DOOMSND.DLS uses only instrument-level envelopes (EG1
attack instant-6 s, decay, release 0.5-20 s, pan), key-split regions with
root keys 56/60/80/115 and forward loops: all of it has SoundFont
generators. dls2sf2: 54 presets, 33 waves, 36 sample headers, 3.2 MB;
FluidSynth 2.6.2 loads it, and renders of MUSINTRO, MUSTITLE, MUSAMB01 and
MUSAMB15 have sound throughout (peaks -3.6 to -8.6 dBFS).

On the user's mt32-pi (v0.12.1, `zz_DOOMSND.SF2` at index 1 after
GeneralUser GS), played from the Mac over its raw UDP MIDI (port 1999),
2026-11-16: MUSINTRO and MUSAMB01 "sounded fine, really creepy" (the
user). Timing: with only 6 s before the song the first note hung for ~5 s;
12 s after the mode switch and 4 s after `F0 7D 02 01 F7` played clean.
That morning's reading -- the mode command loads the default SoundFont
(GeneralUser GS, 31 MB) -- is not what mt32-pi v0.12.1's source does
(read 2026-11-16, `src/mt32pi.cpp`, `src/synth/soundfontsynth.cpp`):
`SwitchSynth` (`03 xx`) only changes the active synth; the SoundFont
synth loads its configured default at boot (`InitSoundFontSynth`, always,
whatever synth starts); `SwitchSoundFont` (`02 xx`) loads the file at once
on the main task (no MIDI read meanwhile; afterwards `PurgeMIDIBuffers`
drops the note-ons that waited) and returns at once when that index is
loaded already ("Already selected!"). The long wait was most likely the
mt32-pi still loading GeneralUser GS after its power cycle. Nothing
reports back (no MIDI out, no network reply). So the game now sends the
font first, 4 s later the mode, then the music (16 s -> 4 s). So the game switches at its start and plays the first
song only after that time (during the level load it is hidden). Putting
the file on the card: mt32-pi's FTP server needs uploads paced to a few
KB/s and may need a power cycle after (see the README later); the SD card
by hand is the plain way.

The user, 2026-11-15: "Midi support through camd.library. I connected a
midi interface with an MT-32 to the pistorm via serial."
Earlier (2026-11-12): "For MIDI-sound, we'll use either CAMD library or
provide an alternate path using samples from other doom versions (or both)".

## 1. What is there

### camd.library

| | Commodore CAMD 37.x | Aminet camd40 (40.4/40.5) |
|---|---|---|
| Author | Commodore (CMU code, Talin, Joe Pearce) | Kjetil S. Matheussen, a reimplementation |
| Serial port | built in: driver "internal", no file in DEVS:midi | none: needs a driver (e.g. `mmp`, port 0) in DEVS:midi |
| Where | the share `projects/docs/Extras/MIDI/camd-37.1` (Developer CD 2.1); LIBS: on the PiStorm: `camd 37.14 (1.4.93)` | Aminet `mus/midi/camd40`; amiditools recommends it |
| Needs | realtime.library, iffparse.library (both in OS 3.2) | the same |

"Only one version works" is most likely this difference: 40.x alone sends
nothing to the serial port. Without `ENV:sys/midi.prefs` (the PiStorm has
none), CAMD 37.x opens its internal driver on the Amiga serial port; its
clusters are `out.0` (to the MIDI out) and `in.0`. The internal driver takes
the serial hardware through misc.resource at 31,250 baud: nothing else may
hold the serial port while it runs -- serial.device, and Doom 64's own
serial trace (`Doom64Trace=1`) among them.

The game only talks to a cluster, so the program is the same for both
versions; which library and driver carry the bytes is the user's setup.

The calls an output needs (camd.doc, Developer CD 2.1):

- `CreateMidi(MIDI_Name, "Doom64", TAG_END)`: a MidiNode (a process, not a
  task: it makes DOS calls)
- `AddMidiLink(node, MLTYPE_Sender, MLINK_Location, "out.0", TAG_END)`
- `MidiLinkConnected(link)`: is anybody listening on the cluster
- `PutMidi(link, msg)`: one channel message (up to 3 bytes in a longword);
  it fails rather than waits when a receiver's buffer is full
- `PutSysEx(link, buffer)`: F0 ... F7, any length, waits until queued
- `RemoveMidiLink`, `DeleteMidi`, `CloseLibrary` on every way out

A close model for a game: Hexen II's Amiga port, `midi_camd.c` (uHexen2).

### The music

24 Standard MIDI Files between `DM_START` and `DM_END` in DOOM64.WAD (format
1). MEASURED 2026-11-15 (scratchpad analysis of the GOG WAD):

| Songs | Channels | Polyphony | Notes |
|---|---|---|---|
| MUSAMB01-20 (the levels) | 2-3 | 2-10 | long held notes, 60-370 per song, 2-17 minutes before the loop; pitch bend everywhere (MUSAMB15/16: 1,943 bends), the bend range set by RPN 0 and changed within songs (3-12 semitones), mod wheel |
| MUSTITLE, MUSINTRO | 5, 9 | 4, 8 | volume and pan automation (CC7/CC10: 660-780 messages) |
| MUSDONE, MUSFINAL | 8, 10 | 4, 1 | one-shot hits (MUSFINAL: 26 notes, all key 60) |

- Channel 10 (drums in General MIDI) is never used; MUSFINAL uses channel 11.
- Loops: Doom 64's own sequencer events (meta 0x7F: `00 23` sets the loop
  point, `00 20` jumps back) -- upstream's `src/engine/i_audio.c` reads
  them; the song plays forever.
- Programs 0..53 are the remaster's DLS presets, not General MIDI: 48 of
  them are used. DOOMSND.DLS holds 33 short samples (0.7-6.7 s, 22 kHz) --
  ambient textures, drones and hits; presets 0-36 spread one sample over 11
  key zones, 37-53 are one-shots.

So no MIDI module sounds like the original by itself: a device needs a
table from the 48 presets to its own sounds. That table is the creative
part of this work.

### The MT-32

- 8 melodic parts, on MIDI channels 2-9 by default (a SysEx can set 1-8),
  rhythm on channel 10; 32 partials, a timbre takes 1-4.
- 128 preset timbres (not General MIDI), 64 user timbres by SysEx.
- Ignores RPN: the bend range is a patch parameter (0-24 semitones) set by
  SysEx to the part's patch temp area.
- CC7 volume, CC10 pan, CC1 modulation, CC64 hold, All Notes Off (CC123)
  and reset all controllers (CC121) work.
- Its display shows 20 characters sent by SysEx.

### The engine today

`amiga/i_audio_amiga.c` plays the remaster's WAV effects (Paula or AHI, a
mixer process at priority 10 that sleeps between buffers);
`FMOD_StartMusic` only logs "music is not played yet". Upstream played the
songs through FMOD with DOOMSND.DLS. The Sound menu has Sound Volume, Music
Volume and the port's Sound Output.

## 2. Proposal

```
game (S_StartMusic, volume, pause)          music process (priority 10, sleeps)
        |   commands through a port                 |
        +------------------------------------->  song reader (upstream's SMF
                                                   parsing and loop events)
                                                     |
                                                  device profile: program map,
                                                  channel map, RPN 0 -> SysEx,
                                                  CC7 x music volume
                                                     |
                                                  camd.library: PutMidi / PutSysEx
                                                     |  cluster "out.0"
                                                  driver "internal" (37.x) or mmp (40.x)
                                                     |  serial, 31,250 baud
                                                  MIDI interface -> MT-32
```

- **`amiga/music_camd.c`**, beside the effects mixer. A process of its own
  that sleeps on timer.device until the next event and never spins (the
  standing rule: no raised priority around waits; the mixer's priority 10
  while it sleeps is the precedent). It owns the MidiNode and the link.
- **Song reader:** upstream's SMF reading and Doom 64 loop events (from
  `i_audio.c`), merged over the song's tracks, with tempo changes.
- **Device profiles:** a table for each device: preset -> program (and, for
  the MT-32, the bend range by SysEx when a song sets RPN 0); channels
  moved to the MT-32's parts; the hits of MUSDONE/MUSFINAL as the profile
  says. Profiles: `MT-32`, `General MIDI` (SC-55 and the like), and
  `unchanged` (the WAD's bytes as they are, for a synth set up by hand).
- **Volume and state:** the Music Volume slider scales every CC7; pause and
  the menu, a new level or a quit send All Notes Off and reset controllers
  on every channel; the start resets the MT-32 and shows "DOOM 64" on its
  display.
- **Menu:** Sound > `Music: Off / MT-32 / General MIDI`; the cluster as a
  variable (`s_midicluster`, default `out.0`) for other setups.
- **Without camd.library or a listener** (MidiLinkConnected false): music
  off, one log line, the menu shows `Music: no MIDI`.

## 3. Steps

- **P0 probe** (a Shell tool, not the game): open camd.library, link to
  `out.0`, write "DOOM 64 CAMD OK" on the MT-32's display, play a chord on
  part 1, All Notes Off, close. The user watches and listens. It also tells
  whether the PiStorm's serial port carries MIDI at all.
- **P1** one song (MUSAMB01) in the game with a first MT-32 table, all ways
  out tested (level change, pause, quit, Ctrl-C).
- **P2** all songs, the menu, volume, MUSDONE/MUSFINAL's hits.
- **P3** the General MIDI table.
- **P4** (if wanted) user timbres on the MT-32, made to come closer to the
  DLS textures.

The other path the user named -- the DLS samples played in the effects
mixer -- would sound like the original; it is a separate concept.

## 4. Questions (each with a recommendation)

1. Devices: MT-32 and General MIDI tables, plus `unchanged`? Recommended:
   yes, MT-32 first.
2. MT-32 sounds: its preset timbres by a table, or user timbres by SysEx?
   Recommended: preset timbres first (P1-P2), user timbres as P4.
3. Choosing the table: I propose a first table from the DLS samples
   themselves (pitch, noise, length of each), and you adjust it by ear with
   an audition switch (a song with one program swapped). Recommended: yes.
4. The songs with more channels than the MT-32 has parts (MUSINTRO 9,
   MUSFINAL 10): merge channels that share a program, the rest to the
   nearest part. Recommended: yes.
5. The music process at priority 10, sleeping, like the mixer: fine under
   the no-raised-priority rule? Recommended: yes (it never spins).
6. The menu: `Music: Off / MT-32 / General MIDI` in Sound, the cluster only
   as a variable? Recommended: yes.
7. The MT-32's display: "DOOM 64" at the start, the level's name with each
   song? Recommended: "DOOM 64" only.
8. The readme's requirement: "camd.library 37.x (its built-in serial
   driver) or 40.x with a DEVS:midi driver". Recommended: both, said that
   way.
9. Serial trace and MIDI share the port: with music on, `Doom64Trace=1`
   writes to a file instead. Recommended: yes.
10. P0 on the PiStorm needs you at the MT-32: when?
