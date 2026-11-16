#!/usr/bin/env python3
"""synth_dump_check.py <dump.wav> <synth_test> <DOOMSND.DLS> <DOOM64.WAD> <SONG> [--master Q16]

test/auto/MusicBuiltin: the music Doom64 made in FS-UAE (Doom64MusicDump,
amiga/music_dls.c) against test/host/synth_test's render of the same song
at the same rate and length -- the same code on both, so the same bytes.

Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
"""
import argparse
import os
import struct
import subprocess
import sys


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('dump')
    ap.add_argument('synth_test')
    ap.add_argument('dls')
    ap.add_argument('wad')
    ap.add_argument('song')
    ap.add_argument('--master', type=int, default=28672)
    a = ap.parse_args()
    got = open(a.dump, 'rb').read()
    if len(got) < 44 or got[:4] != b'RIFF' or got[36:40] != b'data':
        print('FAIL: %s is not a dump' % a.dump)
        return 1
    rate = struct.unpack('<I', got[24:28])[0]
    frames = struct.unpack('<I', got[40:44])[0] // 4
    if frames == 0:
        print('FAIL: the dump holds no music')
        return 1
    ref_path = a.dump + '.host.wav'
    r = subprocess.run([a.synth_test, a.dls, a.wad, a.song, '1', 'wav', ref_path, 'master', str(a.master),
                        'rate', str(rate), 'frames', str(frames)], capture_output=True, text=True)
    if r.returncode:
        print('FAIL: synth_test: %s' % r.stderr.strip())
        return 1
    ref = open(ref_path, 'rb').read()
    print('dump: %d frames at %d Hz (%.1f s); host: %s' % (frames, rate, frames / float(rate), r.stdout.strip()))
    if got == ref:
        print('RESULT: ok, byte for byte the host\'s render')
        return 0
    n = min(len(got), len(ref))
    k = next((i for i in range(n) if got[i] != ref[i]), n)
    print('FAIL: the first difference at byte %d (frame %d, %.3f s), lengths %d/%d'
          % (k, (k - 44) // 4, (k - 44) / 4.0 / rate, len(got), len(ref)))
    return 1


if __name__ == '__main__':
    sys.exit(main())
