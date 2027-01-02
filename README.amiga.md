# Doom 64 for AmigaOS

Doom 64 EX+ (GNU GPL version 2 or later) for AmigaOS 3.x as a
`minigl.library` 29.1 client. Every GL call goes through the library's
dispatch interface (ABI 5), so the same program is meant to run on any
`minigl.library` 29.1: RadeonGL on a Radeon 9200 (R200) behind a PCI bridge,
PiStorm3D on a PiStorm's VideoCore.

The engine is Doom 64 EX+ as of commit `97f363c2` (5 June 2025), the last
state before its licence files were changed to id's non-commercial Doom
Source Licence; everything here is GPL. `README.upstream.md` is upstream's
own README (the PC versions); `README.md` is the overview.

Status: 1.1. Plays on real hardware -- an A4000D with
RadeonGL (Radeon 9200) and a PiStorm (Emu68) with PiStorm3D -- and in
FS-UAE on RadeonGL's null card. The remaster's sound effects play through
Paula or AHI; the music by default in the same mixer (Music: Built-in,
the game plays DOOMSND.DLS itself), or as MIDI through camd.library to an
mt32-pi playing the player's own DOOMSND.DLS made into a SoundFont, or to
a General MIDI module. A joystick or CD32 pad in the joystick port
(tested in FS-UAE with a made-up pad; a real one not yet). Not yet: the
remaster's demos (Nintendo 64 format), network play.

## Game data

The game itself is not part of this port. It needs the player's own copy of
the 2020 remaster of DOOM 64 (GOG, Steam or Epic). Three files from its
installation go beside the program:

    DOOM64.WAD     the game (15,103,212 bytes; MD5 0aaba212... or 654c57d1...)
    DOOMSND.DLS    the instrument bank (the music's SoundFont for an mt32-pi)
    Doom64.kpf     the remaster's package (the menus' texts)

The program looks for them in its own drawer, then in the drawer the
variable `Doom64Data` names, then in the current directory.

From the GOG installer on a Mac: `gmake gog-data` (needs `innoextract`,
`brew install innoextract`; `GOG=<setup_doom_64_...exe>` names the
installer, the default is the newest one in `~/Downloads`). It also copies
the four demo lumps out as files for tests. None of this is ever committed.

On the Amiga, without a PC: **GOGExtract** (`amiga/gogextract/`, installed
beside the game; the Installer offers it) unpacks the three files from
GOG's offline installer itself:

    GOGExtract [SETUP <setup_doom_64_...exe or its drawer>] [TO <drawer>] [GO] [QUIET] [SF2]
    GOGExtract DLS <DOOMSND.DLS> [TO <drawer>] [MT32PI AUTO|<address>]
    GOGExtract UPLOAD <zz_DOOMSND.SF2> [MT32PI AUTO|<address>] [USER ..] [PASS ..]

A ReAction window (the installer and the drawer with ASL pickers,
Extract, a fuel gauge with the file and the time left, Cancel/Stop); `GO`
starts at once and closes the window after a success (the Installer's
way), `QUIET` works in the Shell; without ReAction (3.1) it reports in a
console window. Return codes 0 done, 5 stopped, 10 not a usable
installer, 20 a failure (memory, disk). Each file is written as
`<name>.part` and renamed only when all three are complete and checked.
`SF2` also writes `zz_DOOMSND.SF2`, the mt32-pi's SoundFont of DOOMSND.DLS
(`gx_dls2sf2.c`, the conversion of `tools/dls2sf2.py` byte for byte, no
floating point: the sustain level's centibels come from a table of the
Python function's values); `DLS` makes only that, from a DLS already
there. The Installer asks (above NOVICE, when it brings the game's files)
whether the music plays on an mt32-pi and passes `SF2`, or runs `DLS`
after copying.

`MT32PI` uploads `zz_DOOMSND.SF2` to the mt32-pi's SD card through its
embedded FTP server (`gx_ftp.c`, docs/concept-mt32pi-upload.md): found by
its name `mt32-pi` through the resolver, else on the own /24 (port 21, 32
probes at a time, its greeting names it, QUIT before closing), or at the
address given; USER, PASS, TYPE I, CWD /SD/soundfonts, LIST (the same size
there: nothing sent), PASV + STOR paced to 32 KB/s in 4 KB pieces (mt32-pi
v0.12.1 MEASURED: an unpaced 3.2 MB STOR stalls at 1.83 MB, a paced one
completes in ~11 minutes), a piece not taken in 30 s ends it, LIST again
for the size, QUIT -- nothing else (a session with `LIST <path>` crashed
the real one). The window's group "The music on an mt32-pi": Make
zz_DOOMSND.SF2, Upload it to the mt32-pi at [address] [Find]; the gauge
shows the search and the upload with the time left. The Installer's second
question passes `MT32PI AUTO`. No sprintf in it: amiga.lib's takes `%d` as
16 bits (an address came out as "0.127.0.0:0").

The format, as GOG's DOOM 64 installer has it
(`setup_doom_64_20220523_(56385).exe`, 196,355,368 bytes): Inno Setup
data version 5.6.2 (Unicode); the offset table in the PE resource
RCDATA 11111; the headers in two LZMA1 blocks (2 MB dictionary) at
195,765,661; a GOG Galaxy installer, so the files are parts named by
their MD5 under `{tmp}`, the real name, the whole file's MD5 and the part
count in the first part's `before_install(...)`, each part's sizes in its
`after_install(...)`; every part zlib-deflated by GOG and stored by Inno
Setup without further compression, one chunk per part, not solid
(DOOM64.WAD one part, 9,734,220 -> 15,103,212 bytes; DOOMSND.DLS one;
Doom64.kpf three of up to 8 MB). GOGExtract reads the headers (LZMA SDK),
inflates the parts with its own streaming zlib decoder, checks each
part's Adler-32 and the whole file's MD5 (a part's SHA-1 where there is
no MD5), and also unpacks LZMA1/LZMA2 chunks, solid ones from their start.
Data versions 5.5.0 to 6.1.0, Unicode builds only. Memory: the headers'
2 MB dictionary while reading them, then about 100 KB.

`gmake gogextract-check` builds the same sources for the host
(`amiga/gogextract/host_main.c`) and compares its three files with
innoextract's, byte for byte; `test/auto/GOGExtractRun` runs the Amiga
program in FS-UAE (a copy of the installer in `dist/GOG/`, never
committed). `gmake gogextract-sf2check` compares the host build's
`zz_DOOMSND.SF2` with `tools/dls2sf2.py`'s; `test/auto/GOGExtractSF2` makes
it on the Amiga (`SF2` after unpacking, `DLS`, a file that is no DLS).
`tools/fake_mt32pi_ftp.py` answers as the mt32-pi's FTP server does (its
greeting, those commands, 502 for the rest, a slow STOR, `--stall-at`);
`gmake gogextract-ftpcheck` runs the host build against it (an upload byte
for byte, the same file again, the search through `GOGExtractScan`, a
stalled server given up); `test/auto/GOGExtractUpload` (the Shell modes)
and `GOGExtractUploadWin` (Find in the window, GO with MT32PI) run the
Amiga program against it on 127.0.0.1:2121 -- never the real mt32-pi.

## Requirements

- AmigaOS 3.1 or newer, a **68040 or 68060 with FPU** (the build is 68060
  code with single-precision FPU instructions a 68881/68882 does not have;
  it also runs on a PiStorm's Emu68, which reports a 68040)
- `minigl.library` 29.1 (dispatch ABI 5): RadeonGL 0.11 or newer, or
  PiStorm3D. RadeonGL 0.12 adds tear-free sync without the torn top
  wedge; 0.13 adds GL_ARB_multitexture, and Doom 64 then lights the world
  with a second texture unit as on the PC (one small env texture per light
  colour, no mid-frame texture updates: 48 fps against 42 with upstream's
  update on the A4000D); 0.17 takes GL_MIRRORED_REPEAT, which the port
  probes per context (`amiga_mirror_wrap`; GL_REPEAT before)
- Sound: Paula (the default) or AHI (unit 0)

## Running

    Doom64                         the game, 640 x 480 on a screen of its own
    Doom64 -window                 in a window on the Workbench
    Doom64 -width 320 -height 240  another size
    Doom64 -warp 1 -skill 3        straight into MAP01
    Doom64 -nosound                no sound
    Doom64 -ahi / -paula           sound through AHI / Paula for this run
                                   (the cvar s_driver keeps the choice;
                                   Options > Sound > Sound Output switches
                                   it while the game runs)

Ctrl-C or the window's close gadget end it cleanly (the configuration is
saved).

From the Workbench, the program's icon (by Martin "Mason" Merz, like the
drawer's) starts it with the defaults; the log opens in a window of its
own, which stays open after the game until it is closed.

Options > Video has the Amiga's settings in GLQuake's layout: Screen Mode
(Enter lists the library's modes; on the PiStorm's own present, the
display's 32-bit modes), Screen Depth (16 or 32 bit) and Display Sync (Off,
ScrollVPort, VSync, Steady, ChangeScreenBuffer, each with its cost: the two
three-buffer ways as GLQuake for R200 offers them, handed to RadeonGL as
the variable RadeonGLFlip, `pan` or `csb`, set local to Doom 64; cvar
`v_flip`). Measured with 1.1 on the A4000D with RadeonGL 0.81 (the MAP01
tour, 640 x 480, 60 Hz, two runs each, 2 January 2027): Off 59.7 fps,
ScrollVPort 53.7 (no tearing: the best choice from 0.14 on), VSync 50.6,
Steady 34.5, ChangeScreenBuffer 20.1. Every change counts at once.
A new mode, depth, three buffers or the window toggle open the screen anew
after the frame: the GL context is deleted and a new one made
(minigl.library stays open), the engine's textures are uploaded again as
they are next drawn, and a mode that does not open falls back to the one
that ran; in a level its textures are then uploaded again at once
(R_PrecacheLevel, as at the level's start: decoded in the frames instead,
they cost the next 10-15 s of play a third of the frame rate). Measured:
the screen 0.17-0.22 s on the PiStorm, 0.23-0.25 s on the A4000D, the
textures ~0.45 s more on the PiStorm, ~5.6 s on the A4000D (its 68060
decodes the remaster's PNGs). The log has `[mem]` lines: memory in
use at the start, the level, a screen change and `-quitafter` -- the
whole system's AvailMem since the start, the library's allocations
included (A4000D: about 33 MB in a level, 38 MB with RadeonGL 0.81 and
three buffers, 41 in MAP37, 36.5 MB in the intro with the
built-in music's 3.1 MB bank; PiStorm: about 70 MB, PiStorm3D's own
buffers included). Over many restarts of a level it stays flat with
RadeonGL (`test/auto/MemCreep`); the PiStorm's small growth (~1 KB a
restart after the first few) is PiStorm3D's.

Display sync (no tearing by default):

    v_vsync 1      sync on (default); 0 off (fastest, tears); 2 each frame
                   waits until it is shown (whole refreshes: steady, slower)
    v_buffers 3    buffers asked of the library (1-3); 3 is the default
    v_flip pan     with 3: RadeonGL pans (ScrollVPort, the default) or
                   flips with ChangeScreenBuffer (csb)
    v_panflip 1    PiStorm3D: Doom 64 presents by itself (see below)

Set them for one run with `-setvars v_vsync 0 v_buffers 2`. ScrollVPort is
the default since 0.3 (the fastest without tearing, see Options > Video
above); with RadeonGL 0.13 the panning is slower, VSync then the
faster tear-free choice. On RadeonGL
0.12 the copy waits for the beam (0.11 leaves a torn wedge at the top);
measured on the A4000D (`-tour`): off 47.2 fps, sync 44.7, three buffers
41.9, `v_vsync 2` 28.8. PiStorm3D 30 cannot sync on VideoCore.card 1.5, the
newest there is: it draws straight into the screen on display. There Doom
64 renders into a bitmap of its own, copies each frame into the hidden half
of a screen twice as tall and pans the display onto it
(`amiga/panflip_amiga.c`): 58-59 fps on a 60 Hz output, no tearing. While
Intuition's pointer is shown it does not pan but copies into the half on
display: VideoCore.card 1.5's hardware pointer stays in the screen while
the view jumps, and it flickered across the screen. Since 1.0 Doom 64's
own screen shows no pointer at all (no menu mouse: Show Cursor and Cursor
Scale are out of Options > Setup, `m_menumouse` stays 0), so it pans
throughout; only a window on the Workbench shows the pointer outside play. Where
Picasso96API.library is there the screen opens without the mouse sprite
(P96SA_NoSprite) -- the card's pointer ignored the blank pointer while
playing -- and then pans in the menus too. Its mode is the display
database's BGRA32 mode of exactly that size (BestModeID found none of the
big ones on VideoCore.card 1.5): 1280 x 720 about 57 fps, 1920 x 1080 about
30 on a PiStorm CM4 (MAP01's start). The
pan waits by spinning the CPU, and now and then it misses a blank: that
frame shows twice. `test/amiga/vblank.c`, `flipprobe.c` and `panprobe.c`
measure what a machine offers (WaitTOF, ChangeScreenBuffer, ScrollVPort).

Loading screen (`amiga/loadscreen_amiga.c`): from the moment the screen
opens until the first picture, and for every level load longer than 0.3 s,
the step being done, a bar (the share done where it is known) and the time,
drawn with GL and the ROM's topaz 8; the steps' times go to the log as
`[load]` lines. `Doom64Tune=o` turns it off. At the start the sizes of all
textures, pictures and sprites come from their PNG headers instead of
decoding every picture (`Doom64Tune=d` decodes, as upstream), and their
1471 lumps (4.5 MB) are read from the WAD in nine large reads instead of
one seek and read each, into the zone's cache as before (`Doom64Tune=r`:
lump by lump; `Doom64Tune=K` compares them): the start on the A4000D
12.8 s -> 4.7 s, on the PiStorm 2.3 s -> 1.0 s.

A level's load (the intro, MAP33, on the A4000D: 9.3 s -> 6.0 s): the PNG
reader inflates with zlib 1.3.1 instead of stb_image (`Doom64Tune=z`: stb;
a stream zlib refuses goes to stb), keeps its buffers from picture to
picture and inflates into one of the known size (`Doom64Tune=m`: a buffer
of each per picture), and copies a
palette picture with alpha a longword a pixel; the loading screen counts
the textures and the sprites as two steps. The precache adds projectiles,
puffs and blood, and the other palettes of the things present (the
intro's load on the A4000D 1.5 s longer, its first 10 s at 15.0 instead of
13.2 fps; `Doom64Tune=x`: palette 0 only, the others decoded in play).

Sprites in batches (`src/engine/r_drawlist.c`): a sprite joins the last
draw of the same texture, palette, light and state when its screen rectangle
overlaps none of the sprites drawn after that draw began -- blended without
depth writes, sprites that do not meet give the same picture in either
order (MAP33: 75 sprite draws a frame -> 43; A4000D +3%). `Doom64Tune=s`: a
draw a sprite, as upstream.

The game logic (MAP33 on the A4000D, the samples under `P_Ticker`: 17% of
the frame, about 10 ms; the sight walk is now 30% of it) keeps upstream's
results tic for tic; two speed-ups took it from 12.6 to 10.0 ms a frame
(16.5 -> 17.4 fps; same binary, ABBA, 2026-11-15):

- Kept small blocks (`src/engine/z_zone.c`): libnix's malloc tries exec's
  `Allocate()` on each of its memory headers in turn and free looks for
  the header that holds the block -- with a level's ~38 MB in blocks, the
  things spawned and removed in play cost 12% of the game logic. A freed
  block of play (a mobj, a thinker, a frame's `Z_Alloca`) goes onto its
  size's list, and a Z_Malloc of that size takes it back (1,140 of the
  1,180 allocations in 20 s of the intro). `Doom64Tune=Z`: every block
  malloc'd and freed.
- `R_PointOnSide` (`src/engine/r_main.c`): one factor of each product is
  a whole number, so `Amiga_FixedMulInt` gives `FixedMul`'s result from two
  32-bit products instead of four 16-bit ones and the sign corrections
  (`test/host/fixed_test.c` checks every whole number against upstream's
  64-bit formula); `R_PointInSubsector` walks the nodes with the test
  inlined. Also in the renderer's BSP walk. `Doom64Tune=n`: upstream's.

Both were checked with the world hash below (the same 12 hashes in 600
tics of the intro as before), the side test also with a frozen frame (the
same picture), and a deliberately changed build (a map unit more in
`P_AproxDistance`) changed the hashes.

Music (`amiga/music_camd.c`, docs/concept-midi-camd.md): the 24 songs
between `DM_START` and `DM_END` go out as MIDI through camd.library, to an
mt32-pi playing the player's own DOOMSND.DLS converted to a SoundFont by
`tools/dls2sf2.py` (54 presets, 33 waves; envelopes, pan, key zones, root
keys and loops carry over one for one). Options > Sound > Music (cvar
`s_midi`): a process of its own (priority 10, sleeping on timer.device)
sends the SoundFont `s_midisoundfont` (`F0 7D 02 nn F7`), 4 s later
SoundFont mode (`F0 7D 03 01 F7`) and the songs unchanged except CC7 x
Music Volume (in mt32-pi v0.12.1's source the font command loads the file
at once, or nothing when it is loaded already, and the mode command loads
nothing; 4 s after the font played clean on the user's mt32-pi); pause and menus put every channel's CC7 to 0 and hold
the song; a new song or the end sends All Notes Off and reset controllers,
the end MT-32 mode again. The tracks play as upstream's sequencer reads
them (each with Doom 64's loop events: meta 0x7F `00 23` / `00 20`).
Upstream numbers songs two ways (MAPINFO from `DM_START`, the code by the
sound enum); both are taken. `test/auto/MusicCamd` (MAP01) and
`MusicCamdTitle` (MAP33: MUSINTRO, then MUSFINAL with its loops) capture
the serial port (`SERIAL_RAW=1 gmake autotest T=...`, camd.library 37.x in
`dist/Libs/camd`), and `tools/midi_check.py` compares the bytes with the
songs played by a reference: identical, timing within 23 ms in FS-UAE.
`-config <file>` now reads that file (upstream set the name and read
config.cfg all the same).

Music: Built-in (`amiga/music_dls.c`, `amiga/dls_synth.c`,
`amiga/smf_seq.c`, docs/concept-dls-synth.md; `s_midi` 3): DOOMSND.DLS
read whole and played in the effects mixer -- 24 voices, FluidSynth's
volume envelope and default modulators as for the converted SoundFont,
linear interpolation, envelopes every 32 frames; the sequencer in samples
inside the mixer. Integer only with the curves from `amiga/synth_tables.h`,
so the game and the host give the same bytes: `gmake synth-check` checks
the sequencer against `tools/midi_check.py`'s reference for all 24 songs
and renders them; FS-UAE's `MusicBuiltin` (AHI 22,050 Hz and Paula
22,168 Hz, MUSAMB04) and `MusicBuiltinIntro` (MUSINTRO, 24 voices) dump
the game's music (`Doom64MusicDump`), byte for byte the host's render
(`tools/synth_dump_check.py`). Against FluidSynth 2.6.2's render of the
SoundFont: the 100 ms loudness curves correlate at 0.996-1.000.

General MIDI (`s_midi 2`): GM System On, 100 ms later the songs, their
program changes through `gm_program` in `music_camd.c` -- a FIRST table
from the 33 samples themselves (length, loop, attack, zero crossings,
periodicity and where the songs use each preset; pads, FX, strings,
choirs, timpani, toms, taiko, bells, reverse cymbal for the 6.7 s swell),
not yet chosen by ear. `tools/midi_udp.py <WAD> <SONG> --gm` plays a song
so on an mt32-pi's GeneralUser GS from the host over its UDP MIDI (port
1999), `--font N` with the converted SoundFont; it changes nothing on the
mt32-pi. `test/auto/MusicCamdGM` with `midi_check.py --gm` (the table read
from the C source): identical. `test/auto/MusicPause` opens the pause menu
for 6 s during MAP01 (`midi_check.py --pause`): every CC7 to 0, nothing
sent during it, each channel's volume back as the song left it, the song
on as the reference; the times after a menu or a level start can be
~65 ms later per stall in FS-UAE (its emulated clock against the host's;
the order is exact). `test/auto/MusicSwitch` switches the device while
the game runs with the test aid `Doom64MidiAt=300:1,1500:2,2400:0` (s_midi
at level tics, as the menu sets it; the menu's fades swallow keys when
FS-UAE runs slowly): the mt32-pi session, its end (notes off, MT-32
mode), a General MIDI session with the current song from its start, its
end -- `midi_check.py --switch`: both songs as the reference. It found
that another device while one played kept the old session; a different
s_midi now ends the process and starts it again.

Test aids: `Doom64Phases=1` times the frame's phases with the EClock (the
game between frames, the view's setup, the BSP walk, walls, flats, the
sprites' setup and drawing, the rest, the swap) and prints their means at
`-quitafter`. `Doom64FreezeAt=N` stops the world at game tic N while the
frames go on, so a frame of two builds or switches shows the same scene:
the pictures r200view renders from their RadeonGL dumps compare pixel for
pixel (the dump files themselves do not: they hold heap addresses that
differ from run to run). `Doom64WorldHash=N` hashes the world after every tic -- every
thing's place, momentum, state, health and target, the sectors' heights,
lights and offsets, the sides' textures, the players, the random indices
-- chained from tic to tic, and prints it every N tics: a game-logic
change meant to keep upstream's behaviour must print the same lines
(`test/auto/LevelHash`: the intro, 600 tics; the hash costs about 1.5 ms
a tic on the A4000D, so time without it). `-quitafter N` quits after N game tics; the variable
`Doom64Shot=N` writes frame N to `Doom64Shot-N.ppm`;
`Doom64Shot=N[,M...]` writes those frames as PPM files (read back by the
library), `Doom64ShotMenu=1` a frame 15 frames after each time a menu opens
(`DSHOT`, `DSHOTMENU` in the hardware runner);
`Doom64Restart=f,w,h[,f,w,h...]` opens the screen anew in w x h at frame f
(the menu's live mode change; `DRESTART` in the hardware runner); `Doom64Trace=1` copies
the log and level/frame marks to the serial port (it works with
multitasking stopped); `Doom64Trace=RAM:Doom64.trace` (a path) writes them
into that file instead, line by line, readable while Doom 64 runs -- a
Shell's redirection keeps its file locked until the program ends.

Speed-ups that keep upstream's results each have a switch back to
upstream's code in the variable `Doom64Tune` (letters, for A/B runs in one
binary): `S` the sight check (an iterative BSP walk with the trace in
registers), `R` the same walk on the level's own nodes and segs instead
of compact copies made at level setup (a node in one cache line, a seg's
line and vertices in 20 bytes in seg order: +1.7% on the A4000D), `H`
the light fade-in (upstream converts every light colour to HSV on each of
its 100 tics; now once per colour, about +3% during the fade-in), `N` the HUD numbers (one Draw_BigText per number, not one per
digit), `I` the frame interpolation (no FixedMul where tic and frame agree),
`B` the floor/ceiling tests (eye height first; the ceiling's test on the
floor's vertices), `O` the PNG decoder (row filters chosen once per row,
the tone curve as a table, 8-bit pictures without the per-sample switch:
a level's textures load in 0.45 s instead of 1.85 s on the PiStorm, 5.4 s
instead of 7.0 s on the A4000D; decoded PNG lumps stay cached while more
than 32 MB of fast RAM is free). `U` the level-restart melt as upstream draws it (it
reads the whole screen back after each of its 80 steps: melt and fade
101 s on the A4000D; the port computes the smear from one capture, drawn
as copies over the picture unshifted, stepped by the clock: 5.7 s there;
`Doom64MeltCopies=n` sets the number of copies, otherwise as many as fit
the drawing of six full screens at 1920 x 1080 on PiStorm3D or 640 x 480
elsewhere, 6 to 24). `A` throws a level's textures away and loads them
again when the same map restarts (Restart Level, or Use after dying;
5.4 s on the A4000D, 0.45 s on the PiStorm; the port keeps them). `Q`
copies the wipes' capture at the padded texture size, as upstream (the
port copies only the picture; on PiStorm3D it reads the frame from its
own bitmap and keeps the capture texture: PiStorm3D reads a NULL
`glTexImage2D` from address 0 -- 16.9 s before a melt at 1920 x 1080 --
and does not free a deleted texture's memory). `T` makes
`Doom64Profile` cover a level's texture upload instead of its frames. `K`
runs upstream's sight check, floor/ceiling tests, PNG decoding and light
colour conversion beside the new ones and prints how often they differ at
`-quitafter` (0 in 50,000 sight checks and 129,000 subsectors on the
PiStorm, MAP01 and MAP04 with `-tour`; 0 in 16,000 sight checks on the
compact copies and 14,280 light colours on the A4000D; deliberately broken
builds showed 2,266 and 204). `M`
takes PiStorm3D's GL_MGL_ARB_multitexture as GL_ARB_multitexture (the path
RadeonGL's next release opens; PiStorm3D draws it dark).

Profiling: `Doom64Profile=<file>` samples the game task's program counter
every 5 ms from the first frame of a level until `-quitafter` ends the run
(RadeonGL's PC sampler, `../RadeonGL/glsmoke/pcprof.c`);
`Doom64ProfileLongs=n` (64..512) keeps more of the stack per sample, so
library time can be traced back to the game function that called it. On
the host:

    python3 tools/prof_report.py <file> <the Doom64 that ran> \
        --progsyms <its build/Doom64.syms> [--libfuncs <minigl function list>]

shows the split (game, library, outside, waiting), the hot functions, the
library time by calling game function, and inclusive times. The sampler
costs a few percent, so time a run without it. `tools/hw/doom64_run.py`
with `DPROF=1` does all of it on a real Amiga.

## Building

    gmake              dist/Doom64/Doom64 (and GOGExtract, the test aids)
    gmake gog-data     the player's game files into dist/Doom64
    gmake gogextract   dist/Doom64/GOGExtract
    gmake gogextract-check  GOGExtract's unpacker on the host against
                       innoextract, byte for byte (GOG=<installer>)
    gmake gogextract-sf2check  GOGExtract's zz_DOOMSND.SF2 on the host
                       against tools/dls2sf2.py's, byte for byte
    gmake gogextract-ftpcheck  GOGExtract's upload on the host against
                       tools/fake_mt32pi_ftp.py
    gmake autotest T=LevelNull   FS-UAE: MAP01 on RadeonGL's null card
    gmake autotest T=LevelProf   FS-UAE: the same, profiled
    gmake autotest T=LevelFlats  FS-UAE: the faster flats against upstream's,
                                 byte for byte (Doom64Tune=V)
    gmake autotest T=WbStart     FS-UAE: from its icon, as a double-click
                                 starts it; the settings saved at the quit
    gmake autotest T=MenuBindings  FS-UAE: the Bindings page (render the
                                 frame with RadeonGL's r200view)
    gmake autotest T=WipeDump    FS-UAE: Restart Level, a frame of the melt
                                 dumped (two passes: the first finds it)
    gmake autotest T=RestartMenu FS-UAE: Restart Level, then the menu
    gmake autotest T=LoadScreen  FS-UAE: the loading screen, a frame dumped
    gmake autotest T=LevelTitle  FS-UAE: MAP33 (the intro), profiled
    gmake autotest T=LevelTitleK FS-UAE: MAP33 with every exact speed-up
                                 compared with upstream's code (all 0)
    gmake autotest T=InstallRun  FS-UAE: the Installer at NOVICE and AVERAGE,
                                 then the installed game and its guide
    gmake autotest T=GOGExtractRun  FS-UAE: GOGExtract on GOG's installer
                                 (a copy in dist/GOG/): Shell, window, stop,
                                 errors
    gmake autotest T=InstallGOG  FS-UAE: the Installer's GOG choice (a copy
                                 of the installer in dist/Release/), the
                                 mt32-pi question answered Yes
    gmake autotest T=GOGExtractSF2  FS-UAE: GOGExtract's SF2 and DLS
    SERIAL_RAW=1 gmake autotest T=MusicCamd  FS-UAE: the MIDI music on the
                                 serial port (tools/midi_check.py)
    gmake release-drawer         the package drawer as DEV:Release/Doom64
    gmake release-archive        release/Doom64.lha and its Aminet readme
                                 (commit first: the Source drawer is HEAD)
    gmake clean

Needs `m68k-amigaos-gcc` (libnix) and, beside this repository, RadeonGL's
`sdk/minigl-29.1` and `sdk/ahi`. `tools/hw/doom64_run.py` runs a level on a
real Amiga through AmiAgent (default the PiStorm).

## What the port changes

SDL3, FMOD and libpng are replaced by a small Amiga layer in `amiga/`; shim
headers named `SDL.h`, `SDL_opengl.h` and so on (`amiga/include/`) let the
engine compile as it is. Changes inside the engine are marked
`DOOM64_AMIGA`.

| File | Replaces | Does |
|---|---|---|
| `amiga/main_amiga.c` | | FPU check, a 1 MB stack of its own, one way out (`exit` closes GL first), Ctrl-C, numbers in the C locale |
| `amiga/i_video_amiga.c` | `i_video.c` | the MiniGL context: a screen or a window, size fallbacks, frame shots |
| `amiga/i_input_amiga.c` | `i_sdlinput.c` | keyboard (the user's keymap for the main block), mouse (deltas while playing), wheel, Ctrl-C |
| `amiga/i_joy_amiga.c` | `i_xinput.c` | a joystick or CD32 pad in port 1 through lowlevel.library, as the engine's gamepad buttons (docs/concept-joystick.md) |
| `amiga/i_audio_amiga.c` | `i_audio.c`, `i_fmod_sfx.c` | the remaster's WAV effects mixed in a process of its own, to Paula or AHI (the built-in music mixed into the same buffers) |
| `amiga/music_camd.c` | `i_audio.c` (FluidSynth) | the music's hub (Options > Sound > Music, `s_midi`): MIDI through camd.library to an mt32-pi or a General MIDI module (docs/concept-midi-camd.md) |
| `amiga/music_dls.c`, `amiga/dls_synth.c`, `amiga/smf_seq.c` | | Music: Built-in -- DOOMSND.DLS played in the effects mixer, the songs in samples (docs/concept-dls-synth.md; `gmake synth-check`) |
| `amiga/i_png_amiga.c` | `i_png.c` | PNG lumps without libpng (zlib's inflate, stb_image's as a fallback), byte-order safe |
| `amiga/gl_proc_amiga.c` | | extension entry points from minigl.library |
| `amiga/sys_amiga.c`, `amiga/libgcc64.c` | | clock, sleep; the 64-bit helpers `-m68060` needs |
| `amiga/include/fixed_amiga.h` | | exact 16.16 multiply/divide without 64-bit instructions (`test/host/fixed_test.c`) |

Engine fixes, all marked:
- byte order: the map WAD's nested directory, sector/sidedef texture keys,
  linedef flags and specials, light tags, the leaf walk, the blockmap (whose
  upstream loop never ran), colours stored as bytes, light colours written
  through byte fields, `int` table writes into `short` fields;
- `FindExtension` looped forever on a name found inside a longer one
  (minigl.library's `GL_MGL_ARB_multitexture`);
- `GL_GetBool` passed a byte where MiniGL writes a 4-byte `GLboolean`;
- `I_Warning` no longer draws forever once GL is up;
- with RadeonGL the level's walls and flats stay on the card
  (`amiga/worldstat_amiga.c`, cvar `r_cardworld`): made at the level's load by
  the engine's own functions, with the lights the fade-in ends at; a frame
  sends the indices of what is visible. What looks different from then (a
  moving floor, a flickering light, a switched texture) goes the old way.
  A4000D, 640 x 480, no sync, off and on: MAP01's tour 48.1 and 55.3 fps, its
  start view 26.8 and 38.1. `Doom64Tune=u` turns it off, `=y` makes every piece
  the old way as well and compares them, `=f` changes the brightness at tic 200
  (a new set is made in play);
- a monster's sight check is made when its answer is read, not in every tic
  (`p_sight.c`, Amiga_SightPay; `Doom64Tune=e`: upstream's way): MAP37's tour
  11.9 and, with the fields of `mobj_t` that every tic reads side by side,
  52.1 fps. The world hash is the same; `Doom64WorldHash=1000000+N` hashes
  only every Nth tic, so that answers stay open from tic to tic;
- the texture combiners stay off (`r_texturecombiner` 0; GL_Init sets it,
  an older `config.cfg` or `-setvars` cannot turn it on). With
  GL_ARB_multitexture the picture is the same either way, but they cost the
  A4000D a quarter of its speed (RadeonGL 0.81, the MAP01 tour 640 x 480:
  37.7 fps with them, 49.2 without, four runs each); without it (PiStorm3D
  31.0 has combiners but names only `GL_MGL_ARB_multitexture`) the unit that
  multiplies the vertex light in is missing and levels lose their light.
  `Doom64Tune=b` takes upstream's path (with multitexture only);
- the UI graphics of `doom64ex-plus.wad` (console font, menu cursor, gamepad
  buttons) are optional: that WAD holds game data and is not shipped;
- the small font (`Draw_Text`: the Bindings page, the menus' small texts,
  the console without `CONFONT`) takes its glyph rows from the texture's
  height: the remaster's `SFONT` is 256 x 64, EX+'s own 256 x 16, and with
  upstream's halves the letters came from an empty band
  (`test/auto/MenuBindings`);
- `G_ExecuteFile` closes `config.cfg` after reading it: left open, its lock
  made the save at the quit fail on AmigaDOS, so no setting was ever kept
  (`test/auto/WbStart`);
- the wipes reset the texture caches when they end: they bind their own
  texture past `GL_BindGfxTexture`'s cache, so a menu opened right after a
  restart (an Esc pressed during the melt) drew its letters from the deleted
  wipe texture -- red slivers on black (A4000D, `DSHOTMENU`).

## Credits

- Samuel "Kaiser" Villarreal: Doom 64 EX; Adam "Gibbon" Bilbrough and
  contributors: Doom 64 EX+; id Software: the Doom source.
- **Frank Wille**: the Paula sound driver (`amiga/snd_paula.c`, adapted)
  and its audio interrupt (`amiga/snd_int68k_gas.s`, unchanged), from his
  Amiga port of Quake; the interrupt with changes by Matt Hey.
- **Martin "Mason" Merz**: the program and drawer icons (`amiga/icons/`),
  drawn for this port.
- Jean-loup Gailly and Mark Adler: zlib 1.3.1's inflate
  (`amiga/thirdparty/zlib/`, unchanged, zlib licence), the PNG reader's
  decoder.
- Sean Barrett: stb_image (`amiga/thirdparty/`), the inflate zlib falls back
  to.
- Igor Pavlov: the LZMA SDK 26.06 decoder (`amiga/gogextract/lzma/`,
  unchanged but for line ends), public domain; GOGExtract reads the Inno
  Setup format as Daniel Scharrer's innoextract (zlib licence) reads it.

## Licence

GNU General Public License version 2 or later (`COPYING`). zlib is under
the zlib licence; stb_image is public domain or MIT; the LZMA SDK is public
domain.

## Made with AI

This port was made with the help of AI. Claude, an AI model by Anthropic,
wrote the Amiga layer, the changes, the tests and this documentation.
