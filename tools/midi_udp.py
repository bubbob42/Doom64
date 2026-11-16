#!/usr/bin/env python3
"""midi_udp.py <DOOM64.WAD> <SONG> [--font 1 | --gm] [--seconds N] [--host mt32-pi]

Plays one of Doom 64's songs on an mt32-pi from the host, over its raw UDP
MIDI (port 1999; mt32-pi.cfg: [network] udp_midi = on): to hear the
converted DOOMSND.SF2, or the General MIDI table, without the Amiga.

  --font N   SoundFont N (F0 7D 02 N F7), 4 s later SoundFont mode (F0 7D
             03 01 F7), as amiga/music_camd.c does: N is DOOMSND.SF2's place
             in the sorted soundfonts drawer (zz_DOOMSND.SF2 beside
             GeneralUser GS: 1). The font command loads the file, the mode
             command loads nothing (mt32-pi v0.12.1's source).
  --gm       SoundFont mode with SoundFont 0 (mt32-pi's GeneralUser GS), the
             program changes through music_camd.c's gm_program: the songs as
             a General MIDI module plays them with the first table.
  --seconds  stop after N seconds of the song (Doom 64's loop events are
             followed, so a song plays on until then).

At the end All Notes Off and reset controllers on 16 channels, and MT-32
mode again (F0 7D 03 00 F7). Nothing is written to the mt32-pi.

Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
"""
import argparse
import os
import socket
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import midi_check  # noqa: E402  (the song reader and the GM table)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('wad')
    ap.add_argument('song')
    ap.add_argument('--font', type=int, default=1)
    ap.add_argument('--gm', action='store_true')
    ap.add_argument('--seconds', type=float, default=120.0)
    ap.add_argument('--host', default='mt32-pi')
    ap.add_argument('--volume', type=int, default=100)
    a = ap.parse_args()

    gm = midi_check.gm_table() if a.gm else None
    events = midi_check.reference(midi_check.song(a.wad, a.song), a.volume, a.seconds, gm)
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    dest = (a.host, 1999)

    def tx(b):
        s.sendto(bytes(b), dest)

    font = 0 if a.gm else a.font
    tx([0xf0, 0x7d, 0x02, font, 0xf7])
    print('SoundFont %d%s; waiting 4 s for it to load' % (font, ' (General MIDI, the first table)' if a.gm else ''))
    time.sleep(4)
    tx([0xf0, 0x7d, 0x03, 0x01, 0xf7])
    print('SoundFont mode')
    t0 = time.time()
    try:
        for when, msg in events:
            due = t0 + when
            if due > time.time():
                time.sleep(due - time.time())
            tx(msg)
    except KeyboardInterrupt:
        pass
    finally:
        for ch in range(16):
            tx([0xb0 | ch, 123, 0])
            tx([0xb0 | ch, 121, 0])
        time.sleep(1.0)
        tx([0xf0, 0x7d, 0x03, 0x00, 0xf7])
        print('notes off, MT-32 mode again')


if __name__ == '__main__':
    sys.exit(main())
