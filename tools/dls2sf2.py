#!/usr/bin/env python3
"""dls2sf2.py <in.dls> <out.sf2> -- a DLS sound bank as a SoundFont 2 (host tool).

Doom 64's music is 24 MIDI songs whose programs 0..53 select the presets of
the remaster's DOOMSND.DLS (33 sampled textures). mt32-pi's FluidSynth only
loads SoundFonts (its scan wants RIFF "sfbk"; libinstpatch is off), so the
player's own DOOMSND.DLS goes onto its SD card as DOOMSND.SF2: the songs,
sent unchanged through camd.library, then play with the original sounds.
The SoundFont is made from the player's own game files and is never shipped
or committed.

What is converted (all that DOOMSND.DLS uses; anything else is reported):
- each wave (16-bit or 8-bit PCM, mono) once into the sample data, 46 zero
  points after it as the SoundFont specification asks; a sample header per
  wave/root-key/loop combination the regions use;
- each instrument as an instrument plus a preset of the same bank/program
  (the DLS drum flag -> bank 128); the instrument's art1/art2 connections
  without a source as its global zone: EG1 attack, decay, sustain, release
  and hold, pan, attenuation, LFO frequency/delay, EG2 times and the
  pitch/filter depths that have a SoundFont generator;
- each region as a zone: key and velocity range, the region's wsmp (root
  key, fine tune, attenuation, the loop: sampleModes 1 or 0), the wave.
The default modulators of the two formats agree for what the songs use
(velocity, CC7, CC10, CC11, pitch wheel with RPN 0, CC1 vibrato).

Units: DLS times are time cents x 65536 (0x80000000 = no time), SoundFont
times time cents (-12000 = none); DLS gains 1/655360 dB, SoundFont
attenuation centibels; DLS pan and sustain 0.1% x 65536, SoundFont pan
0.1% (-500..500) and sustain centibels of attenuation.

Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
"""
import math
import struct
import sys

# DLS connection destinations (DLS Level 1/2)
DST_ATTENUATION = 0x0001
DST_PITCH = 0x0003
DST_PAN = 0x0004
DST_LFO_FREQUENCY = 0x0104
DST_LFO_STARTDELAY = 0x0105
DST_EG1_ATTACKTIME = 0x0206
DST_EG1_DECAYTIME = 0x0207
DST_EG1_RELEASETIME = 0x0209
DST_EG1_SUSTAINLEVEL = 0x020A
DST_EG1_DELAYTIME = 0x020B
DST_EG1_HOLDTIME = 0x020C
DST_EG2_ATTACKTIME = 0x030A
DST_EG2_DECAYTIME = 0x030B
DST_EG2_RELEASETIME = 0x030D
DST_EG2_SUSTAINLEVEL = 0x030E
DST_EG2_DELAYTIME = 0x030F
DST_EG2_HOLDTIME = 0x0310
DST_FILTER_CUTOFF = 0x0500
DST_FILTER_Q = 0x0501

# SoundFont 2 generators
G_PAN = 17
G_DELAY_MOD_LFO = 21
G_FREQ_MOD_LFO = 22
G_DELAY_MOD_ENV = 25
G_ATTACK_MOD_ENV = 26
G_HOLD_MOD_ENV = 27
G_DECAY_MOD_ENV = 28
G_SUSTAIN_MOD_ENV = 29
G_RELEASE_MOD_ENV = 30
G_DELAY_VOL_ENV = 33
G_ATTACK_VOL_ENV = 34
G_HOLD_VOL_ENV = 35
G_DECAY_VOL_ENV = 36
G_SUSTAIN_VOL_ENV = 37
G_RELEASE_VOL_ENV = 38
G_INSTRUMENT = 41
G_KEY_RANGE = 43
G_VEL_RANGE = 44
G_INITIAL_FILTER_FC = 8
G_INITIAL_FILTER_Q = 9
G_INITIAL_ATTENUATION = 48
G_FINE_TUNE = 52
G_SAMPLE_ID = 53
G_SAMPLE_MODES = 54
G_OVERRIDING_ROOT_KEY = 58

PAD_POINTS = 46


def die(msg):
    sys.stderr.write('dls2sf2: %s\n' % msg)
    sys.exit(1)


class Dls:
    def __init__(self, data):
        self.d = data
        if data[:4] != b'RIFF' or data[8:12] != b'DLS ':
            die('not a DLS file (RIFF form "DLS ")')
        self.instruments = []
        self.waves = []         # (name, rate, bits, pcm16 bytes, wsmp)
        self.cues = []
        self.unhandled = {}
        wvpl = None
        for cid, q, ln in self.chunks(12, len(data)):
            if cid == b'LIST' and data[q:q + 4] == b'lins':
                for c2, q2, l2 in self.chunks(q + 4, q + ln):
                    if c2 == b'LIST' and data[q2:q2 + 4] == b'ins ':
                        self.instruments.append(self.instrument(q2 + 4, q2 + l2))
            elif cid == b'ptbl':
                cb, n = struct.unpack('<II', data[q:q + 8])
                self.cues = list(struct.unpack('<%dI' % n, data[q + cb:q + cb + 4 * n]))
            elif cid == b'LIST' and data[q:q + 4] == b'wvpl':
                wvpl = (q + 4, q + ln)
        if wvpl is None:
            die('no wave pool (wvpl)')
        by_offset = {}
        for c2, q2, l2 in self.chunks(*wvpl):
            if c2 == b'LIST' and data[q2:q2 + 4] == b'wave':
                by_offset[q2 - 8 - wvpl[0]] = len(self.waves)
                self.waves.append(self.wave(q2 + 4, q2 + l2))
        if self.cues:
            try:
                self.cue_wave = [by_offset[o] for o in self.cues]
            except KeyError as e:
                die('pool table offset %s names no wave' % e)
        else:
            self.cue_wave = list(range(len(self.waves)))

    def chunks(self, p, end):
        d = self.d
        while p + 8 <= end:
            cid = d[p:p + 4]
            ln = struct.unpack('<I', d[p + 4:p + 8])[0]
            yield cid, p + 8, ln
            p += 8 + ln + (ln & 1)

    def info_name(self, q, end):
        for cid, q2, l2 in self.chunks(q, end):
            if cid == b'INAM':
                return self.d[q2:q2 + l2].split(b'\0')[0].decode('latin-1')
        return ''

    def wsmp(self, q):
        cb, unity, fine, gain, opts, nloops = struct.unpack('<IHhiII', self.d[q:q + 20])
        loop = None
        if nloops:
            lcb, ltype, lstart, llen = struct.unpack('<IIII', self.d[q + cb:q + cb + 16])
            loop = (ltype, lstart, llen)
        return {'unity': unity, 'fine': fine, 'gain': gain, 'loop': loop}

    def art(self, q):
        cb, n = struct.unpack('<II', self.d[q:q + 8])
        out = []
        for i in range(n):
            out.append(struct.unpack('<HHHHi', self.d[q + cb + 12 * i:q + cb + 12 * i + 12]))
        return out

    def instrument(self, p, end):
        ins = {'name': '', 'bank': 0, 'program': 0, 'regions': [], 'art': []}
        for cid, q, ln in self.chunks(p, end):
            if cid == b'insh':
                nreg, bank, prog = struct.unpack('<III', self.d[q:q + 12])
                ins['bank'], ins['program'] = bank, prog
            elif cid == b'LIST' and self.d[q:q + 4] in (b'lart', b'lar2'):
                for c2, q2, l2 in self.chunks(q + 4, q + ln):
                    if c2 in (b'art1', b'art2'):
                        ins['art'] += self.art(q2)
            elif cid == b'LIST' and self.d[q:q + 4] == b'lrgn':
                for c2, q2, l2 in self.chunks(q + 4, q + ln):
                    if c2 == b'LIST' and self.d[q2:q2 + 4] in (b'rgn ', b'rgn2'):
                        ins['regions'].append(self.region(q2 + 4, q2 + l2))
            elif cid == b'LIST' and self.d[q:q + 4] == b'INFO':
                ins['name'] = self.info_name(q + 4, q + ln)
        return ins

    def region(self, p, end):
        rg = {'keys': (0, 127), 'vels': (0, 127), 'wsmp': None, 'cue': None, 'art': []}
        for cid, q, ln in self.chunks(p, end):
            if cid == b'rgnh':
                klo, khi, vlo, vhi = struct.unpack('<HHHH', self.d[q:q + 8])
                rg['keys'], rg['vels'] = (klo, khi), (vlo, vhi)
            elif cid == b'wsmp':
                rg['wsmp'] = self.wsmp(q)
            elif cid == b'wlnk':
                opts, group, chan, cue = struct.unpack('<HHII', self.d[q:q + 12])
                rg['cue'] = cue
            elif cid == b'LIST' and self.d[q:q + 4] in (b'lart', b'lar2'):
                for c2, q2, l2 in self.chunks(q + 4, q + ln):
                    if c2 in (b'art1', b'art2'):
                        rg['art'] += self.art(q2)
        if rg['cue'] is None:
            die('a region without a wave link')
        return rg

    def wave(self, p, end):
        name, rate, bits, chans, pcm, ws = '', 0, 16, 1, b'', None
        for cid, q, ln in self.chunks(p, end):
            if cid == b'fmt ':
                tag, chans, rate, _, _, bits = struct.unpack('<HHIIHH', self.d[q:q + 16])
                if tag != 1:
                    die('wave format %d (only PCM)' % tag)
            elif cid == b'data':
                pcm = self.d[q:q + ln]
            elif cid == b'wsmp':
                ws = self.wsmp(q)
            elif cid == b'LIST' and self.d[q:q + 4] == b'INFO':
                name = self.info_name(q + 4, q + ln)
        if chans != 1:
            die('wave "%s": %d channels (only mono)' % (name, chans))
        if bits == 8:
            pcm = b''.join(struct.pack('<h', (b - 128) << 8) for b in pcm)
        elif bits != 16:
            die('wave "%s": %d bits' % (name, bits))
        return (name, rate, pcm, ws)


def r16(x):
    """x / 65536 rounded half up, in integers (GOGExtract's gx_dls2sf2.c
    rounds the same way, so both write the same bytes)"""
    return (x + 32768) >> 16


def sustain_cb(permille):
    """a sustain level of 1..1000 permille as centibels of attenuation;
    gx_dls2sf2.c holds this function's values as a table (no floating
    point in GOGExtract)"""
    return min(1440, int(math.floor(-200.0 * math.log10(permille / 1000.0) + 0.5)))


def tc(scale):
    """DLS time (time cents x 65536) -> SoundFont time cents"""
    if scale == -0x80000000:
        return -12000
    return max(-12000, min(8000, r16(scale)))


def articulation_gens(conns, unhandled):
    gens = {}
    for src, ctl, dst, trn, scale in conns:
        if src != 0 or ctl != 0:
            unhandled[('connection with a source', hex(src), hex(ctl), hex(dst))] = 1
            continue
        if dst == DST_EG1_ATTACKTIME:
            gens[G_ATTACK_VOL_ENV] = tc(scale)
        elif dst == DST_EG1_DECAYTIME:
            gens[G_DECAY_VOL_ENV] = tc(scale)
        elif dst == DST_EG1_RELEASETIME:
            gens[G_RELEASE_VOL_ENV] = tc(scale)
        elif dst == DST_EG1_DELAYTIME:
            gens[G_DELAY_VOL_ENV] = tc(scale)
        elif dst == DST_EG1_HOLDTIME:
            gens[G_HOLD_VOL_ENV] = tc(scale)
        elif dst == DST_EG1_SUSTAINLEVEL:
            permille = max(0, min(1000, r16(scale)))
            gens[G_SUSTAIN_VOL_ENV] = 1440 if permille <= 0 else sustain_cb(permille)
        elif dst == DST_EG2_ATTACKTIME:
            gens[G_ATTACK_MOD_ENV] = tc(scale)
        elif dst == DST_EG2_DECAYTIME:
            gens[G_DECAY_MOD_ENV] = tc(scale)
        elif dst == DST_EG2_RELEASETIME:
            gens[G_RELEASE_MOD_ENV] = tc(scale)
        elif dst == DST_EG2_DELAYTIME:
            gens[G_DELAY_MOD_ENV] = tc(scale)
        elif dst == DST_EG2_HOLDTIME:
            gens[G_HOLD_MOD_ENV] = tc(scale)
        elif dst == DST_EG2_SUSTAINLEVEL:
            gens[G_SUSTAIN_MOD_ENV] = max(0, min(1000, 1000 - r16(scale)))
        elif dst == DST_PAN:
            gens[G_PAN] = max(-500, min(500, r16(scale)))
        elif dst == DST_ATTENUATION:
            gens[G_INITIAL_ATTENUATION] = max(0, min(1440, r16(-scale)))
        elif dst == DST_LFO_FREQUENCY:
            # DLS absolute pitch (1200 log2(f/440) + 6900) x 65536; SoundFont
            # absolute cents (8.176 Hz = 0): the same scale
            gens[G_FREQ_MOD_LFO] = max(-16000, min(4500, r16(scale)))
        elif dst == DST_LFO_STARTDELAY:
            gens[G_DELAY_MOD_LFO] = tc(scale)
        elif dst == DST_FILTER_CUTOFF:
            gens[G_INITIAL_FILTER_FC] = max(1500, min(13500, r16(scale)))
        elif dst == DST_FILTER_Q:
            gens[G_INITIAL_FILTER_Q] = max(0, min(960, r16(scale)))
        else:
            unhandled[('destination', hex(dst))] = 1
    return gens


def name20(s):
    return s.encode('latin-1', 'replace')[:19].ljust(20, b'\0')


def chunk(cid, payload):
    if len(payload) & 1:
        payload += b'\0'
    return cid + struct.pack('<I', len(payload)) + payload


def list_chunk(typ, payload):
    return chunk(b'LIST', typ + payload)


def gen(oper, amount):
    if oper in (G_KEY_RANGE, G_VEL_RANGE):
        return struct.pack('<HBB', oper, amount[0], amount[1])
    if oper in (G_INSTRUMENT, G_SAMPLE_ID, G_SAMPLE_MODES, G_OVERRIDING_ROOT_KEY):
        return struct.pack('<HH', oper, amount)
    return struct.pack('<Hh', oper, amount)


def convert(dls, bank_name):
    unhandled = dls.unhandled
    # sample data: every wave once
    smpl = bytearray()
    wave_pos = []
    for name, rate, pcm, ws in dls.waves:
        start = len(smpl) // 2
        smpl += pcm
        end = len(smpl) // 2
        smpl += b'\0' * (2 * PAD_POINTS)
        wave_pos.append((start, end))

    shdrs = []
    shdr_index = {}

    def sample_for(wave, unity, fine, loop):
        key = (wave, unity, fine, loop)
        if key in shdr_index:
            return shdr_index[key]
        name, rate, pcm, ws = dls.waves[wave]
        start, end = wave_pos[wave]
        if loop:
            ltype, lstart, llen = loop
            if ltype != 0:
                unhandled[('loop type', ltype)] = 1
            ls, le = start + lstart, start + lstart + llen
            if le > end:
                die('wave "%s": loop past its end' % name)
        else:
            ls, le = start, end
        first = not any(k[0] == wave for k in shdr_index)
        label = name if first else '%s_%d' % (name, len(shdrs))
        shdr_index[key] = len(shdrs)
        shdrs.append(struct.pack('<20sIIIIIBbHH', name20(label), start, end, ls, le, rate,
                                 min(127, unity), max(-99, min(99, fine)), 0, 1))
        return shdr_index[key]

    insts, ibag, igen = [], [], []
    phdrs, pbag, pgen = [], [], []
    for n, ins in enumerate(dls.instruments):
        insts.append(struct.pack('<20sH', name20(ins['name'] or 'INST_%03d' % n), len(ibag)))
        glob = articulation_gens(ins['art'], unhandled)
        if glob:
            ibag.append(struct.pack('<HH', len(igen), 0))
            for oper in sorted(glob):
                igen.append(gen(oper, glob[oper]))
        for rg in ins['regions']:
            ws = rg['wsmp']
            wave = dls.cue_wave[rg['cue']]
            if ws is None:
                ws = dls.waves[wave][3] or {'unity': 60, 'fine': 0, 'gain': 0, 'loop': None}
            # wsmp's sFineTune taken as cents, as libinstpatch reads it (every
            # region of DOOMSND.DLS has 0)
            fine = max(-99, min(99, ws['fine']))
            idx = sample_for(wave, ws['unity'], 0, ws['loop'])
            ibag.append(struct.pack('<HH', len(igen), 0))
            igen.append(gen(G_KEY_RANGE, rg['keys']))
            igen.append(gen(G_VEL_RANGE, rg['vels']))
            zone = articulation_gens(rg['art'], unhandled)
            for oper in sorted(zone):
                igen.append(gen(oper, zone[oper]))
            if ws['gain']:
                igen.append(gen(G_INITIAL_ATTENUATION, max(0, min(1440, r16(-ws['gain'])))))
            if fine:
                igen.append(gen(G_FINE_TUNE, fine))
            igen.append(gen(G_OVERRIDING_ROOT_KEY, min(127, ws['unity'])))
            igen.append(gen(G_SAMPLE_MODES, 1 if ws['loop'] else 0))
            igen.append(gen(G_SAMPLE_ID, idx))
        bank = 128 if ins['bank'] & 0x80000000 else (ins['bank'] >> 8) & 0x7f
        phdrs.append(struct.pack('<20sHHHIII', name20(ins['name'] or 'PRESET_%03d' % n),
                                 ins['program'] & 0x7f, bank, len(pbag), 0, 0, 0))
        pbag.append(struct.pack('<HH', len(pgen), 0))
        pgen.append(gen(G_INSTRUMENT, n))

    # terminal records
    insts.append(struct.pack('<20sH', name20('EOI'), len(ibag)))
    ibag.append(struct.pack('<HH', len(igen), 0))
    igen.append(struct.pack('<HH', 0, 0))
    phdrs.append(struct.pack('<20sHHHIII', name20('EOP'), 0, 0, len(pbag), 0, 0, 0))
    pbag.append(struct.pack('<HH', len(pgen), 0))
    pgen.append(struct.pack('<HH', 0, 0))
    shdrs.append(struct.pack('<20sIIIIIBbHH', name20('EOS'), 0, 0, 0, 0, 0, 0, 0, 0, 0))
    mod_end = b'\0' * 10

    info = (chunk(b'ifil', struct.pack('<HH', 2, 1)) + chunk(b'isng', b'EMU8000\0') +
            chunk(b'INAM', bank_name.encode('latin-1') + b'\0') +
            chunk(b'ISFT', b'dls2sf2 (Doom 64 for AmigaOS)\0'))
    pdta = (chunk(b'phdr', b''.join(phdrs)) + chunk(b'pbag', b''.join(pbag)) +
            chunk(b'pmod', mod_end) + chunk(b'pgen', b''.join(pgen)) +
            chunk(b'inst', b''.join(insts)) + chunk(b'ibag', b''.join(ibag)) +
            chunk(b'imod', mod_end) + chunk(b'igen', b''.join(igen)) +
            chunk(b'shdr', b''.join(shdrs)))
    body = b'sfbk' + list_chunk(b'INFO', info) + list_chunk(b'sdta', chunk(b'smpl', bytes(smpl))) + \
        list_chunk(b'pdta', pdta)
    return b'RIFF' + struct.pack('<I', len(body)) + body, len(dls.instruments), len(dls.waves), len(shdrs) - 1


def main():
    if len(sys.argv) != 3:
        sys.stderr.write(__doc__)
        return 2
    dls = Dls(open(sys.argv[1], 'rb').read())
    out, ninst, nwave, nsamp = convert(dls, 'DOOM 64 (from DOOMSND.DLS)')
    open(sys.argv[2], 'wb').write(out)
    print('dls2sf2: %d presets, %d waves, %d sample headers -> %s (%d bytes)'
          % (ninst, nwave, nsamp, sys.argv[2], len(out)))
    for k in sorted(dls.unhandled, key=str):
        print('dls2sf2: not converted: %s' % (k,))
    return 0


if __name__ == '__main__':
    sys.exit(main())
