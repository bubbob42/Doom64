#!/bin/sh
# make_release.sh -- Doom 64 for AmigaOS's binary release: release/Doom64.lha
# (one drawer Doom64 with the Installer, the manual, COPYING, Files/ -- the
# program and its icon, GOGExtract (no icon: the Installer and the Shell
# start it) -- Icons/ and the complete source, GPL) and its Aminet
# readme, release/Doom64.readme. GLTron's tools/make_release.sh, the form of
# GLQuake for R200's.
#
#   tools/make_release.sh           the archive (the work tree must be committed:
#                                    the Source drawer is git archive HEAD)
#   tools/make_release.sh --stage   only stages the drawer as dist/Release/Doom64
#                                    (DEV:Release/Doom64 in FS-UAE) for the
#                                    Installer test, from the work tree as it is
#   tools/make_release.sh --test-archive   the whole archive from an uncommitted
#                                    tree, as build/release/Doom64-test.lha
#                                    (its Source drawer = HEAD), tested again
#                                    with Amiga LhA
#
# The GAME is never in it: DOOM64.WAD, DOOMSND.DLS and Doom64.kpf are the
# player's own (the remaster), and dist/Doom64 also holds the demo lumps and
# config.cfg the tests leave there -- so the package is a NAMED list, and the
# staged tree is checked for them before anything is packed.
#
# Layout: the columns sized for the labels at 11 pixels a letter (Hamiller's
# icon font, MEASURED 2026-11-28: "Install" 78 px; at the old 112-pixel
# pitch, sized for Topaz 8, "Doom64.guide" and "Doom64.readme" overlapped),
# 20 px from the frame and 24 px between labels (memory drawer-layout-
# measured): centres x 59, 187, 349, 483; images bottom-aligned on y 68
# (the size Workbench 3.2 shows: the GlowIcon's), so the labels share a
# line. The guide's icon is installed as it is, so its column (187) is the
# same in both drawers.
#   release drawer Doom64:    Install   Doom64.guide   Doom64.readme   COPYING
#   installed drawer Doom64:  Doom64    Doom64.guide
# The Aminet readme sits in the release drawer as RadeonGL's does: readable
# before anything is installed (the user, 2026-11-28: "doom64 lacks an
# aminet readme inside the archive").
# Windows: inner 542 (four columns) or 273 (two) x 108, plus the borders
# (left 4, right 18 on 3.2.3); both fit a 640 x 256 PAL screen; "show only icons" (the drawers Files,
# Icons and Source have none).
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
cd "$HERE"
VER=$(sed -n 's/^#define DOOM64_AMIGA_VERSION *"\(.*\)"/\1/p' amiga/include/doom64_version.h)
VDATE=$(sed -n 's/^#define DOOM64_AMIGA_DATE *"\(.*\)"/\1/p' amiga/include/doom64_version.h)
test -n "$VER" || { echo "make_release: no DOOM64_AMIGA_VERSION"; exit 1; }
STAGEONLY=0
TESTARC=0
[ "$1" = "--stage" ] && STAGEONLY=1
[ "$1" = "--test-archive" ] && TESTARC=1
if [ $STAGEONLY = 0 ] && [ $TESTARC = 0 ]; then
	# the Source drawer is the committed tree (git archive), so commit first
	test -z "$(git status --porcelain -- . ':!release')" || { echo "make_release: commit first"; exit 1; }
fi

gmake all >/dev/null
python3 -I tools/check_installer.py package/Install

STAGE=$HERE/build/release
D=$STAGE/Doom64
F=$D/Files                              # no icon: out of sight, the Installer's source
rm -rf "$STAGE"
mkdir -p "$F" "$D/Icons" "$D/Source"
cp dist/Doom64/Doom64 "$F/Doom64"
cp amiga/icons/Doom64.info "$F/Doom64.info"
cp dist/Doom64/GOGExtract "$F/GOGExtract"
cp package/Install "$D/Install"
cp amiga/icons/Install.info "$D/Install.info"
cp guide/Doom64.guide "$D/Doom64.guide"
cp amiga/icons/guide.info "$D/Doom64.guide.info"
sed -e "s/@VERSION@/$VER/g" -e "s/@DATE@/$VDATE/g" package/Doom64.readme > "$D/Doom64.readme"
cp amiga/icons/text.info "$D/Doom64.readme.info"
cp COPYING "$D/COPYING"
cp amiga/icons/text.info "$D/COPYING.info"
cp amiga/icons/Doom64Drawer.info "$D/Icons/Doom64Drawer.info"   # the installed drawer's
cp amiga/icons/Doom64Drawer.info "$STAGE/Doom64.info"            # the release drawer's
git archive HEAD | tar -x -C "$D/Source"
rm -rf "$D/Source/release"              # no archive inside the archive

# nothing of the game's and nothing a run leaves behind (nor GOG's
# installer, of which GOGExtract's tests keep copies in dist/)
BAD=$(find "$STAGE" -type f \( -iname '*.wad' -o -iname '*.kpf' -o -iname '*.dls' \
	-o -iname '*.lmp' -o -iname 'config.cfg' -o -iname '*.uaem' -o -iname '*.log' \
	-o -iname 'Doom64Shot*' -o -iname 'setup_doom_64*' -o -iname '*.part' \) | sed "s|$STAGE/||")
test -z "$BAD" || { echo "make_release: game data or run state staged:"; echo "$BAD"; exit 1; }

# Amiga LhA records the HOST file's mode as the member's protection bits:
# everything readable, writable and deletable, the programs executable
find "$STAGE" -type d -exec chmod 755 {} +
find "$STAGE" -type f -exec chmod 644 {} +
chmod 755 "$F/Doom64" "$F/GOGExtract"

P="python3 -I tools/set_icon_pos.py"
$P "$D/Install.info"        --center-x  59 23     # glow 45 x 45
$P "$D/Doom64.guide.info"   --center-x 187 26     # glow 38 x 42
$P "$D/Doom64.readme.info"  --center-x 349 26     # glow 38 x 42
$P "$D/COPYING.info"        --center-x 483 26     # glow 38 x 42
$P "$F/Doom64.info"         --center-x  59 22     # glow 46 x 46 (Mason's)
$P "$STAGE/Doom64.info"     --no-pos --window  40 40 564 142 --show-icons
$P "$D/Icons/Doom64Drawer.info" --no-pos --window 120 70 295 142 --show-icons

if [ $STAGEONLY = 1 ]; then
	rm -rf dist/Release/Doom64 dist/Release/Doom64.info
	mkdir -p dist/Release
	cp -R "$D" "$STAGE/Doom64.info" dist/Release/
	echo "make_release: staged as dist/Release/Doom64 (DEV:Release/Doom64), Doom64 $VER"
	exit 0
fi

# Amiga LhA under vamos runs out of locks over some hundred files ("no more
# lock slots! max=1024"): pack in parts, join with tools/join_lha.py
cat > "$HERE/build/release.vamosrc" <<EOF
[volumes]
proj=$HERE
tmp=/tmp

[assigns]
t=tmp:
EOF
PARTS=$STAGE/parts
mkdir -p "$PARTS/pkg/Doom64"
cp "$STAGE/Doom64.info" "$PARTS/pkg/"
for e in "$D"/* "$D"/.[!.]*; do
	[ -e "$e" ] || continue
	[ "$(basename "$e")" = Source ] || cp -Rp "$e" "$PARTS/pkg/Doom64/"
done
n=0; k=0
for f in "$D"/Source/* "$D"/Source/.[!.]*; do
	[ -f "$f" ] || continue
	[ $n = 0 ] && { k=$((k+1)); mkdir -p "$PARTS/top$k/Doom64/Source"; }
	cp -p "$f" "$PARTS/top$k/Doom64/Source/"
	n=$(( (n+1) % 100 ))
done
# (the dot drawers too: upstream's .vscode -- the member count below
# caught it missing)
for d in "$D"/Source/*/ "$D"/Source/.[!.]*/; do
	[ -d "$d" ] || continue
	d=$(basename "$d")
	mkdir -p "$PARTS/src-$d/Doom64/Source"
	cp -Rp "$D/Source/$d" "$PARTS/src-$d/Doom64/Source/"
done
for r in $(ls "$PARTS"); do
	(cd "$PARTS/$r" && "$HOME/Developer/AmigaTools/venv-amitools/bin/vamos" -c "$HERE/build/release.vamosrc" -q -H disable -C 68020 -m 131072 -- \
		"$HOME/Developer/AmigaTools/Lha_40/Lha" -r a "proj:build/release/parts/$r.lha" "#?" >/dev/null)
done
python3 -I tools/join_lha.py "$STAGE/Doom64.lha" $(ls "$PARTS"/*.lha)
python3 -I tools/check_lha_bits.py "$STAGE/Doom64.lha" $(find "$D" "$STAGE/Doom64.info" -type f | wc -l)
# tested again with the Amiga's LhA (every member's CRC; unpacking under
# vamos trips over its lock manager when LhA enters the drawers it makes):
# as many members tested as files were staged
NFILES=$(find "$D" "$STAGE/Doom64.info" -type f | wc -l | tr -d ' ')
NTEST=$(cd "$STAGE" && "$HOME/Developer/AmigaTools/venv-amitools/bin/vamos" -c "$HERE/build/release.vamosrc" -q -H disable -C 68020 -m 131072 -- \
	"$HOME/Developer/AmigaTools/Lha_40/Lha" t "proj:build/release/Doom64.lha" | sed -n 's/^\([0-9]*\) objects successfully tested.*/\1/p')
[ "$NTEST" = "$NFILES" ] && echo "make_release: Amiga LhA tested $NTEST members, all staged files" \
	|| { echo "make_release: LhA tested ${NTEST:-none} of $NFILES"; exit 1; }
if [ $TESTARC = 1 ]; then
	mv "$STAGE/Doom64.lha" "$STAGE/Doom64-test.lha"
	echo "make_release: build/release/Doom64-test.lha ($(ls -l "$STAGE/Doom64-test.lha" | awk '{print $5}') bytes; a test, not for release)"
	exit 0
fi
mkdir -p release
cp "$STAGE/Doom64.lha" release/Doom64.lha
cp "$D/Doom64.readme" release/Doom64.readme   # the same file as in the archive
echo "make_release: release/Doom64.lha, Doom64 $VER ($(ls -l release/Doom64.lha | awk '{print $5}') bytes), release/Doom64.readme"
