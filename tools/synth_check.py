#!/usr/bin/env python3
"""synth_check.py <synth_test> <DOOMSND.DLS> <DOOM64.WAD> [--seconds 240] [--render DIR] [--master Q16]

gmake synth-check: amiga/smf_seq.c and amiga/dls_synth.c on the host
(docs/concept-dls-synth.md).

1. The sequencer: for each of the 24 songs between DM_START and DM_END,
   test/host/synth_test's channel messages against tools/midi_check.py's
   reference player (the one MusicCamd's captures are checked with) over
   --seconds: the same messages in the same order, each within one sample
   of the reference's time (the reference counts in floating point
   microseconds, the sequencer in 16.16 samples).
2. With --render DIR: every song rendered to DIR/<SONG>.wav (22,050 Hz,
   16-bit stereo) through the synthesizer, with its peak, clipping, RMS and
   the most voices sounding at once.

Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
"""
import argparse
import os
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import midi_check  # noqa: E402

RATE = 22050


def songs(wad_path):
    d = open(wad_path, 'rb').read()
    n, off = struct.unpack('<4xII', d[:12])
    names = [struct.unpack('<ii8s', d[off + 16 * i:off + 16 * i + 16])[2].rstrip(b'\0').decode('latin-1')
             for i in range(n)]
    s, e = names.index('DM_START'), names.index('DM_END')
    return names[s + 1:e]


def check_events(a, name):
    ref = midi_check.reference(midi_check.song(a.wad, name), 100, a.seconds, None)[16:]
    out = subprocess.run([a.synth_test, a.dls, a.wad, name, str(a.seconds), 'events'],
                         capture_output=True, text=True, check=True).stdout.split('\n')
    got = []
    for line in out:
        if line:
            p = [int(x) for x in line.split()]
            got.append((p[0], bytes(p[1:4]) if (p[1] & 0xf0) not in (0xc0, 0xd0) else bytes(p[1:3])))
    # the reference stops at events after --seconds; the sequencer at the
    # sample: compare what both have
    n = min(len(ref), len(got))
    if abs(len(ref) - len(got)) > 1:
        return 'FAIL: %d messages, the reference %d' % (len(got), len(ref))
    worst = 0
    for k in range(n):
        if got[k][1] != ref[k][1]:
            return 'FAIL: message %d: %s, the reference %s' % (k, got[k][1].hex(), ref[k][1].hex())
        dt = abs(got[k][0] - int(ref[k][0] * RATE + 0.5))
        worst = max(worst, dt)
    if worst > 1:
        return 'FAIL: a message %d samples off the reference' % worst
    return 'ok: %d messages as the reference, times within %d sample' % (n, worst)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('synth_test')
    ap.add_argument('dls')
    ap.add_argument('wad')
    ap.add_argument('--seconds', type=float, default=240.0)
    ap.add_argument('--render')
    ap.add_argument('--master', type=int, default=65536)
    a = ap.parse_args()
    bad = 0
    names = songs(a.wad)
    for name in names:
        r = check_events(a, name)
        print('%-9s %s' % (name, r))
        if r.startswith('FAIL'):
            bad += 1
    if a.render:
        os.makedirs(a.render, exist_ok=True)
        for name in names:
            r = subprocess.run([a.synth_test, a.dls, a.wad, name, str(a.seconds), 'wav',
                                os.path.join(a.render, name + '.wav'), 'master', str(a.master)],
                               capture_output=True, text=True)
            print(r.stdout.strip() or r.stderr.strip())
            if r.returncode:
                bad += 1
    print('RESULT: %s' % ('ok' if bad == 0 else '%d failure(s)' % bad))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
