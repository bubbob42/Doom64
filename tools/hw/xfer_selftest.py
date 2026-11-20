"""xfer_selftest.py -- tools/hw/xfer.py against a fake Amiga on the host:
every write and read at most 50 KB, the bytes back as sent, no part files
left behind. No Amiga needed.

    python3 -I tools/hw/xfer_selftest.py
"""
import os
import random
import shlex
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import xfer  # noqa: E402

xfer.PAUSE = 0


class FakeAmiga:
    """the AmiAgent calls xfer.py makes, with the AmigaDOS commands it sends"""

    def __init__(self):
        self.files = {}
        self.cwd = 'RAM:'
        self.biggest = 0

    def key(self, name):
        p = name if ':' in name else self.cwd + name
        return p.lower()

    def write_file(self, path, data):
        self.biggest = max(self.biggest, len(data))
        self.files[self.key(path)] = bytes(data)

    def read_file(self, path):
        data = self.files[self.key(path)]
        self.biggest = max(self.biggest, len(data))
        return data

    def exec_command(self, cmd, timeout=0):
        w = shlex.split(cmd)
        w = [x for x in w if x != '>NIL:']
        op = w[0].lower()
        if op == 'list':
            k = self.key(w[1])
            return (0, '%d\n' % len(self.files[k])) if k in self.files else (20, 'not found\n')
        if op == 'execute':
            for line in self.files[self.key(w[1])].decode('latin-1').splitlines():
                rc, out = self.exec_command(line)
                if rc >= 10:
                    return rc, out
            return 0, ''
        if op == 'cd':
            self.cwd = w[1]
            return 0, ''
        if op in ('protect', 'makedir'):
            return 0, ''
        if op == 'join':
            i = [x.lower() for x in w].index('as')
            self.files[self.key(w[i + 1])] = b''.join(self.files[self.key(x)] for x in w[1:i])
            return 0, ''
        if op == 'delete':
            for x in w[1:]:
                if x.upper() in ('QUIET', 'ALL', 'FORCE'):
                    continue
                if x.endswith('#?'):
                    pre = self.key(x[:-2])
                    for k in [k for k in self.files if k.startswith(pre)]:
                        del self.files[k]
                else:
                    self.files.pop(self.key(x), None)
            return 0, ''
        if op == 'copy':
            self.files[self.key(w[2])] = self.files[self.key(w[1])]
            return 0, ''
        if op.endswith('filesplit'):
            data, size = self.files[self.key(w[1])], int(w[2])
            n = 0
            for i in range(0, len(data), size):
                self.files[self.key('%s.p%02d' % (w[1], n))] = data[i:i + size]
                n += 1
            return 0, '%d\n' % n
        raise ValueError('fake Amiga: %r' % cmd)


def main():
    rnd = random.Random(64)
    fails = 0
    for size in (0, 1, xfer.SEG, xfer.SEG + 1, 16 * xfer.SEG, 16 * xfer.SEG + 7,
                 17 * xfer.SEG, 300 * xfer.SEG - 5, 735064):
        for path in ('Work:Doom64/Big File', 'RAM:x'):
            a = FakeAmiga()
            data = bytes(rnd.getrandbits(8) for _ in range(size))
            xfer.put(a, data, path)
            ok = a.files.get(a.key(path)) == data
            back = xfer.get(a, path, xfer.drawer(path) + 'FileSplit')
            ok = ok and back == data
            left = sorted(k for k in a.files if 'xfer.' in k or '.p0' in k or '.p1' in k)
            ok = ok and not left and a.biggest <= xfer.SEG
            if not ok:
                fails += 1
            print('%-4s %8d bytes  %-22s biggest %5d  left %r' % (
                'ok' if ok else 'FAIL', size, path, a.biggest, left))
    a = FakeAmiga()
    prog = bytes(rnd.getrandbits(8) for _ in range(200000))
    xfer.put_program(a, prog, 'Work:Doom64/Doom64', 'Work:Doom64/bin')
    sent = a.biggest
    xfer.put_program(a, prog, 'Work:Doom64/Doom64', 'Work:Doom64/bin')   # cached: no writes
    ok = a.files[a.key('Work:Doom64/Doom64')] == prog and sent <= xfer.SEG
    d = xfer.lib_drawer(a, prog[:120000])
    ok = ok and a.files[a.key(d + '/minigl.library')] == prog[:120000]
    print('%-4s put_program + lib_drawer' % ('ok' if ok else 'FAIL'))
    fails += 0 if ok else 1
    print('ALL OK' if not fails else '%d FAILED' % fails)
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
