#!/usr/bin/env python3
"""serial_capture.py <host> <port> <out>: FS-UAE's serial port (tcp), binary-safe.

Each chunk received becomes a line '<seconds since connect> <hex bytes>'.
tools/autotest.sh uses it instead of its line-based capture when SERIAL_RAW
is set (the music test: MIDI bytes from camd.library's serial driver, read
by tools/midi_check.py).

Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
"""
import socket
import sys
import time

s = socket.create_connection((sys.argv[1], int(sys.argv[2])))
t0 = time.time()
with open(sys.argv[3], 'w') as f:
    while True:
        b = s.recv(4096)
        if not b:
            break
        f.write('%.3f %s\n' % (time.time() - t0, b.hex()))
        f.flush()
