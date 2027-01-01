/*
 * amiga_port.h -- Doom 64 for AmigaOS: forced into every source file
 * (Makefile: -include amiga/include/amiga_port.h).
 *
 * exit(): the engine calls exit() from I_Quit, I_Error and others. The game
 * runs on a stack of its own (amiga/main_amiga.c); Amiga_Exit() closes
 * audio, input, the GL context and minigl.library, then jumps back to that
 * stack's base, where main() frees it and returns to libnix. A plain exit()
 * from the swapped stack would leave the GL screen open and the stack
 * allocated.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#ifndef DOOM64_AMIGA_PORT_H
#define DOOM64_AMIGA_PORT_H

#ifndef DOOM64_AMIGA
#define DOOM64_AMIGA 1
#endif

/* the engine's byte-order switch (i_swap.h) */
#ifndef SYS_BIG_ENDIAN
#define SYS_BIG_ENDIAN 1
#endif

#include <stdlib.h>         /* exit()'s own prototype first, then the macro */

#ifdef __GNUC__
void Amiga_Exit(int rc) __attribute__((noreturn));
#else
void Amiga_Exit(int rc);
#endif
#define exit(rc) Amiga_Exit(rc)

/* The engine writes log lines to stdout and stderr alike; on the Amiga
 * they are one stream, in order, for one redirection or the console. */
#include <stdio.h>
#undef stderr
#define stderr stdout

/* milliseconds since the first call (timer.device, amiga/sys_amiga.c) */
unsigned long Amiga_Ticks(void);
/* sleep at least ms milliseconds (dos.library Delay, 20 ms steps) */
void Amiga_Delay(unsigned long ms);

struct Window;

/* the GL context is up (amiga/i_video_amiga.c) */
int Amiga_VideoOpen(void);
/* the GL context's window: keyboard and mouse input (or NULL) */
struct Window *Amiga_VideoWindow(void);
/* the input layer takes over / lets go of the context's window */
void Amiga_InputAttach(struct Window *w);
void Amiga_InputDetach(void);
/* shut down audio, input, video; safe to call more than once */
void Amiga_AudioShutdown(void);
void Amiga_InputShutdown(void);
void Amiga_VideoShutdown(void);
/* the game's pointer: hidden while playing (MiniGL's empty pointer, or
 * the own present's on PiStorm3D) */
void Amiga_VideoPointer(int hide);
/* in a window on the Workbench (i_input_amiga.c: the pointer stays there) */
int Amiga_VideoInWindow(void);
/* Options > Video (m_menu.c): the library's screen modes, sorted (returns
 * how many); Display Sync as one choice of four (0 off, 1 vsync, 2 steady,
 * 3 three buffers); the size and depth running now */
int Amiga_VideoModes(int *w, int *h, int max);
int Amiga_SyncMode(void);
void Amiga_SetSyncMode(int mode);
void Amiga_VideoRunning(int *w, int *h, int *depth);
/* after a change in Options > Video: the screen asked for (v_width,
 * v_height, v_windowed, v_depth, v_buffers) opened anew after this frame
 * when it is not the one running */
void Amiga_VideoApply(void);
/* gl_texture.c: before the GL context is deleted, every texture deleted
 * and forgotten (uploaded again into the next context on its next bind) */
void GL_ReleaseTextures(void);
/* dgl.c: a new GL context -- array pointers and hints set again */
void Amiga_DglNewContext(void);
/* panflip_amiga.c: Doom 64's own present on PiStorm3D without a synced
 * flip -- a screen twice as tall, the display panned onto each new frame */
int PanFlip_Wanted(void);
int PanFlip_Open(int w, int h);
void PanFlip_Close(void);
int PanFlip_Active(void);
int PanFlip_ReadFrame(unsigned char *rgba, int w, int h, int stride);
int Amiga_PiStorm3D(void);
struct Window *PanFlip_Window(void);
void PanFlip_Present(int sync);
void PanFlip_Pointer(int hide);
int PanFlip_ListModes(int *w, int *h, int max);

/* with the variable Doom64Trace set: a line to the serial port
 * (amiga/trace_amiga.c), also when the machine stalls */
int Amiga_TraceOn(void);
void Amiga_Trace(const char *fmt, ...);

/* GL_MIRRORED_REPEAT, or GL_REPEAT when the library refuses it (probed
 * per context, amiga/i_video_amiga.c) */
extern int amiga_mirror_wrap;

/* "$key" -> the player's own string from Doom64.kpf (amiga/kpf_amiga.c) */
const char *Amiga_Localize(const char *s);
/* prof_amiga.c: the PC sampler (Doom64Profile=<file>) */
void Amiga_ProfStart(void);
void Amiga_ProfStop(void);
/* i_png_amiga.c: the remaster's tone curve (textures and light colours) */
unsigned char Amiga_ToneCurve(int c);
const unsigned char *Amiga_ToneTable(void);
/* tour_amiga.c: -tour, the camera tour for timing (P_Ticker, every tic) */
void Amiga_Tour(void);

/* the variable Doom64Tune: letters for measuring and test aids, read once */
int Amiga_Tune(int letter);
int Amiga_EnvInt(const char *name, int def);
void Amiga_DglReport(unsigned long frames);
void Amiga_LoadBegin(const char *title);
void Amiga_LoadStep(const char *what);
void Amiga_LoadProgress(int done, int total);
void Amiga_LoadTick(void);
void Amiga_LoadEnd(void);
int Amiga_TitleNewGame(void);
void Amiga_PNGInfo(int lump, int alpha, int *w, int *h, int *offset);
void Amiga_WadPrefetch(int first, int last);
unsigned long Amiga_EClock(unsigned long *freq);
/* phase_amiga.c: the frame's phases timed (Doom64Phases=1) */
enum { PH_GAME, PH_SETUP, PH_BSP, PH_WORLD, PH_WALLS, PH_FLATS, PH_SPRSETUP, PH_SPRDRAW, PH_POST, PH_SWAP, PH_COUNT };
extern int amiga_phases;
void Amiga_PhaseMark_(int phase);
#define Amiga_PhaseMark(p) do { if (amiga_phases) Amiga_PhaseMark_(p); } while (0)
void Amiga_PhaseReport(void);
/* music_camd.c: the music as MIDI through camd.library (s_midi) */
void Amiga_MusicRegisterCvars(void);
void Amiga_MusicInit(void);
void Amiga_MusicShutdown(void);
int Amiga_MusicStart(int mus_id);
void Amiga_MusicStop(void);
void Amiga_MusicPause(int pause);
void Amiga_MusicVolume(float volume);
int Amiga_MusicDevice(void);
void Amiga_MusicTest(int tic);
/* music_dls.c: the music through Paula or AHI (s_midi 3) */
void Amiga_SynthInit(void);
int Amiga_SynthOn(void);
void Amiga_SynthOff(void);
int Amiga_SynthActive(void);
void Amiga_SynthSong(unsigned char *song, int len);
void Amiga_SynthPause(int pause);
void Amiga_SynthVolume(int volume);
void Amiga_SynthVoices(int voices);
void Amiga_SynthReport(void);
int Amiga_SynthMix(int *acc, int frames, int rate);
/* z_zone.c: the kept small blocks' use (with Doom64Phases), at -quitafter */
void Amiga_ZoneReport(void);
int Amiga_RewrapOnBind(void);
int Amiga_WorldWrapFixed(void);
/* dgl.c: the index list, for r_scene.c's flats check (Doom64Tune=V) */
int Amiga_DglIndexCount(void);
void Amiga_DglSetIndexCount(int n);
const unsigned short *Amiga_DglIndices(void);
/* dgl.c: the array pointers are set again by the next dglSetVertex */
void Amiga_DglResetPointers(void);
/* worldstat_amiga.c: walls and flats kept on the card (r_cardworld) */
void Amiga_WorldStatFree(void);
void Amiga_WorldStatLevel(void);
void Amiga_WorldStatContext(void);
void Amiga_WorldStatReport(void);
/* r_scene.c: the flats check's totals (Doom64Tune=V), printed at -quitafter */
void Amiga_FlatsReport(void);
/* p_sight.c: the sight check's compact nodes and segs (level setup) */
void Amiga_SightSetup(void);
/* p_sight.c: the sight check's comparison (Doom64Tune=K), at -quitafter */
void Amiga_SightReport(void);
/* r_bsp.c: the floor/ceiling tests' comparison (Doom64Tune=K) */
void Amiga_LeafReport(void);
/* gl_texture.c: how many env textures multitexture made (at -quitafter) */
void Amiga_EnvReport(void);
/* i_png_amiga.c: the decoder's comparison (Doom64Tune=K) */
void Amiga_PNGReport(void);
/* i_audio_amiga.c: the output in use (0 Paula, 1 AHI, -1 none) */
int Amiga_AudioOutput(void);
/* i_joy_amiga.c: the joystick port back as it was (Shutdown) */
void I_ShutdownJoystick(void);
/* i_video_amiga.c: frames presented so far (RadeonGLDump's count) */
unsigned long Amiga_VideoFrames(void);
/* r_lights.c: the kept light HSV's comparison (Doom64Tune=K) */
void Amiga_LightReport(void);
/* sys_amiga.c: memory in use since the start, to the log */
void Amiga_MemLog(const char *when);

/* store an rcolor (R in the low byte, upstream's D_RGBA) as the bytes
 * R, G, B, A -- what glColorPointer(4, GL_UNSIGNED_BYTE) and glColor4ubv
 * read. Upstream writes the int straight into memory, which gives
 * A, B, G, R on a big-endian machine. */
#define AMIGA_RGBA_BYTES(c) ((((c) & 0xffu) << 24) | (((c) & 0xff00u) << 8) | \
                             (((c) >> 8) & 0xff00u) | (((c) >> 24) & 0xffu))

#endif /* DOOM64_AMIGA_PORT_H */
