#!/usr/bin/env python3
"""gen_synth_tables.py > amiga/synth_tables.h

The tables amiga/dls_synth.c reads instead of computing logarithms and
powers at run time: the 68060's FPU and the host's round the last bit
differently, and the synthesizer must give the same bytes on both (the
FS-UAE test compares the game's music with the host's render). Made once,
committed; run again only when a formula here changes.

  synth_cb_amp[0..1440]    amplitude of an attenuation in centibels, Q16
                           (65535 for 0 cB): 65536 * 10^(-cB / 200)
  synth_concave_cb[0..127] the SoundFont's default modulators for velocity,
                           CC7 and CC11 (negative unipolar concave, 960 cB):
                           -400 log10(v / 127) centibels, 960 for v = 0
  synth_pow2_cents[0..1199] 65536 * 2^(c / 1200): pitch and time cents
  synth_pan_q15[0..1000]   sine pan law (as FluidSynth's table): the right
                           gain of pan p = -500..500 at [p + 500], Q15; the
                           left one at [500 - p]

Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
"""
import math


def table(name, ctype, values, per_line=10):
    out = ['static const %s %s[%d] = {' % (ctype, name, len(values))]
    for i in range(0, len(values), per_line):
        out.append('\t' + ', '.join(str(v) for v in values[i:i + per_line]) + ',')
    out.append('};')
    return '\n'.join(out)


def main():
    cb_amp = [min(65535, int(math.floor(65536.0 * 10.0 ** (-cb / 200.0) + 0.5))) for cb in range(1441)]
    concave = [960] + [min(960, int(math.floor(-400.0 * math.log10(v / 127.0) + 0.5))) for v in range(1, 128)]
    pow2 = [int(math.floor(65536.0 * 2.0 ** (c / 1200.0) + 0.5)) for c in range(1200)]
    pan = [int(math.floor(32767.0 * math.sin(i * math.pi / 2.0 / 1000.0) + 0.5)) for i in range(1001)]
    print('/* synth_tables.h -- made by tools/gen_synth_tables.py; do not edit */')
    print('#ifndef SYNTH_TABLES_H')
    print('#define SYNTH_TABLES_H')
    print()
    print(table('synth_cb_amp', 'unsigned short', cb_amp))
    print()
    print(table('synth_concave_cb', 'short', concave, 16))
    print()
    print(table('synth_pow2_cents', 'int', pow2, 8))
    print()
    print(table('synth_pan_q15', 'short', pan, 12))
    print()
    print('#endif')


if __name__ == '__main__':
    main()
