#!/usr/bin/env python3
"""mix_levels.py <dump.wav>... -- loudness of Doom64MixDump files (test/auto/MixLevels)

Per file: the RMS of 100 ms windows in dBFS -- the median and the 90th
percentile of the windows that are not silent (above -70 dBFS), the
loudest window, the peak and the clipped samples. The busy part of a scene
is its 90th percentile.

Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
"""
import array
import math
import struct
import sys


def read(path):
    d = open(path, 'rb').read()
    rate = struct.unpack('<I', d[24:28])[0]
    n = struct.unpack('<I', d[40:44])[0]
    a = array.array('h')
    a.frombytes(d[44:44 + n])
    if sys.byteorder == 'big':
        a.byteswap()
    return rate, a


def main():
    for path in sys.argv[1:]:
        rate, a = read(path)
        w = rate // 10 * 2
        rms = []
        for i in range(0, len(a) - w + 1, w):
            s = sum(x * x for x in a[i:i + w]) / w
            rms.append(10 * math.log10(s / 32768.0 ** 2) if s > 0 else -120.0)
        loud = sorted(r for r in rms if r > -70)
        peak = max(abs(x) for x in a) if a else 0
        clipped = sum(1 for x in a if x >= 32767 or x <= -32768)
        if not loud:
            print('%s: silent' % path)
            continue
        med = loud[len(loud) // 2]
        p90 = loud[min(len(loud) - 1, len(loud) * 9 // 10)]
        print('%s: %.1f s, windows %d of %d sounding, median %.1f dBFS, 90th %.1f, loudest %.1f, '
              'peak %.1f dBFS, %d clipped' % (path, len(a) / 2.0 / rate, len(loud), len(rms), med, p90,
                                              loud[-1], 20 * math.log10(peak / 32768.0) if peak else -120,
                                              clipped))


if __name__ == '__main__':
    main()
