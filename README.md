# Doom 64 for AmigaOS

DOOM 64, the 1997 Doom for the Nintendo 64, as its 2020 remaster brought it
back -- in 3D on an Amiga. This is [Doom 64 EX+](https://github.com/atsb/Doom64EX-Plus),
the PC engine for the remaster's data, ported to AmigaOS 3.x as a
`minigl.library` 29.1 program: the same binary runs with
[RadeonGL](https://aminet.net/package/driver/video/RadeonGL) on an R200
Radeon and with [PiStorm3D](https://github.com/SteffenHaeuser/MiniGL_Library_68k)
on a PiStorm.

**Download:** [Aminet](https://aminet.net/package/game/shoot/Doom64) or
[GitHub Releases](https://github.com/bubbob42/Doom64/releases) (version 1.1).

**The game is not included.** Doom 64 plays the files of your own copy of
the 2020 remaster of DOOM 64 (GOG, Steam or Epic): `DOOM64.WAD`,
`DOOMSND.DLS` and `Doom64.kpf` from its installation drawer. Without a PC,
the included GOGExtract unpacks them on the Amiga straight from GOG's
offline installer (`setup_doom_64_*.exe`).

## Features

- One program for both: RadeonGL (Radeon 8500 to 9250) and PiStorm3D
  (PiStorm with a Raspberry Pi 4 or CM4)
- Screen mode, depth (16 or 32 bit) and display sync change from the menu
  at once, up to 1920 x 1080; tear-free by default
- Sound through Paula (the default) or AHI, with the remaster's own effects
- Music played by the game itself from the remaster's `DOOMSND.DLS`, or as
  MIDI through camd.library to an mt32-pi or a General MIDI module
- A joystick or CD32 pad in the joystick port
- An Installer that takes the game's files straight from GOG's installer
  (GOGExtract, checked against the installer's checksums) and, if you
  like, makes the mt32-pi's SoundFont from `DOOMSND.DLS` and uploads it
- A loading screen while the game starts and a level loads
- An AmigaGuide manual (`guide/Doom64.guide`)

## Requirements

- AmigaOS 3.1 or newer; a 68040 or 68060 with FPU (the program is 68060
  code; it also runs on a PiStorm's Emu68)
- `minigl.library` 29.1 (dispatch ABI 5): RadeonGL 0.11 or later (0.17
  or later recommended) for a Radeon 8500, 9000, 9100, 9200 or 9250, or
  PiStorm3D 30.0 or later on a PiStorm
- 38 to 41 MB of fast memory, 3.5 MB more for the built-in music (a
  PiStorm uses about 70 MB)
- The remaster's `DOOM64.WAD`, `DOOMSND.DLS` and `Doom64.kpf`, or GOG's
  offline installer of it (GOGExtract's window needs ReAction, AmigaOS
  3.5 or newer; on 3.1 it works from the Shell; about 46 MB free on the
  disk)

## Installation

Copy the remaster's three files -- or GOG's offline installer,
`setup_doom_64_*.exe` -- to the Amiga, then double-click **Install** in
the Doom64 drawer. The Installer asks where Doom 64 goes, copies the
program and the manual, unpacks the game's files from GOG's installer or
copies them from a drawer you choose, and says at the end whether a
`minigl.library` is installed and what is still missing.

## Playing

Double-click **Doom64**: it opens a 640 x 480 screen of its own. From a
Shell:

    Doom64                         the game, 640 x 480 on a screen of its own
    Doom64 -window                 in a window on the Workbench screen
    Doom64 -width 1280 -height 720 another size
    Doom64 -warp 1 -skill 3        straight into MAP01
    Doom64 -nosound                no sound
    Doom64 -ahi / -paula           sound through AHI / Paula
    Doom64 -setvars v_vsync 0      a setting for this run (here: no sync)

Ctrl-C, Quit Game in the menu, or the window's close gadget end it
cleanly; the settings are saved. The manual has the keys, the joystick,
the video options and the music.

## Speed

Frames a second in MAP01, without sync and without sound (version 1.1,
measured on 2 January 2027):

| Machine | Present | Tour 640x480 | Start 640x480 | Start 1280x720 | Start 1920x1080 |
|---|---|---:|---:|---:|---:|
| A1200 + PiStorm CM4, PiStorm3D 31.0, 32 bit | Doom 64's own (default) | 109 | 107 | 79 | 42 |
| A1200 + PiStorm CM4, PiStorm3D 31.0, 32 bit | the library's (`v_panflip 0`, tears) | 126 | 100 | 88 | 52 |
| A4000D, 68060/50 + Radeon 9200, RadeonGL 0.81, 16 bit | Display Sync: Off | 60 | 40 | - | - |

*Tour* is the average of a camera tour through the level; *Start* is the
starting position, looking into the great hall -- almost three times the
geometry of the tour's average. On RadeonGL the walls and floors stay on
the card, and the 68060 only says which of them are visible.

With sync on (the default) the PiStorm shows every frame without tearing
in step with the display: up to 59 frames a second at 60 Hz, about 30 at
1920 x 1080. On the A4000D the default (ScrollVPort, no tearing) gives 54
in the tour, and 50 on MAP37, the level with the most walls and 734
things in it. The other Display Sync modes in the tour there: VSync 51,
Steady 35, ChangeScreenBuffer 20.

## Known limits

- The built-in music costs processor time: on a 68060/50 about 7% in a
  level, 16% in the intro (Options > Sound > Music: Off saves it).
- The remaster's demos (Nintendo 64 format) are not played.
- Joysticks and pads only in the joystick port, as a digital stick; no
  network play.
- General MIDI: the remaster's sounds are replaced by a first, not yet
  tuned choice of GM instruments; an mt32-pi with the SoundFont comes
  closer.
- RadeonGL before 0.17 has no mirrored texture repeat: such walls repeat
  their texture.

## The original

This port is based on **Doom 64 EX+** by Adam "Gibbon" Bilbrough and
contributors ([github.com/atsb/Doom64EX-Plus](https://github.com/atsb/Doom64EX-Plus)),
the continuation of Samuel "Kaiser" Villarreal's **Doom 64 EX**
([github.com/svkaiser/Doom64EX](https://github.com/svkaiser/Doom64EX)).
The engine here is Doom 64 EX+ as of commit
[`97f363c2`](https://github.com/atsb/Doom64EX-Plus/commit/97f363c2f456e53769a41dce4f68db3d2ece8a7f)
(5 June 2025), the last state before its licence files were changed to
id's non-commercial Doom Source Licence; everything in this repository is
under the GPL.

For the PC versions of Doom 64 EX+ (Windows, Linux, macOS, BSD) go to
upstream. Its own README, as it was at that commit, is kept here as
[README.upstream.md](README.upstream.md); the PC build files it describes
(`Windows/`, `XCode/`, `Setup/`, `building_special_configs/`,
`Makefile.linux`) are left as they were and are not maintained here.

## Building

Needs `m68k-amigaos-gcc` (libnix) and, beside this repository, RadeonGL's
`sdk/minigl-29.1` and `sdk/ahi`.

    gmake                    dist/Doom64/Doom64, GOGExtract and the test aids
    gmake release-archive    release/Doom64.lha and its Aminet readme

[README.amiga.md](README.amiga.md) is the developer documentation: every
build and test target, the FS-UAE autotests, the measurements, and what
the port changes in the engine.

| Path | What |
|---|---|
| `amiga/` | the Amiga layer that replaces SDL3, FMOD and libpng: video, input, joystick, Paula/AHI sound, the music, PNG reading, the loading screen; shim headers in `amiga/include/` |
| `amiga/gogextract/` | GOGExtract: GOG's installer unpacked, the mt32-pi's SoundFont made and uploaded |
| `amiga/icons/` | the program and drawer icons by Martin "Mason" Merz |
| `src/engine/` | the Doom 64 EX+ engine; the port's changes are marked `DOOM64_AMIGA` |
| `guide/` | the AmigaGuide manual |
| `package/` | the Installer script and the Aminet readme |
| `test/`, `tools/` | host tests, Amiga probes, FS-UAE autotests and host tools |
| `docs/` | concept papers (music, joystick, mt32-pi upload) |

## Credits

- DOOM 64 by Midway; the 2020 remaster by Nightdive Studios; Doom by id
  Software.
- Samuel "Kaiser" Villarreal: Doom 64 EX; Adam "Gibbon" Bilbrough and
  contributors: Doom 64 EX+.
- Frank Wille: the Paula sound driver, from his Amiga port of Quake (its
  interrupt with changes by Matt Hey).
- Martin "Mason" Merz: the Doom 64 program and drawer icons, drawn for
  this port. The Install and AmigaGuide icons are AmigaOS 3.2's own (his
  artwork too), the text icon's GlowIcon from his AmigaOS 3.2 icon pack,
  by his permission.
- Jean-loup Gailly and Mark Adler: zlib 1.3.1 (inflate); Sean Barrett:
  stb_image (inflate, as a fallback).
- Igor Pavlov: the LZMA SDK's decoder (public domain) in GOGExtract, which
  reads the Inno Setup format as Daniel Scharrer's innoextract describes
  it.

## Licence

GNU General Public License version 2 or later, as Doom 64 EX+
([COPYING](COPYING)). zlib is under the zlib licence; stb_image is public
domain or MIT; the LZMA SDK is public domain. The game's data is not part
of this repository and not covered by its licence.

## Made with AI

This port was made with the help of AI. Claude, an AI model by Anthropic,
wrote the Amiga layer, the changes, the tests and the documentation.
