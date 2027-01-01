# Doom 64 for AmigaOS -- Doom 64 EX+ (GPL, 97f363c2) as a minigl.library
# 29.1 client.
#
#   gmake              dist/<project>/<project>: the program
#   gmake gog-data     copy DOOM64.WAD, DOOMSND.DLS and Doom64.kpf out of the
#                      player's GOG installer into dist/ (never committed)
#   gmake clean        build/ and dist/<project>/<project>
#   gmake release-drawer / release-archive / release-test   the package
#                      (tools/make_release.sh, see the end of this file)
#
# GCC only (m68k-amigaos-gcc, libnix): a third-party C99 port, like GLQuake
# and GLTron for R200. Every gl call goes through minigl.library's ABI-5
# dispatch table (the 29.1 client SDK), so one binary runs on RadeonGL
# (Radeon 9200 / R200 via openpci + P96) and on PiStorm3D (Emu68's
# VideoCore).
#
# Makefile.linux is upstream's own (SDL3, libpng, FluidSynth/FMOD), kept as
# it was. amiga/ holds the platform layer that replaces SDL, FMOD and libpng;
# src/engine/ is upstream's engine with the changes marked DOOM64_AMIGA.

PROJECT_NAME := $(notdir $(CURDIR))

CROSS    ?= $(HOME)/amiga-arm/bin/m68k-amigaos-
CC       := $(CROSS)gcc
OBJDUMP  := $(CROSS)objdump
PYTHON   ?= python3
# macOS: copies without extended attributes; GNU cp has no -X and needs none
CPX      := $(if $(filter Darwin,$(shell uname -s)),cp -X,cp)

# the minigl.library 29.1 client SDK and AHI headers (RadeonGL's copies, not
# part of this repository)
RGL_DIR  ?= ../RadeonGL
MGL_SDK  ?= $(RGL_DIR)/sdk/minigl-29.1
AHI_INC  ?= $(RGL_DIR)/sdk/ahi/include

# 68060 code with the FPU (as GLQuake and GLTron); main_amiga.c refuses a
# machine without one. -fno-peephole2: GCC's store merge (memory
# gcc-peephole2-store-merge) breaks a word store followed by a long store.
CPUFLAGS := -m68060 -m68881
OPT      := -O2 -fno-strict-aliasing -fno-peephole2

DEFS     := -DDOOM64_AMIGA -DNDEBUG
INCS     := -Iamiga/include -Iamiga -Isrc/engine \
            -I$(MGL_SDK)/minigl-shared-library/include -I$(AHI_INC) \
            -include amiga/include/amiga_port.h
WARN     := -Wall -Wno-pointer-sign -Wno-unused-variable -Wno-unused-but-set-variable \
            -Wno-unused-function -Wno-misleading-indentation \
            -Werror=implicit-function-declaration -Werror=return-type
CFLAGS   := -std=gnu99 -noixemul $(CPUFLAGS) $(OPT) $(WARN) $(DEFS) $(INCS)
LDFLAGS  := -noixemul $(CPUFLAGS)
LIBS     := -L$(MGL_SDK)/lib -lminigl -lm -lamiga -ldebug

# upstream's engine without the files amiga/ replaces:
#   i_video.c i_sdlinput.c i_xinput.c  -> amiga/i_video_amiga.c, i_input_amiga.c, i_joy_amiga.c
#   i_audio.c i_fmod_sfx.c            -> amiga/i_audio_amiga.c
#   i_png.c                           -> amiga/i_png_amiga.c
#   i_exception.c i_opndir.c          Windows only
#   d_iwad.c                          not in upstream's own build either
ENGINE_SKIP := i_video.c i_sdlinput.c i_xinput.c i_audio.c i_fmod_sfx.c i_png.c \
               i_exception.c i_opndir.c d_iwad.c
ENGINE_SRC  := $(filter-out $(addprefix src/engine/,$(ENGINE_SKIP)), $(wildcard src/engine/*.c))

AMIGA_SRC   := $(wildcard amiga/*.c)
# Frank Wille's Paula audio interrupt (from Amiga GLQuake via GLTron, unchanged)
AMIGA_ASM   := amiga/snd_int68k_gas.s

# zlib 1.3.1's inflate (amiga/thirdparty/zlib, unchanged: the PNG reader's
# decoder, amiga/i_png_amiga.c), built with flags of its own: zlib streams
# only (NO_GZIP), no gz file layer and no default allocator (Z_SOLO: the
# reader gives its own), none of the game's amiga_port.h
ZLIB_SRC := $(addprefix amiga/thirdparty/zlib/,inflate.c inffast.c inftrees.c adler32.c zutil.c)
SRCS     := $(ENGINE_SRC) $(AMIGA_SRC) $(ZLIB_SRC)
# RadeonGL's PC sampler (Doom64Profile=<file>, amiga/prof_amiga.c)
PCPROF_O := build/rgl/pcprof.o
OBJS     := $(addprefix build/,$(SRCS:.c=.o) $(AMIGA_ASM:.s=.o)) $(PCPROF_O)
DEPS     := $(OBJS:.o=.d)

OUT      := dist/$(PROJECT_NAME)
EXE      := $(OUT)/$(PROJECT_NAME)

# Martin "Mason" Merz's icons (amiga/icons, cut to the artwork): the program's
# inside its drawer, the drawer's beside it
ICON_EXE    := $(OUT)/$(PROJECT_NAME).info
ICON_DRAWER := dist/$(PROJECT_NAME).info

.PHONY: all clean gog-data gogextract gogextract-host gogextract-check gogextract-sf2check gogextract-ftpcheck synth-check synth-bench
all: $(EXE) $(ICON_EXE) $(ICON_DRAWER) $(OUT)/GOGExtract dist/Test/FileSplit dist/Test/VBlank dist/Test/FlipProbe dist/Test/PanProbe dist/Test/WbCheck

$(ICON_EXE): amiga/icons/$(PROJECT_NAME).info
	@mkdir -p $(OUT)
	$(CPX) $< $@

$(ICON_DRAWER): amiga/icons/$(PROJECT_NAME)Drawer.info
	@mkdir -p dist
	$(CPX) $< $@

# i_main.c's main() runs on main_amiga.c's own stack
build/src/engine/i_main.o: CFLAGS += -Dmain=doom64_main

$(PCPROF_O): $(RGL_DIR)/glsmoke/pcprof.c $(RGL_DIR)/glsmoke/pcprof.h
	@mkdir -p $(dir $@)
	$(CC) -std=gnu99 -noixemul $(CPUFLAGS) -O2 -Wall -Wno-pointer-sign -c -o $@ $<

build/amiga/prof_amiga.o: CFLAGS += -I$(RGL_DIR)/glsmoke
# cybergraphics.library's headers (RadeonGL's copy): the own present's pixel format
# Picasso96's API headers (as Herald's): the own present's screen without a
# mouse sprite (P96SA_NoSprite); the library itself is optional at run time
P96_SDK ?= $(HOME)/Developer/AmigaSDK/Picasso96Develop
build/amiga/panflip_amiga.o: CFLAGS += -I$(RGL_DIR)/sdk/cgx/include -I$(P96_SDK)/Include

build/amiga/thirdparty/zlib/%.o: amiga/thirdparty/zlib/%.c
	@mkdir -p $(dir $@)
	$(CC) -std=gnu99 -noixemul $(CPUFLAGS) -O2 -DNO_GZIP -DZ_SOLO -MMD -MP -c -o $@ $<

build/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -MMD -MP -c -o $@ $<

build/%.o: %.s
	@mkdir -p $(dir $@)
	$(CC) $(CPUFLAGS) -c -o $@ $<

$(EXE): $(OBJS)
	@mkdir -p $(OUT)
	$(CC) $(LDFLAGS) -o $@ $(OBJS) $(LIBS) -Wl,-Map=build/$(PROJECT_NAME).map
	$(PYTHON) -I tools/fullsyms.py $@ build/$(PROJECT_NAME).map build/$(PROJECT_NAME).syms
	@if [ -f "$(RGL_DIR)/tools/check_fpu060.py" ]; then \
	    GCC_OBJDUMP=$(OBJDUMP) $(PYTHON) -I $(RGL_DIR)/tools/check_fpu060.py $@; fi

# test aid for the hardware runner: big files fetched in parts
dist/Test/FileSplit: test/amiga/filesplit.c
	@mkdir -p $(dir $@)
	$(CC) -std=gnu99 -noixemul $(CPUFLAGS) -Os -Wall -Wno-pointer-sign -o $@ $<

# test aid: the program started from its icon as a double-click does, then
# ended with Ctrl-C (test/auto/WbStart)
dist/Test/WbCheck: test/amiga/wbcheck.c
	@mkdir -p $(dir $@)
	$(CC) -std=gnu99 -noixemul $(CPUFLAGS) -Os -Wall -Wno-pointer-sign -o $@ $<

# test aid: what WaitTOF waits for here (the RTG refresh or the chipset's),
# and whether it sleeps or spins (vertical sync on PiStorm3D)
dist/Test/VBlank: test/amiga/vblank.c
	@mkdir -p $(dir $@)
	$(CC) -std=gnu99 -noixemul $(CPUFLAGS) -Os -Wall -Wno-pointer-sign -o $@ $<

# test aids: ChangeScreenBuffer and ScrollVPort, are they locked to the
# display's refresh and what do they cost (cybergraphics: RadeonGL's headers)
dist/Test/FlipProbe: test/amiga/flipprobe.c
	@mkdir -p $(dir $@)
	$(CC) -std=gnu99 -noixemul $(CPUFLAGS) -Os -Wall -Wno-pointer-sign -I$(RGL_DIR)/sdk/cgx/include -o $@ $<

dist/Test/PanProbe: test/amiga/panprobe.c
	@mkdir -p $(dir $@)
	$(CC) -std=gnu99 -noixemul $(CPUFLAGS) -Os -Wall -Wno-pointer-sign -I$(RGL_DIR)/sdk/cgx/include -o $@ $<

# --- GOGExtract: the game's files out of GOG's installer, on the Amiga ----------
# amiga/gogextract/ (its own program, not part of the game): the Inno Setup
# reader, a zlib decoder, MD5 and SHA-1 (written for it), Igor Pavlov's LZMA
# SDK decoder (public domain, lzma/) and a ReAction window. 68020 code with
# flags of its own: none of the game's amiga_port.h, no FPU. Into the Doom64
# drawer beside the game; the Installer starts it (package/Install).
#   gmake gogextract         dist/Doom64/GOGExtract
#   gmake gogextract-check   the same sources on the host (host_main.c),
#                            the three files unpacked from $(GOG) and
#                            compared with innoextract's, byte for byte
GX_DIR    := amiga/gogextract
GX_CORE   := gx_inno.c gx_unpack.c gx_inflate.c gx_md5.c gx_sha1.c gx_dls2sf2.c gx_ftp.c lzma/LzmaDec.c lzma/Lzma2Dec.c
GX_AMIGA  := gogextract.c gx_dos.c gx_gui.c
GX_OBJS   := $(addprefix build/gogextract/,$(GX_CORE:.c=.o) $(GX_AMIGA:.c=.o))
GX_CFLAGS := -std=gnu99 -noixemul -m68020-60 -O2 -fno-peephole2 -Wall -Wno-pointer-sign \
             -Werror=implicit-function-declaration -Werror=return-type
GX_HOST   := build/gogextract-host/gogextract
HOSTCC    ?= cc

gogextract: $(OUT)/GOGExtract

$(OUT)/GOGExtract: $(GX_OBJS)
	@mkdir -p $(OUT)
	$(CC) -noixemul -m68020-60 -s -o $@ $(GX_OBJS) -lamiga

build/gogextract/%.o: $(GX_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(GX_CFLAGS) -MMD -MP -c -o $@ $<

gogextract-host: $(GX_HOST)

$(GX_HOST): $(addprefix $(GX_DIR)/,$(GX_CORE) host_main.c) $(wildcard $(GX_DIR)/*.h $(GX_DIR)/lzma/*.h)
	@mkdir -p $(dir $@)
	$(HOSTCC) -std=gnu99 -O2 -Wall -DGX_TEST_NAMES -o $@ $(addprefix $(GX_DIR)/,$(GX_CORE) host_main.c) -lm

# gx_dls2sf2.c against tools/dls2sf2.py: the player's DOOMSND.DLS (dist/,
# from gmake gog-data) converted by both, byte for byte
gogextract-sf2check: $(GX_HOST)
	@test -f $(OUT)/DOOMSND.DLS || { echo "no $(OUT)/DOOMSND.DLS: gmake gog-data"; exit 2; }
	rm -rf build/sf2check && mkdir -p build/sf2check
	cp $(OUT)/DOOMSND.DLS build/sf2check/
	$(GX_HOST) --sf2 build/sf2check
	python3 -I tools/dls2sf2.py build/sf2check/DOOMSND.DLS build/sf2check/python.sf2
	cmp build/sf2check/zz_DOOMSND.SF2 build/sf2check/python.sf2
	@echo "zz_DOOMSND.SF2: identical to tools/dls2sf2.py's"

# gx_ftp.c against tools/fake_mt32pi_ftp.py (mt32-pi's FTP server as
# measured): an upload byte for byte, the same file again (nothing sent),
# the search through GOGExtractScan, a stalled server given up on
FTPCHECK_PORT ?= 2121
gogextract-ftpcheck: $(GX_HOST)
	@test -f build/sf2check/zz_DOOMSND.SF2 || $(MAKE) gogextract-sf2check
	rm -rf build/ftpcheck && mkdir -p build/ftpcheck/card
	python3 -I tools/fake_mt32pi_ftp.py $(FTPCHECK_PORT) build/ftpcheck/card --rate 256 > build/ftpcheck/server.log 2>&1 & echo $$! > build/ftpcheck/server.pid
	sleep 1
	$(GX_HOST) --upload build/sf2check/zz_DOOMSND.SF2 127.0.0.1:$(FTPCHECK_PORT)
	cmp build/sf2check/zz_DOOMSND.SF2 build/ftpcheck/card/zz_DOOMSND.SF2
	@echo "upload: identical on the fake card"
	$(GX_HOST) --upload build/sf2check/zz_DOOMSND.SF2 127.0.0.1:$(FTPCHECK_PORT) | grep "the same file was there"
	GOGExtractScan=127.0.0.1:1,127.0.0.1:$(FTPCHECK_PORT) $(GX_HOST) --upload build/sf2check/zz_DOOMSND.SF2 | grep "find        done: 127.0.0.1:$(FTPCHECK_PORT)"
	kill `cat build/ftpcheck/server.pid`
	python3 -I tools/fake_mt32pi_ftp.py $(FTPCHECK_PORT) build/ftpcheck/stall --stall-at 300000 > build/ftpcheck/stall.log 2>&1 & echo $$! > build/ftpcheck/server.pid
	sleep 1
	! $(GX_HOST) --upload build/sf2check/zz_DOOMSND.SF2 127.0.0.1:$(FTPCHECK_PORT) > build/ftpcheck/stall.out
	grep "took no data for 30 seconds" build/ftpcheck/stall.out
	kill `cat build/ftpcheck/server.pid`
	@echo "gogextract-ftpcheck: all four as expected"

# amiga/smf_seq.c and amiga/dls_synth.c on the host (docs/concept-dls-synth.md):
# the sequencer's messages against tools/midi_check.py's reference for all 24
# songs, then every song rendered to build/synth/<SONG>.wav with its peak
SYNTH_HOST := build/synth/synth_test
SYNTH_SRC  := amiga/smf_seq.c amiga/dls_synth.c
$(SYNTH_HOST): test/host/synth_test.c $(SYNTH_SRC) $(wildcard amiga/smf_seq.h amiga/dls_synth.h amiga/synth_tables.h)
	@mkdir -p $(dir $@)
	$(HOSTCC) -std=gnu99 -O2 -Wall -Wextra -Iamiga -o $@ test/host/synth_test.c $(SYNTH_SRC) -lm

synth-check: $(SYNTH_HOST)
	@test -f $(OUT)/DOOMSND.DLS -a -f $(OUT)/DOOM64.WAD || { echo "no $(OUT)/DOOMSND.DLS or DOOM64.WAD: gmake gog-data"; exit 2; }
	python3 -I tools/synth_check.py $(SYNTH_HOST) $(OUT)/DOOMSND.DLS $(OUT)/DOOM64.WAD --render build/synth --master $(SYNTH_MASTER)

# the same harness for the Amiga, the synthesizer compiled with the game's
# code generation (CPUFLAGS, OPT; not its includes: they only add the
# port's prototypes): SynthBench DOOMSND.DLS DOOM64.WAD MUSINTRO 45 bench
# (its "bench" mode times the render; the checksum must match the host's)
SYNTH_BENCH := build/synth/SynthBench
$(SYNTH_BENCH): test/host/synth_test.c $(SYNTH_SRC) $(wildcard amiga/smf_seq.h amiga/dls_synth.h amiga/synth_tables.h)
	@mkdir -p $(dir $@)
	$(CC) -std=gnu99 -noixemul $(CPUFLAGS) $(OPT) -Wall -Wno-pointer-sign -Iamiga -o $@ \
	    test/host/synth_test.c $(SYNTH_SRC) amiga/libgcc64.c -lm -lamiga

synth-bench: $(SYNTH_HOST) $(SYNTH_BENCH)
	@mkdir -p dist/Test
	$(CPX) $(SYNTH_BENCH) dist/Test/SynthBench

# the music's master gain at Music Volume 100 (Q16): the loudest song
# (MUSAMB20) peaks at -3 dBFS (MEASURED 2026-11-17 on the host renders)
SYNTH_MASTER ?= 28672

gogextract-check: $(GX_HOST)
	@test -n "$(GOG)" -a -f "$(GOG)" || { echo "no GOG installer: gmake gogextract-check GOG=<setup_doom_64_...exe>"; exit 2; }
	@if [ ! -f build/gog/DOOM64.WAD ]; then mkdir -p build/gog && \
	    innoextract -q -e -d build/gog $(addprefix -I ,$(GOG_FILES)) "$(GOG)"; fi
	rm -rf build/gogextract-host/out
	mkdir -p build/gogextract-host/out
	$(GX_HOST) "$(GOG)" build/gogextract-host/out
	@for f in $(GOG_FILES); do cmp build/gogextract-host/out/$$f build/gog/$$f || exit 1; \
	    echo "$$f: identical to innoextract's"; done

clean:
	rm -rf build $(EXE) $(ICON_EXE) $(ICON_DRAWER) $(OUT)/GOGExtract dist/Test/FileSplit dist/Test/VBlank dist/Test/FlipProbe dist/Test/PanProbe dist/Test/WbCheck

-include $(DEPS) $(GX_OBJS:.o=.d)

# --- the player's game files ---------------------------------------------------
# From the GOG installer (Windows, Inno Setup), unpacked with innoextract
# (Homebrew). GOG= names the installer; the default is the newest
# setup_doom_64_*.exe in ~/Downloads. The files land beside the program;
# dist/ is git-ignored and no game file is ever committed.
GOG_FILES := DOOM64.WAD DOOMSND.DLS Doom64.kpf
GOG ?= $(lastword $(sort $(wildcard $(HOME)/Downloads/setup_doom_64_*.exe)))

gog-data:
	@test -n "$(GOG)" -a -f "$(GOG)" || { echo "no GOG installer: gmake gog-data GOG=<setup_doom_64_...exe>"; exit 2; }
	@command -v innoextract >/dev/null || { echo "innoextract missing (brew install innoextract)"; exit 2; }
	@mkdir -p $(OUT) build/gog
	innoextract -q -e -d build/gog $(addprefix -I ,$(GOG_FILES)) "$(GOG)"
	$(CPX) $(addprefix build/gog/,$(GOG_FILES)) $(OUT)/
	@{ md5 -q $(OUT)/DOOM64.WAD 2>/dev/null || md5sum $(OUT)/DOOM64.WAD; } | grep -q -e 0aaba212339c72250f8a53a0a2b6189e -e 654c57d19f5c4a52cf8c63e34caa2fd2 \
	    && echo "DOOM64.WAD: a known remaster version" || echo "DOOM64.WAD: unknown version (not 0aaba212.../654c57d1...)"
	@# the attract-mode demos as files, for -playdemo in tests
	$(PYTHON) -I tools/wadlump.py $(OUT)/DOOM64.WAD DEMO1LMP=$(OUT)/demo1.lmp DEMO2LMP=$(OUT)/demo2.lmp \
	    DEMO3LMP=$(OUT)/demo3.lmp DEMO4LMP=$(OUT)/demo4.lmp

# --- FS-UAE autotest (GLTron's and RadeonGL's harness, this project's copy) ------
# gmake autotest T=<name in test/auto>: boots fsuae/local/autotest-System-040.hdf
# (an APFS clone of GLTron's autotest disk; its S:User-Startup runs
# DEV:Test/AutoRun), DEV: = dist/. Serial port 1244 (RadeonGL 1240, GLTron
# 1242). dist/Libs/RadeonGL/minigl.library = RadeonGL 0.11, whose null card
# under FS-UAE checks every packet and can dump frames for r200view.
# Before a run: FS-UAE must be free (pgrep -x fs-uae) and the sessions that
# share it told (memory ask-before-starting-emulator).
KICKSTART_FILE ?= $(HOME)/Developer/AmigaEmu/ROMs/kick32.rom
AUTOTEST_CONFIG := fsuae/local/$(PROJECT_NAME)-autotest-040.fs-uae
AUTOTEST_SCRIPTS := $(filter-out test/auto/README,$(wildcard test/auto/Run* test/auto/WaitDone test/auto/InstallClicks*))

$(AUTOTEST_CONFIG): fsuae/autotest-040.fs-uae.in
	mkdir -p fsuae/local
	sed -e 's|@KICKSTART_FILE@|$(KICKSTART_FILE)|g' -e 's|@PROJECT_PATH@|$(CURDIR)|g' \
	    -e 's|@PROJECT_DIST@|$(CURDIR)/dist|g' -e 's|@PROJECT_NAME@|$(PROJECT_NAME)|g' $< > $@

.PHONY: autotest
autotest: all $(AUTOTEST_CONFIG)
	@test -n "$(T)" || { echo "usage: gmake autotest T=<name in test/auto>"; exit 2; }
	@test -f fsuae/local/autotest-System-040.hdf || { echo "no fsuae/local/autotest-System-040.hdf (cp -c GLTron's)"; exit 2; }
	@test -f dist/Libs/RadeonGL/minigl.library || { echo "no dist/Libs/RadeonGL/minigl.library (RadeonGL 0.11)"; exit 2; }
	@test -f $(OUT)/DOOM64.WAD || { echo "no $(OUT)/DOOM64.WAD (gmake gog-data)"; exit 2; }
	@mkdir -p dist/Test
	$(CPX) $(AUTOTEST_SCRIPTS) dist/Test/
	@# RadeonGL's screen grab and input injection (the Installer and menu tests)
	@for t in Grab InputPoke; do test -f dist/Test/$$t || $(CPX) ../RadeonGL/dist/Test/$$t dist/Test/; done
	@# InstallRun and InstallGOG install from the staged package drawer,
	@# DEV:Release/Doom64 (InstallGOG and GOGExtractRun also need a copy of
	@# GOG's installer: dist/Release/ and dist/GOG/, cp -c by hand)
	@if [ "$(T)" = InstallRun ] || [ "$(T)" = InstallGOG ]; then tools/make_release.sh --stage; fi
	tools/autotest.sh $(AUTOTEST_CONFIG) $(T)

# --- the release (tools/make_release.sh; Reflector's target names) -----------
# The package: one drawer Doom64 with the Installer (package/Install), the
# manual (guide/Doom64.guide), COPYING, Files/ (the program, Mason's icon),
# Icons/ (the drawer's) and the complete source (git archive HEAD, GPL) --
# never the game's files, which are the player's own.
#   gmake release-drawer   the package drawer, staged as DEV:Release/Doom64
#   gmake release-archive  release/Doom64.lha + release/Doom64.readme (the
#                          tree must be committed: Source is HEAD)
#   gmake release-test     the whole archive from an uncommitted tree, as
#                          build/release/Doom64-test.lha
#   gmake autotest T=InstallRun   the Installer, unattended, in FS-UAE
.PHONY: release-drawer release-archive release-test
release-drawer:
	tools/make_release.sh --stage

release-archive:
	tools/make_release.sh

release-test:
	tools/make_release.sh --test-archive
