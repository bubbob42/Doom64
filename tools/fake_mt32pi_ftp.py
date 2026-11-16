#!/usr/bin/env python3
"""fake_mt32pi_ftp.py <port> <drawer> [--rate KB/s] [--stall-at BYTES]

An FTP server that answers as mt32-pi's embedded one does (MEASURED
2026-11-16 on the user's v0.12.1), for GOGExtract's upload tests
(gmake gogextract-ftpcheck, test/auto/GOGExtractUpload): the greeting
"220 Welcome to the mt32-pi v0.12.1 embedded FTP server!", USER/PASS
mt32-pi/mt32-pi, TYPE, CWD (only /SD/soundfonts and /), PASV, LIST (no
path: one with a path is what crashed the real one, so it is refused here
and the client fails), STOR read at --rate KB/s (its SD card), QUIT; 502
for everything else (FEAT, APPE, REST, ...). One client at a time, as the
real one. What STOR receives goes into <drawer>; LIST shows its files.

--stall-at N: STOR stops reading after N bytes (the client must give up).

Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
"""
import argparse
import os
import socket
import sys
import time


def serve(conn, drawer, rate, stall_at, log):
    def say(line):
        log('> ' + line)
        conn.sendall((line + '\r\n').encode())

    f = conn.makefile('rb')
    say('220 Welcome to the mt32-pi v0.12.1 embedded FTP server!')
    user = authed = False
    cwd = '/'
    pasv = None
    while True:
        raw = f.readline()
        if not raw:
            return
        line = raw.decode('latin-1').rstrip('\r\n')
        log('< ' + line)
        cmd, _, arg = line.partition(' ')
        cmd = cmd.upper()
        if cmd == 'USER':
            user = arg == 'mt32-pi'
            say('331 Password required')
        elif cmd == 'PASS':
            authed = user and arg == 'mt32-pi'
            say('230 Login successful' if authed else '530 Login incorrect')
        elif not authed:
            say('530 Not logged in')
        elif cmd == 'TYPE':
            say('200 Type set')
        elif cmd == 'CWD':
            if arg in ('/SD/soundfonts', '/'):
                cwd = arg
                say('250 OK')
            else:
                say('550 No such directory')
        elif cmd == 'PASV':
            if pasv:
                pasv.close()
            pasv = socket.socket()
            pasv.bind(('127.0.0.1', 0))
            pasv.listen(1)
            p = pasv.getsockname()[1]
            say('227 Entering Passive Mode (127,0,0,1,%d,%d)' % (p // 256, p % 256))
        elif cmd == 'LIST':
            if arg:
                say('550 LIST with a path: what crashed the real mt32-pi')
                continue
            if not pasv:
                say('425 Use PASV first')
                continue
            say('150 Here comes the directory listing')
            d, _ = pasv.accept()
            names = sorted(os.listdir(drawer)) if cwd == '/SD/soundfonts' else ['SD']
            for n in names:
                size = os.path.getsize(os.path.join(drawer, n)) if cwd == '/SD/soundfonts' else 0
                d.sendall(('01-01-80  12:00AM %20d %s\r\n' % (size, n)).encode())
            d.close()
            pasv.close()
            pasv = None
            say('226 Directory send OK')
        elif cmd == 'STOR':
            if not pasv or cwd != '/SD/soundfonts':
                say('550 Cannot store here')
                continue
            say('150 Ok to send data')
            d, _ = pasv.accept()
            got = 0
            t0 = time.time()
            with open(os.path.join(drawer, arg), 'wb') as out:
                while True:
                    if stall_at is not None and got >= stall_at:
                        log('  (stalling at %d bytes)' % got)
                        time.sleep(3600)
                    b = d.recv(4096)
                    if not b:
                        break
                    out.write(b)
                    got += len(b)
                    due = t0 + got / (rate * 1024.0)
                    if due > time.time():
                        time.sleep(due - time.time())
            d.close()
            pasv.close()
            pasv = None
            log('  stored %s: %d bytes in %.1f s' % (arg, got, time.time() - t0))
            say('226 Transfer complete.')
        elif cmd == 'QUIT':
            say('221 Goodbye')
            return
        else:
            say('502 Command not implemented.')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('port', type=int)
    ap.add_argument('drawer')
    ap.add_argument('--rate', type=float, default=64.0)
    ap.add_argument('--stall-at', type=int, default=None)
    a = ap.parse_args()
    os.makedirs(a.drawer, exist_ok=True)

    def log(s):
        sys.stdout.write(s + '\n')
        sys.stdout.flush()

    srv = socket.socket()
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(('127.0.0.1', a.port))
    srv.listen(1)
    log('fake mt32-pi FTP on 127.0.0.1:%d, files into %s, %.0f KB/s' % (a.port, a.drawer, a.rate))
    while True:
        conn, peer = srv.accept()
        log('connection from %s:%d' % peer)
        try:
            serve(conn, a.drawer, a.rate, a.stall_at, log)
        except (ConnectionError, OSError) as e:
            log('  (%s)' % e)
        conn.close()


if __name__ == '__main__':
    main()
