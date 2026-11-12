#!/usr/bin/env python3
"""fullsyms.py <program> <link map> <out> -- every function of the program,
statics included, as "offset name" lines (offsets from the start of its code
hunk), for tools/prof_report.py --progsyms.

The linked AmigaOS binary keeps only global symbols, so a PC sample in a
static function is charged to the global in front of it (an FS-UAE profile
put 5.8% on R_RegisterCvars). The objects still have their statics: each
object's .text address comes from the link map, its symbols from
m68k-amigaos-nm. Archive members (libnix, libm) are taken from the binary's
own symbol table. Check: every global placed this way must sit exactly where
the binary's symbol table has it; otherwise nothing is written.

Written after every link by the Makefile (build/Doom64.syms); a profile
needs the list of ITS build (tools/hw/doom64_run.py keeps both).
"""
import os
import re
import subprocess
import sys

NM = os.environ.get('GCC_NM', os.path.expanduser('~/amiga-arm/bin/m68k-amigaos-nm'))


def nm(path):
    out = subprocess.run([NM, '-n', path], capture_output=True, text=True, check=True).stdout
    syms = []
    for line in out.splitlines():
        p = line.split()
        if len(p) == 3 and p[1] in 'tT':
            syms.append((int(p[0], 16), p[1], p[2]))
    return syms


def main():
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    prog, mapfile, outpath = sys.argv[1:]
    final = nm(prog)
    gaddr = dict((name, addr) for addr, kind, name in final if kind == 'T')

    # the objects' .text placements, within the output section .text
    place = []
    in_text = False
    for line in open(mapfile):
        if line.startswith('.text'):
            in_text = True
            continue
        if in_text and re.match(r'^\.\w', line):
            break
        m = re.match(r'^ \.text\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S+)$', line)
        if in_text and m and int(m.group(2), 16) > 0:
            place.append((int(m.group(1), 16), m.group(3)))

    syms = {}
    for addr, name in ((a, n) for a, k, n in final):
        syms[addr] = name
    bad = 0
    for base, obj in place:
        if '(' in obj or not obj.endswith('.o') or not os.path.exists(obj):
            continue
        for off, kind, name in nm(obj):
            at = base + off
            if kind == 'T':
                if gaddr.get(name) != at:
                    print('fullsyms: %s %s at 0x%x, the binary has %s' %
                          (obj, name, at, hex(gaddr[name]) if name in gaddr else 'none'))
                    bad += 1
            else:
                syms.setdefault(at, name)
    if bad:
        raise SystemExit('fullsyms: %d globals disagree with %s: map and binary differ' % (bad, prog))
    with open(outpath, 'w') as f:
        f.write('# %s: every function (statics from the objects), offset name\n' % prog)
        for addr in sorted(syms):
            f.write('%08x %s\n' % (addr, syms[addr]))
    print('fullsyms: %d functions (%d statics) -> %s' %
          (len(syms), len(syms) - len(final), outpath))


if __name__ == '__main__':
    main()
