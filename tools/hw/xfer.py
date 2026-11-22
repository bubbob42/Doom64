"""xfer.py -- every AmiAgent file transfer in segments of at most 50 KB.

The user's standing rule of 2026-11-20, for every Amiga: one write or read
of at most 51,200 bytes at a time, with a short pause after each (single
transfers of 0.6-2.4 MB took Hamiller's USB network and the PiStorm down).

  put(a, data, path)       bytes -> path on the Amiga: one write up to SEG;
                           a bigger file goes up in parts in path's own
                           drawer, joined there (FANIN parts per Join, in
                           rounds), the parts deleted, the size checked
  get(a, path, tool)       path's bytes: one read up to SEG; a bigger file
                           is cut on the Amiga by FileSplit (dist/Test/
                           FileSplit, sent to `tool` when not there yet)
                           and read part by part, the parts deleted
  put_cached(a, data, remote)       sent only when no file of that name and
                                    size is there (a %s in remote becomes
                                    the data's checksum); returns the path
  put_program(a, data, dest, cache) a program: a cached copy in the drawer
                                    `cache`, copied to dest (+rwed)
  lib_drawer(a, data, base)         a library in a drawer named by its
                                    checksum (RadeonGL's naming, so its
                                    libs_dirs still leaves it out)

The same calls as RadeonGL's a4k.py helpers, whose writes are whole.
"""
import hashlib
import os
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, '..', '..'))
FILESPLIT = os.path.join(ROOT, 'dist', 'Test', 'FileSplit')

SEG = 51200        # bytes per write or read, at most
PAUSE = 0.7        # seconds after each segment
FANIN = 16         # parts per Join line (each line well under 255 chars)


def amiga_size(a, path):
    """path's size on the Amiga, -1 when it is not there"""
    rc, out = a.exec_command('List "%s" LFORMAT "%%L"' % path, timeout=20)
    if rc != 0:
        return -1
    try:
        return int(out.strip().splitlines()[-1])
    except (ValueError, IndexError):
        return -1


def drawer(path):
    """'Work:Doom64/' of 'Work:Doom64/Doom64', 'RAM:' of 'RAM:x'"""
    i = max(path.rfind('/'), path.rfind(':'))
    return path[:i + 1]


def put(a, data, path):
    """data at path, in segments of at most SEG bytes"""
    if len(data) <= SEG:
        a.write_file(path, data)
        return
    d = drawer(path)
    base = path[len(d):]
    parts = []
    for i in range(0, len(data), SEG):
        name = 'xfer.p%03d' % len(parts)
        a.write_file(d + name, data[i:i + SEG])
        parts.append(name)
        time.sleep(PAUSE)
    level = 0
    while True:
        last = len(parts) <= FANIN
        lines = ['CD "%s"' % d]
        out = []
        for g in range(0, len(parts), FANIN):
            src = parts[g:g + FANIN]
            dst = '"%s"' % base if last else 'xfer.g%d_%03d' % (level, g // FANIN)
            # C: by name: after the CD the shell tries the drawer first, and
            # Hamiller's Work:Doom64 holds an old script called "join" (shell:
            # "Join: file is not executable", nothing joined; 2026-11-22)
            lines.append('C:Join %s AS %s' % (' '.join(src), dst))
            lines.append('C:Delete >NIL: %s QUIET' % ' '.join(src))
            out.append(dst)
        a.write_file(d + 'xfer.join', ('\n'.join(lines) + '\n').encode('latin-1'))
        a.exec_command('Execute "%sxfer.join"' % d, timeout=60 + len(data) // 100000)
        if last:
            break
        parts = out
        level += 1
    a.exec_command('Delete >NIL: "%sxfer.join" QUIET' % d, timeout=20)
    got = amiga_size(a, path)
    if got != len(data):
        raise IOError('%s: %d bytes on the Amiga, %d sent' % (path, got, len(data)))


def get(a, path, tool):
    """path's bytes, in segments of at most SEG bytes (FileSplit at `tool`)"""
    n = amiga_size(a, path)
    if n < 0:
        raise IOError('%s: not on the Amiga' % path)
    if n <= SEG:
        return a.read_file(path)
    if amiga_size(a, tool) != os.path.getsize(FILESPLIT):
        put(a, open(FILESPLIT, 'rb').read(), tool)
    a.exec_command('Protect "%s" +rwed' % tool, timeout=20)
    rc, out = a.exec_command('"%s" "%s" %d' % (tool, path, SEG), timeout=60 + n // 100000)
    try:
        if rc != 0:
            raise IOError('FileSplit %s: %s' % (path, out.strip()))
        count = int(out.strip().splitlines()[-1])
        data = b''
        for i in range(count):
            data += a.read_file('%s.p%02d' % (path, i))
            time.sleep(PAUSE)
    finally:
        a.exec_command('Delete >NIL: "%s.p#?" QUIET' % path, timeout=30)
    if len(data) != n:
        raise IOError('%s: %d bytes read, %d on the Amiga' % (path, len(data), n))
    return data


def put_cached(a, data, remote):
    path = remote % hashlib.md5(data).hexdigest()[:12] if '%s' in remote else remote
    if amiga_size(a, path) != len(data):
        put(a, data, path)
        print('sent', path, len(data))
    return path


def put_program(a, data, dest, cache):
    base = dest.rstrip('/').split('/')[-1].split(':')[-1]
    a.exec_command('MakeDir >NIL: "%s"' % cache, timeout=20)
    src = put_cached(a, data, '%s/%s-%%s' % (cache.rstrip('/'), base))
    rc, out = a.exec_command('Copy "%s" "%s" CLONE QUIET' % (src, dest), timeout=60)
    if rc != 0:
        raise SystemExit('NOT STARTED: copying %s on the Amiga failed (rc %d): %s'
                         % (dest, rc, out.strip()))
    a.exec_command('Protect "%s" +rwed' % dest, timeout=20)
    return dest


def lib_drawer(a, data, base='Work:RadeonGL/L'):
    d = '%s/%s' % (base.rstrip('/'), hashlib.md5(data).hexdigest()[:12])
    a.exec_command('MakeDir >NIL: "%s" "%s"' % (base, d), timeout=20)
    put_cached(a, data, d + '/minigl.library')
    return d
