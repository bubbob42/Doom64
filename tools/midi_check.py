#!/usr/bin/env python3
"""midi_check.py <capture> <DOOM64.WAD> <SONG>[,<SONG>...] [--volume 80] [--font 1] [--mt32pi | --gm] [--pause] [--switch]

Checks the MIDI Doom 64 sent through camd.library (tools/serial_capture.py's
capture of FS-UAE's serial port, test/auto/MusicCamd) against the song as
the WAD holds it, played by a reference of amiga/music_camd.c's player:
each track on its own, the earliest tick first (ties: the lower track),
Doom 64's loop events (meta 0x7F: 00 23 loop point, 00 20 jump back), the
tempo from FF 51, every CC7 scaled by the music volume, 16 x CC7 = 100
scaled when the song starts.

With --mt32pi: first F0 7D 02 <font> F7, ~4 s later F0 7D 03 01 F7 and the
song right after it; at the end All Notes Off and reset controllers on 16
channels, then F0 7D 03 00 F7.

With --gm (s_midi 2): first GM System On (F0 7E 7F 09 01 F7), the song
~0.1 s later, its program changes through the table gm_program, read from
amiga/music_camd.c.

With --pause (test/auto/MusicPause): in the song, 16 x CC7 = 0 (the
pause), no song event until the next 16 x CC7 (the resume), which gives
each channel its volume as the song left it (scaled); the song's times
after it later by the pause.

With --switch (test/auto/MusicSwitch: s_midi 1, then 2, then 0 while the
game runs): an mt32-pi session (font, mode 4 s later, the song right
after it), its end (notes off, MT-32 mode), a General MIDI session (GM
System On, the same song from its start with the table's programs), its
end (notes off); each song part against the reference.

Several songs (the game switched): the capture is split where all 16
channels get All Notes Off and reset controllers, and each part is checked
against its song.

Prints what matched, the first difference, and the timing (each event's
arrival against its song time).

Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
"""
import argparse
import os
import re
import struct
import sys


def gm_table():
    """amiga/music_camd.c's gm_program (the one table)"""
    src = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'amiga', 'music_camd.c'),
               encoding='latin-1').read()
    body = re.search(r'gm_program\[\d+\] = \{(.*?)\};', src, re.S).group(1)
    body = re.sub(r'/\*.*?\*/', '', body, flags=re.S)
    return [int(x) for x in body.replace('\n', ' ').split(',') if x.strip()]


def read_capture(path):
    out = []        # (time, byte)
    for line in open(path):
        p = line.split()
        if len(p) != 2:
            continue
        t = float(p[0])
        for i in range(0, len(p[1]), 2):
            out.append((t, int(p[1][i:i + 2], 16)))
    return out


def decode(stream):
    """(time, message bytes) with running status expanded; SysEx whole"""
    msgs = []
    run = None
    i = 0
    while i < len(stream):
        t, b = stream[i]
        if b == 0xf0:
            j = i + 1
            while j < len(stream) and stream[j][1] != 0xf7:
                j += 1
            msgs.append((t, bytes([x for _, x in stream[i:j + 1]])))
            i = j + 1
            continue
        if b >= 0xf8:
            i += 1
            continue
        if b & 0x80:
            run = b
            i += 1
        if run is None:
            i += 1
            continue
        n = 1 if (run & 0xf0) in (0xc0, 0xd0) else 2
        data = [x for _, x in stream[i:i + n]]
        if len(data) < n:
            break
        msgs.append((t, bytes([run] + data)))
        i += n
    return msgs


def song(wad_path, name):
    wad = open(wad_path, 'rb').read()
    count, table = struct.unpack('<ii', wad[4:12])
    for i in range(count):
        pos, size, nm = struct.unpack('<ii8s', wad[table + 16 * i:table + 16 * i + 16])
        if nm.rstrip(b'\0').decode('latin-1').upper() == name.upper():
            return wad[pos:pos + size]
    raise SystemExit('no lump %s' % name)


def reference(d, volume, seconds, gm=None):
    """the channel messages the player sends, with their song times"""
    hl = struct.unpack('>I', d[4:8])[0]
    ntr, div = struct.unpack('>HH', d[10:14])
    tracks = []
    p = 8 + hl
    for _ in range(ntr):
        tl = struct.unpack('>I', d[p + 4:p + 8])[0]
        tracks.append({'pos': p + 8, 'end': p + 8 + tl, 'jump': None, 'tick': 0, 'run': 0, 'on': True})
        p += 8 + tl

    def vlq(t):
        v = 0
        for _ in range(4):
            if t['pos'] >= t['end']:
                return None
            b = d[t['pos']]
            t['pos'] += 1
            v = (v << 7) | (b & 0x7f)
            if not b & 0x80:
                return v
        return None

    def delta(t):
        v = vlq(t)
        if v is None:
            t['on'] = False
        else:
            t['tick'] += v

    for t in tracks:
        delta(t)
    at_us, at_tick, us_tick = 0.0, 0, 500000.0 / div
    cc7 = [100] * 16

    def scaled(v):
        return (v * volume + 50) // 100

    out = [(0.0, bytes([0xb0 | ch, 7, scaled(100)])) for ch in range(16)]
    for _ in range(200000):
        live = [t for t in tracks if t['on']]
        if not live:
            break
        t = min(live, key=lambda x: (x['tick'], tracks.index(x)))
        when = (at_us + (t['tick'] - at_tick) * us_tick) / 1e6
        if when > seconds:
            break
        b = d[t['pos']]
        if b & 0x80:
            st = b
            t['pos'] += 1
            if st < 0xf0:
                t['run'] = st
        else:
            st = t['run']
        if st == 0xff:
            mt = d[t['pos']]
            t['pos'] += 1
            ln = vlq(t)
            data = d[t['pos']:t['pos'] + ln]
            t['pos'] += ln
            if mt == 0x51 and ln == 3:
                tempo = (data[0] << 16) | (data[1] << 8) | data[2]
                if tempo:
                    at_us = at_us + (t['tick'] - at_tick) * us_tick
                    at_tick = t['tick']
                    us_tick = tempo / div
            elif mt == 0x2f:
                t['on'] = False
                continue
            elif mt == 0x7f and ln >= 2 and data[0] == 0:
                if data[1] == 0x23:
                    t['jump'] = t['pos']
                elif data[1] == 0x20 and t['jump'] is not None:
                    t['pos'] = t['jump']
        elif st in (0xf0, 0xf7):
            ln = vlq(t)
            t['pos'] += ln
        else:
            n = 1 if (st & 0xf0) in (0xc0, 0xd0) else 2
            d1 = d[t['pos']] & 0x7f
            d2 = (d[t['pos'] + 1] & 0x7f) if n == 2 else 0
            t['pos'] += n
            if (st & 0xf0) == 0xb0 and d1 == 7:
                cc7[st & 15] = d2
                d2 = scaled(d2)
            if gm is not None and (st & 0xf0) == 0xc0 and d1 < len(gm):
                d1 = gm[d1]
            out.append((when, bytes([st, d1]) if n == 1 else bytes([st, d1, d2])))
        delta(t)
    return out


def check_switch(a, msgs):
    off = [bytes([0xb0 | ch, c, 0]) for ch in range(16) for c in (123, 121)]
    mode = bytes([0xf0, 0x7d, 0x03, 0x01, 0xf7])
    font = bytes([0xf0, 0x7d, 0x02, a.font, 0xf7])
    mt32 = bytes([0xf0, 0x7d, 0x03, 0x00, 0xf7])
    gmon = bytes([0xf0, 0x7e, 0x7f, 0x09, 0x01, 0xf7])
    bad = 0

    def find(seq, start):
        for j in range(start, len(msgs) - len(seq) + 1):
            if [m for _, m in msgs[j:j + len(seq)]] == seq:
                return j
        return None

    j_font = find([font], 0)
    j_mode = find([mode], (j_font or 0) + 1)
    j_off1 = find(off, (j_mode or 0) + 1)
    if None in (j_mode, j_font, j_off1) or j_off1 + 32 >= len(msgs) or msgs[j_off1 + 32][1] != mt32:
        print('FAIL: the mt32-pi session (font, mode, notes off + MT-32 mode) not found')
        return 1
    j_gm = j_off1 + 33
    if j_gm >= len(msgs) or msgs[j_gm][1] != gmon:
        print('FAIL: no GM System On after the mt32-pi session')
        return 1
    j_off2 = find(off, j_gm + 1)
    if j_off2 is None:
        print('FAIL: the General MIDI session has no end')
        return 1
    print('mt32-pi session: font at %.2f s, mode %.2f s later, ended at %.2f s (notes off, MT-32 mode)'
          % (msgs[j_font][0], msgs[j_mode][0] - msgs[j_font][0], msgs[j_off1][0]))
    print('General MIDI session: GM System On %.2f s after that, ended at %.2f s (notes off)'
          % (msgs[j_gm][0] - msgs[j_off1 + 32][0], msgs[j_off2][0]))
    if not 3.5 <= msgs[j_mode][0] - msgs[j_font][0] <= 6.0:
        print('FAIL: the mode should follow the font by ~4 s')
        bad += 1
    if j_off2 + 32 != len(msgs):
        print('FAIL: %d messages after the General MIDI session' % (len(msgs) - j_off2 - 32))
        bad += 1
    wad_song = song(a.wad, a.song)
    for name, part, gm, start_after in (('mt32-pi', msgs[j_mode + 1:j_off1], None, msgs[j_mode][0]),
                                        ('General MIDI', msgs[j_gm + 1:j_off2], gm_table(), msgs[j_gm][0])):
        if not part:
            print('FAIL: the %s session played nothing' % name)
            bad += 1
            continue
        t0 = part[0][0]
        ref = reference(wad_song, a.volume, part[-1][0] - t0 + 1.0, gm)
        n = min(len(part), len(ref))
        diff = next((k for k in range(n) if part[k][1] != ref[k][1]), None)
        if diff is not None:
            print('FAIL: %s message %d: got %s, want %s' % (name, diff, part[diff][1].hex(), ref[diff][1].hex()))
            bad += 1
        else:
            print('%s: the song from its start %.2f s after the %s, %d messages as the reference'
                  % (name, t0 - start_after, 'mode' if gm is None else 'GM System On', n))
    print('RESULT: %s' % ('ok' if bad == 0 else '%d failure(s)' % bad))
    return 1 if bad else 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('capture')
    ap.add_argument('wad')
    ap.add_argument('song')
    ap.add_argument('--volume', type=int, default=80)
    ap.add_argument('--font', type=int, default=1)
    ap.add_argument('--mt32pi', action='store_true')
    ap.add_argument('--gm', action='store_true')
    ap.add_argument('--pause', action='store_true')
    ap.add_argument('--switch', action='store_true')
    a = ap.parse_args()

    msgs = decode(read_capture(a.capture))
    print('%d messages captured' % len(msgs))
    if a.switch:
        return check_switch(a, msgs)
    bad = 0
    i = 0
    if a.mt32pi:
        want = [bytes([0xf0, 0x7d, 0x02, a.font, 0xf7]), bytes([0xf0, 0x7d, 0x03, 0x01, 0xf7])]
        if len(msgs) < 2 or msgs[0][1] != want[0] or msgs[1][1] != want[1]:
            print('FAIL: the mt32-pi switches: %s' % [m.hex() for _, m in msgs[:2]])
            return 1
        print('mt32-pi: font %d at %.2f s, SoundFont mode %.2f s later' % (a.font, msgs[0][0], msgs[1][0] - msgs[0][0]))
        if not 3.5 <= msgs[1][0] - msgs[0][0] <= 6.0:
            print('FAIL: the mode should follow the font by ~4 s')
            bad += 1
        i = 2
    gm = None
    if a.gm:
        gm = gm_table()
        if not msgs or msgs[0][1] != bytes([0xf0, 0x7e, 0x7f, 0x09, 0x01, 0xf7]):
            print('FAIL: no GM System On first: %s' % [m.hex() for _, m in msgs[:1]])
            return 1
        print('General MIDI: GM System On at %.2f s; the table: %d programs' % (msgs[0][0], len(gm)))
        i = 1
    # the song: up to the notes-off at the end
    end = len(msgs)
    k = len(msgs) - 1
    tail = []
    while k >= i and (msgs[k][1][0] & 0xf0 == 0xb0 and msgs[k][1][1] in (121, 123) or msgs[k][1][0] == 0xf0):
        tail.insert(0, msgs[k][1])
        k -= 1
    end = k + 1
    body = msgs[i:end]
    # split at the notes-off blocks between songs (16 x CC123 + CC121)
    off = [bytes([0xb0 | ch, c, 0]) for ch in range(16) for c in (123, 121)]
    parts, cur, j = [], [], 0
    while j < len(body):
        if [m for _, m in body[j:j + 32]] == off:
            parts.append(cur)
            cur = []
            j += 32
            continue
        cur.append(body[j])
        j += 1
    parts.append(cur)
    parts = [p for p in parts if p]
    names = a.song.split(',')
    if len(parts) != len(names):
        print('FAIL: %d song parts captured, %d songs named' % (len(parts), len(names)))
        return 1
    for k, (got, name) in enumerate(zip(parts, names)):
        t0 = got[0][0]
        if k == 0 and a.mt32pi:
            gap = t0 - msgs[1][0]
            print('song start %.2f s after the mode' % gap)
            if not 0.0 <= gap <= 1.0:
                print('FAIL: the song should start right after the mode')
                bad += 1
        if k == 0 and a.gm:
            gap = t0 - msgs[0][0]
            print('song start %.2f s after GM System On' % gap)
            if not 0.05 <= gap <= 1.5:
                print('FAIL: the song should start ~0.1 s after GM System On')
                bad += 1
        shift_from, shift = None, 0.0
        if a.pause and k == 0:
            # the blocks of 16 x CC7 after the song's first one
            def block(j):
                if j + 16 > len(got):
                    return None
                vals = []
                for ch in range(16):
                    m = got[j + ch][1]
                    if len(m) != 3 or m[0] != 0xb0 | ch or m[1] != 7:
                        return None
                    vals.append(m[2])
                return vals
            jp = next((j for j in range(16, len(got)) if block(j) == [0] * 16), None)
            if jp is None:
                print('FAIL: no pause (16 x CC7 = 0) in the song')
                bad += 1
            else:
                jr = jp + 16
                rv = block(jr)
                if rv is None:
                    print('FAIL: a song event during the pause: %s' % got[jr][1].hex())
                    bad += 1
                else:
                    shift = got[jr][0] - got[jp][0]
                    print('pause at %.2f s of the song, %.2f s long: every CC7 to 0, nothing sent until the resume'
                          % (got[jp][0] - t0, shift))
                    resume_vals = rv
                    got = got[:jp] + got[jr + 16:]
                    shift_from = jp
        ref = reference(song(a.wad, name), a.volume, got[-1][0] - t0 - shift + 1.0, gm)
        if shift_from is not None:
            # the resume's volumes: each channel's last (scaled) CC7 before the pause
            last = {}
            for when, m in ref[:shift_from]:
                if len(m) == 3 and m[0] & 0xf0 == 0xb0 and m[1] == 7:
                    last[m[0] & 15] = m[2]
            want_rv = [last.get(ch, (100 * a.volume + 50) // 100) for ch in range(16)]
            if resume_vals == want_rv:
                print("resume: each channel's volume back as the song left it")
            else:
                print("FAIL: the resume's volumes %s, want %s" % (resume_vals, want_rv))
                bad += 1
        n = min(len(got), len(ref))
        first = None
        worst = 0.0
        for jj in range(n):
            if got[jj][1] != ref[jj][1]:
                first = jj
                break
            late = shift if (shift_from is not None and jj >= shift_from) else 0.0
            worst = max(worst, abs((got[jj][0] - t0 - late) - ref[jj][0]))
        if first is not None:
            print('FAIL: %s message %d differs: got %s, want %s' % (name, first, got[first][1].hex(), ref[first][1].hex()))
            print('  context got:  %s' % [m.hex() for _, m in got[max(0, first - 3):first + 3]])
            print('  context want: %s' % [m.hex() for _, m in ref[max(0, first - 3):first + 3]])
            bad += 1
        else:
            print('%s: %d messages, all as the reference (%.1f s of the song from %.1f s); timing within %.0f ms'
                  % (name, n, got[n - 1][0] - t0, t0, worst * 1000))
            if len(got) > len(ref):
                print('  (%d more captured than the reference reached)' % (len(got) - len(ref)))
    want_tail = []
    for ch in range(16):
        want_tail += [bytes([0xb0 | ch, 123, 0]), bytes([0xb0 | ch, 121, 0])]
    if a.mt32pi:
        want_tail.append(bytes([0xf0, 0x7d, 0x03, 0x00, 0xf7]))
    if tail[-len(want_tail):] == want_tail:
        print('end: all notes off and reset controllers on 16 channels%s' % (', MT-32 mode again' if a.mt32pi else ''))
    else:
        print('FAIL: the end: %s' % [m.hex() for m in tail[-6:]])
        bad += 1
    print('RESULT: %s' % ('ok' if bad == 0 else '%d failure(s)' % bad))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
