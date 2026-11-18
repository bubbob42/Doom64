# Concept: the music through Paula or AHI (DOOMSND.DLS played by the game)

Status: concept 2026-11-17, written onto branch `synth-s1` overnight (the
user, 2026-11-16: "continue implementing through the night"; the open
todo list's biggest item: "Music: the sound effects play, but the music
doesn't"). The questions below carry the recommendation taken; the user
reviews the branches.

The user, 2026-11-12: "For MIDI-sound, we'll use either CAMD library or
provide an alternate path using samples from other doom versions (or
both)". The camd path is built (docs/concept-midi-camd.md); this is the
other one, with the remaster's own samples: every player who has
DOOMSND.DLS (all of them) hears the music without an mt32-pi.

## What there is to play (MEASURED 2026-11-17, the GOG files)

DOOMSND.DLS: 33 waves, all 16-bit mono **22,050 Hz** (the effects mixer's
rate), 3.18 MB of samples; 54 instruments (programs 0..53, bank 0): 35
with 11 key-split regions, 2 with 4, 17 with 1; 410 regions, 376 looped
(forward), no velocity splits, region gain and fine tune 0 everywhere.
Articulation, instrument level only and without sources: EG1 attack
(instant .. 6 s), EG1 decay (always 5186 tc ~ 20 s, but no sustain level,
so the sustain is full and the decay never acts), EG1 release (0.5 .. 20
s), pan, LFO frequency (no LFO depth anywhere: no vibrato). No filter, no
EG2, no connections with sources.

The 24 songs (tools/midi_check.py's reference over 240 s each): note on/off
with velocities from 1 to 127 (a third below 32), CC7, CC10, CC64
(sustain pedal, three songs), RPN 0 (pitch-bend range 3..12 semitones) and
pitch bend (3,555 events; MUSAMB15/16 sweep with 1,502 each); no CC1,
CC11, CC91/93, aftertouch or SysEx. At most 16 notes held at once
(MUSINTRO); with releases of up to 20 s many more voices sound.

## What the game does

- **Options > Sound > Music: Built-in** (the cvar `s_midi` 3; the menu
  goes Off, Built-in, mt32-pi, General MIDI -- most players have no
  mt32-pi): the game reads DOOMSND.DLS (beside the WAD:
  its drawer, `Doom64Data`, the current directory) into memory of its own,
  and the effects mixer plays the songs with it -- through Paula or AHI,
  whichever plays the effects. Off frees it again.
- **The synthesizer** (`amiga/dls_synth.c`, integer only, the same code on
  the host for the tests):
  - a region per key from the program's instrument, the wave from its
    start, its loop repeated; pitch from the region's root key, the pitch
    wheel (RPN 0's range) and the wave's rate to the mixer's;
  - the volume envelope as FluidSynth plays the SoundFont made from the
    same file (that sounded right on the user's mt32-pi): attack linear in
    amplitude, release linear in decibels over 96 dB from where the note
    was, the sustain full;
  - loudness as the SoundFont's default modulators: velocity, CC7 and the
    instrument's attenuation as centibels (the concave curve: 40 log10
    (127/v) dB), pan from CC10 and the instrument (sine law); the sustain
    pedal holds released notes;
  - 24 voices; a new note with none free takes the quietest one in its
    release, else the oldest; a voice ends 60 dB below full;
  - linear interpolation between samples, as the effects; envelopes and
    volumes set every 32 frames (1.5 ms).
- **The sequencer** (`amiga/smf_seq.c`): the songs' tracks as upstream's
  sequencer and music_camd.c read them (each track on its own, the
  earliest tick first, ties to the lower track, Doom 64's loop events
  meta 0x7F `00 23` / `00 20`, the tempo from FF 51), in **samples**
  instead of microseconds: the mixer advances it by the frames it mixes,
  so every event lands on its sample -- the same on every machine.
- **The game's side**: a song is read from the WAD by the game's task and
  handed to the mixer; a new song or a stop releases the notes sounding;
  the pause and the menus hold the song and its voices (silence, nothing
  advances) and it goes on where it was; Music Volume scales the whole
  music, not each CC7.
- **The cost** is counted in the mixer (EClock): the log says how long the
  music took per buffer. On the A4000D's 68060 the voices cost CPU the
  renderer would otherwise have; it is measured before the default is
  decided.

## Questions, with the recommendation taken

1. Where the music plays: in the effects mixer (one process, one output,
   the effects and the music in one buffer). *Taken.*
2. Voices: 24, stealing the quietest releasing one. *Taken; changed if
   the A4000D's numbers ask for it.*
3. Interpolation: linear (as the effects). FluidSynth uses four points;
   linear costs a third of that. *Taken.*
4. No filter: FluidSynth applies the SoundFont's default "velocity to
   filter cutoff" modulator (down to ~6 kHz for the softest notes); the
   DLS itself has none, and the mixer runs at 22 kHz. No reverb or chorus
   (the songs send no CC91/93). *Taken.*
5. The default: Off until the cost on the A4000D is measured; then Built-in
   when DOOMSND.DLS is there, if it is cheap enough. *Taken: Built-in is
   the default since 2026-11-18 (the user, after the A4000D's numbers with
   `synth-s3`: about 7% in a level, 16% in the intro); without DOOMSND.DLS
   the music stays silent and the menu says "No DLS".*
6. Memory: DOOMSND.DLS whole (3.4 MB) while Built-in is chosen. *Taken.*
7. Level: the master volume set so the loudest song at Music Volume 100
   peaks about 3 dB below full scale on the host renders. *Taken.*

## Measured (2026-11-17)

- The PiStorm (Emu68), the normal start's MUSINTRO (24 voices): 404 us
  per 46 ms buffer on average (0.9%), 2.5 ms at most -- 780 us before the
  mix loop lost its per-sample checks. MAP01's song (4 voices): 116 us;
  the MAP01 camera tour without sync ran 111.4/112.4 frames a second
  without the music and 111.1/112.1 with it (the noise).
- FS-UAE (not a real 68060): MUSINTRO 2.05 ms, MUSAMB04 0.55 ms.
- The A4000D (68060/50, 2026-11-18, the normal start's intro and then the
  title, silent: Music and Sound Volume 0): 7629 us per buffer on average (16.5%),
  19858 us at most, 24 voices at most, 25.1 frames a second. MUSINTRO
  plays 12.3 voices on average in its first 45 s (the host's count), so
  about 30 cycles per voice and sample. The M68060 User's Manual
  (section 10) explains them: BFEXTU (the fraction) 6 cycles in the
  primary pipeline only, the index shifted right before its use as
  Xi.l*2 a 3-cycle stall, the base register 2 more, three MULS.L of 2.
  Hence `synth-s3` below.
- `synth-s3` on the A4000D (2026-11-18, `tools/hw/synth_bench_run.py`,
  SynthBench against SynthBench-C in turns, two rounds, 20 minutes after
  a reboot): MUSINTRO 45 s 11495/11585 us per buffer with the C loop
  (24.8%), 7298/7272 us with the 68060 loop (15.7%): -37%; MUSAMB10 60 s
  4470/4463 us (9.6%) against 2998/3072 us (6.6%): -33%. Every checksum
  the host's. The longest buffers (13-54 ms) jump in both programs alike
  (other tasks). SynthBench's C loop on MUSINTRO costs 1.5 times the
  game's figure above (11.5 against 7.6 ms) because that figure is two
  songs: the run's log has MUSINTRO and then MUSTITLE over its 1770
  buffers (82 s), and MUSTITLE plays 2.1 voices on average in its first
  40 s against MUSINTRO's 12.3 (the host's count). About 48 s of the one
  and 34 s of the other at SynthBench's cost per voice give 7.6 ms. So
  MUSINTRO alone: 24.8% of the A4000D with the C loop, 15.7% with the
  68060 loop; a level's song (MUSAMB10, 10 voices at most) 6.6%.
- Memory: DOOMSND.DLS and its tables 3.2 MB while Built-in is on; four
  on/off cycles leave nothing behind (FS-UAE MusicBuiltinCycle: the same
  free memory at the end as without music; the PiStorm: +786 KB against
  +785 KB, the tour's own). 4.5 minutes of music on the PiStorm: rc 0.
- Exactness: the game's music in FS-UAE byte for byte the host's render
  (AHI 22,050 Hz, Paula 22,168 Hz, MUSINTRO 45 s); the world hash of the
  intro unchanged against the reference of 2026-11-15.

## Steps (one branch each)

- `synth-s1`: this concept; `amiga/smf_seq.c` and `amiga/dls_synth.c`
  with a host harness: the sequencer's events against midi_check.py's
  reference for all 24 songs (order and content exact, times within a
  sample), every song rendered to a WAV, peaks, a comparison with
  FluidSynth's render of the converted SoundFont.
- `synth-s2`: in the game -- the mixer, the menu, loading DOOMSND.DLS,
  pause, volume, song changes; FS-UAE: a test aid writes the music the
  mixer made to a file, byte for byte the host's render of the same song;
  the cost per buffer in the log; the PiStorm (and the A4000D when the
  user frees it).
- `synth-s3`: the samples' loop for the 68060 (`Run` in
  `amiga/dls_synth.c`): the same arithmetic in inline assembly, scheduled
  by the manual's tables -- the fraction from MOVEQ/MOVE.W/LSR.W (both
  pipelines), the next sample's index computed long before its loads, one
  pointer through the buffer, the shifts in pairs, one product for both
  sides when the voice is in the middle (the intro: 72% of its voices;
  the levels' songs: almost none). About 17 cycles a sample instead of
  30 by the tables; the C stays the reference (the host). Exactness and
  time: `gmake synth-bench` (below).

## Tests

- `gmake synth-check`: the host build of both files; the sequencer against
  the reference, the renders, their peaks.
- `gmake synth-bench`: the host harness's `bench` mode -- the song rendered
  in the game's buffers of 1024 frames, only the synthesizer timed, an
  FNV-1a checksum of the clipped output -- built for the host and, with the
  game's code generation, for the Amiga (`build/synth/SynthBench`, copied
  to `dist/Test/`). The checksum must be the same everywhere (MUSINTRO 45 s
  `eb3240df`, with 16 voices `fbd11a28`, MUSAMB10 60 s `305220d2`); the
  time counts on the A4000D. `test/auto/SynthBench` runs it in FS-UAE; a
  `SynthBench-C` beside it (the harness built by hand with the synthesizer
  from before `synth-s3`) gives the old loop's time on the same machine.
- FS-UAE: the music dump of a level's song against the host render.
- By ear: the user (the WAVs from the host first, then the game).
