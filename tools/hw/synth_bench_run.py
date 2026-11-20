"""synth_bench_run.py: SynthBench (gmake synth-bench) on a real Amiga through
AmiAgent -- the built-in music's synthesizer timed outside the game: the
68060 loop (dist/Test/SynthBench) against the C loop before it
(dist/Test/SynthBench-C, if there), in turns, so that drift shows.

  A4K_HOST    the machine (required; the A4000D is 192.168.2.132 -- only in
              its free slot)
  SBROUNDS=n  turns (default 2): each turn runs every program on MUSINTRO
              45 s (the intro) and MUSAMB10 60 s (a level's song)

The programs go to RAM:SynthBench; the songs and DOOMSND.DLS are the game's
own in Work:Doom64 (nothing starts if they are not there). Before the runs
Blanker/DPMSManager get CTRL-C (doom64_run.quit_blankers); nothing starts
while Doom64 or a GL program runs. Every line the programs print comes
back, with a table; the checksums must be the host's (test/auto/SynthBench).
RAM:SynthBench is deleted at the end.

Uses RadeonGL's AmiAgent helper (docs/hw/a4000d/a4k.py; the token comes from
~/.claude.json and is never printed).
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, '..', '..'))
if 'A4K_HOST' not in os.environ:
    raise SystemExit(__doc__)
sys.path.insert(0, HERE)
import doom64_run  # noqa: E402  (puts a4k on the path; quit_blankers)
from xfer import put, get  # noqa: E402  (50 KB segments)
from a4k import connect  # noqa: E402

DIR = 'RAM:SynthBench'
DATA = 'Work:Doom64'
SONGS = [('MUSINTRO', '45', 'eb3240df'), ('MUSAMB10', '60', '305220d2')]
LINE = re.compile(r'^(\w+) bench: .* (\d+) us a buffer on average \(([\d.]+)% .*?\), '
                  r'(\d+) us the longest, .* voices at most (\d+), clipped (\d+), checksum ([0-9a-f]{8})')


def main():
    rounds = int(os.environ.get('SBROUNDS', '2'))
    progs = ['SynthBench-C', 'SynthBench']
    progs = [p for p in progs if os.path.exists(os.path.join(ROOT, 'dist', 'Test', p))]
    if 'SynthBench' not in progs:
        raise SystemExit('no dist/Test/SynthBench: gmake synth-bench')
    a = connect()

    rc, st = a.exec_command('Status FULL', timeout=20)
    busy = [l.strip() for l in st.splitlines()
            if re.search(r'doom64|glquake|gltron|quake', l, re.I)]
    if busy:
        raise SystemExit('NOT STARTED: running on the Amiga: %r' % busy)
    for name in ('DOOMSND.DLS', 'DOOM64.WAD'):
        local = os.path.getsize(os.path.join(ROOT, 'dist', 'Doom64', name))
        rc, out = a.exec_command('List "%s/%s" LFORMAT %%l' % (DATA, name), timeout=20)
        if rc != 0 or out.strip() != str(local):
            raise SystemExit('NOT STARTED: %s/%s is %r, %d expected' % (DATA, name, out.strip(), local))
    doom64_run.quit_blankers(a)

    a.exec_command('MakeDir >NIL: %s' % DIR, timeout=20)
    for p in progs:
        put(a, open(os.path.join(ROOT, 'dist', 'Test', p), 'rb').read(), '%s/%s' % (DIR, p))
        a.exec_command('Protect %s/%s +rwed' % (DIR, p), timeout=20)
    script = ['Stack 20000', 'Delete >NIL: %s/out' % DIR]
    for r in range(rounds):
        for song, secs, _ in SONGS:
            for p in progs:
                script.append('Echo "== %s %s" >>%s/out' % (p, r + 1, DIR))
                script.append('%s/%s %s/DOOMSND.DLS %s/DOOM64.WAD %s %s bench master 28672 >>%s/out'
                              % (DIR, p, DATA, DATA, song, secs, DIR))
    a.write_file('%s/run' % DIR, ('\n'.join(script) + '\n').encode('latin-1'))
    try:
        rc, out = a.exec_command('Execute %s/run' % DIR, timeout=900)
        text = get(a, '%s/out' % DIR, '%s/FileSplit' % DIR)
        if isinstance(text, bytes):
            text = text.decode('latin-1')
    finally:
        a.exec_command('Delete >NIL: %s ALL QUIET' % DIR, timeout=30)
    print('Execute rc', rc)
    print(text.strip())

    want = dict((s, c) for s, _, c in SONGS)
    rows = {}
    prog = '?'
    for l in text.splitlines():
        if l.startswith('== '):
            prog = l.split()[1]
            continue
        m = LINE.match(l.strip())
        if not m:
            continue
        song, avg, pct, longest, voices, clipped, ck = m.groups()
        rows.setdefault((song, prog), []).append((int(avg), float(pct), int(longest), ck))
        if ck != want.get(song):
            print('CHECKSUM WRONG: %s %s %s, the host has %s' % (prog, song, ck, want.get(song)))
    print('\n%-9s %-13s %s' % ('song', 'program', 'us a buffer on average (percent), longest'))
    for song, _, _ in SONGS:
        for p in progs:
            runs = rows.get((song, p), [])
            print('%-9s %-13s %s' % (song, p, '  '.join('%d (%.1f%%), %d' % (r[0], r[1], r[2]) for r in runs)))


if __name__ == '__main__':
    main()
