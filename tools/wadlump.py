#!/usr/bin/env python3
"""wadlump.py -- copy lumps out of a WAD (host tool).

    wadlump.py <wad> <LUMP>=<file> [<LUMP>=<file> ...]

Used by `gmake gog-data` to put the remaster's demo lumps beside the
program as files for -playdemo (dist/ only; game data is never committed).
"""
import struct
import sys


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        return 2
    data = open(sys.argv[1], 'rb').read()
    if data[:4] not in (b'IWAD', b'PWAD'):
        print('wadlump: %s is no WAD' % sys.argv[1])
        return 1
    count, table = struct.unpack('<ii', data[4:12])
    lumps = {}
    for i in range(count):
        pos, size, name = struct.unpack('<ii8s', data[table + 16 * i:table + 16 * i + 16])
        lumps[name.rstrip(b'\0').decode('latin1').upper()] = (pos, size)
    rc = 0
    for arg in sys.argv[2:]:
        name, _, out = arg.partition('=')
        if name.upper() not in lumps:
            print('wadlump: no lump %s' % name)
            rc = 1
            continue
        pos, size = lumps[name.upper()]
        open(out, 'wb').write(data[pos:pos + size])
        print('%s -> %s (%d bytes)' % (name, out, size))
    return rc


if __name__ == '__main__':
    sys.exit(main())
