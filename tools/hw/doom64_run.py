"""doom64_run.py <tag> [args...]: Doom64 on a real Amiga through AmiAgent,
with the minigl.library its LIBS: has: a map started with -warp, run
untouched for some game tics (-quitafter), then quit.

  A4K_HOST   the machine (default the PiStorm CM4, 192.168.2.69; the A4000D
             is 192.168.2.132 -- only when the user frees it)
  DMAP=n     the map (default 1)
  DTICS=n    game tics before quitting (default 600 = 20 s of game time)
  DSHOT=N    Doom64 writes frame N to Work:Doom64/Doom64Shot-N.ppm (its own
             read-back through mglWriteShotPPM; no AmiAgent screenshot while
             GL draws -- those coincided with hangs on the A4000D)
  DSOUND=1   with sound (default -nosound)
  DTRACE=1   the serial trace (Doom64Trace)
  DLIMIT=s   how long to wait for the end (default 600)
  DUPLOAD=0  skip copying the program; the data files go up only when missing
             or of another size

Files go to Work:Doom64 only. The game data (DOOM64.WAD) comes from dist/,
where `gmake gog-data` put the player's own GOG copy; DOOM64.WAD goes up in
4 MB pieces joined on the Amiga (a single 15 MB AmiAgent put dies with a
broken pipe). Before a run NewMode/Blanker/DPMSManager get CTRL-C (CxBreak);
the run refuses to start while a blank screen is up or a GL program runs.
The program's text goes to Work:Doom64/<tag>.out, fetched to build/hw/.

Uses RadeonGL's AmiAgent helper (docs/hw/a4000d/a4k.py; the token comes from
~/.claude.json and is never printed).
"""
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, '..', '..'))
sys.path.insert(0, os.path.join(ROOT, '..', 'RadeonGL', 'docs', 'hw', 'a4000d'))
os.environ.setdefault('A4K_HOST', '192.168.2.69')
from a4k import connect, token  # noqa: E402
import amiga  # noqa: E402  (a4k put its folder on the path)

DEST = 'Work:Doom64'
OUT = os.path.join(ROOT, 'build', 'hw')
DIST = os.path.join(ROOT, 'dist', 'Doom64')
PIECE = 4 * 1024 * 1024


def connect_slow():
    return amiga.Amiga(os.environ['A4K_HOST'], 7846, token=token(), timeout=180.0)


def amiga_size(a, path):
    rc, out = a.exec_command('List "%s" LFORMAT "%%L"' % path, timeout=20)
    try:
        return int(out.strip().splitlines()[-1])
    except (ValueError, IndexError):
        return -1


def put_big(a, name):
    """dist file -> DEST/name in PIECE-sized parts, joined by a short script"""
    data = open(os.path.join(DIST, name), 'rb').read()
    if amiga_size(a, '%s/%s' % (DEST, name)) == len(data):
        print('%s already there (%d bytes)' % (name, len(data)))
        return
    parts = []
    for i in range(0, len(data), PIECE):
        p = '%s/up.p%02d' % (DEST, len(parts))
        a.write_file(p, data[i:i + PIECE])
        parts.append(p)
        print('  %s part %d: %d bytes' % (name, len(parts), len(data[i:i + PIECE])))
    script = 'Join %s AS "%s/%s"\nDelete >NIL: %s/up.p#?\n' % (' '.join(parts), DEST, name, DEST)
    a.write_file(DEST + '/join', script.encode('latin-1'))
    a.exec_command('Execute %s/join' % DEST, timeout=120)
    got = amiga_size(a, '%s/%s' % (DEST, name))
    if got != len(data):
        raise SystemExit('%s: %d bytes on the Amiga, %d expected' % (name, got, len(data)))
    print('%s joined (%d bytes)' % (name, got))


def quit_blankers(a):
    host = os.environ['A4K_HOST']
    cmd = 'Work:RadeonGL/CxBreak' if host == '192.168.2.132' else \
        'Work:Testing/C/CxBreak NewMode Blanker DPMSManager'
    cx = a.exec_command(cmd, timeout=30)[1]
    print('CxBreak:', ' | '.join(l.strip() for l in cx.splitlines() if l.strip()))
    if 'STILL RUNNING' in cx:
        # a blanking blanker ignores CTRL-C until it wakes: a small mouse move
        # (GLTron's runner does the same), then once more
        a.input_move_rel(5, 0)
        time.sleep(0.5)
        a.input_move_rel(-5, 0)
        time.sleep(1.5)
        cx = a.exec_command(cmd, timeout=30)[1]
        print('CxBreak again:', ' | '.join(l.strip() for l in cx.splitlines() if l.strip()))
    titles = [s['title'] for s in a.screens()]
    if 'STILL RUNNING' in cx or any('dpms' in t.lower() or 'blank' in t.lower() for t in titles):
        raise SystemExit('NOT STARTED: a blanker is still running or its screen is up %r' % titles)


def main():
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    tag = sys.argv[1]
    args = ' '.join(sys.argv[2:])
    os.makedirs(OUT, exist_ok=True)
    a = connect()

    rc, st = a.exec_command('Status FULL', timeout=20)
    busy = [l for l in st.splitlines() if any(g in l for g in
                                              ('Doom64', 'GLTron', 'GLQuake', 'GLBench', 'GLSmoke'))]
    if busy:
        raise SystemExit('NOT STARTED: a GL program runs already: %r' % busy)

    a.exec_command('MakeDir >NIL: %s' % DEST, timeout=20)
    if os.environ.get('DUPLOAD', '1') != '0':
        a.write_file(DEST + '/Doom64', open(os.path.join(DIST, 'Doom64'), 'rb').read())
        a.exec_command('Protect %s/Doom64 +rwed' % DEST, timeout=20)
        print('program uploaded')
    put_big(a, 'DOOM64.WAD')
    put_big(a, 'Doom64.kpf')     # map names and story texts ($keys)

    shot = os.environ.get('DSHOT', '')
    sound = '' if os.environ.get('DSOUND') else '-nosound '
    lines = ['FailAt 1000', 'Avail >NIL: FLUSH', 'CD %s' % DEST,
             'Version LIBS:minigl.library FULL >%s/%s.out' % (DEST, tag)]
    if shot:
        lines.append('SetEnv Doom64Shot %s' % shot)
        a.exec_command('Delete >NIL: %s/Doom64Shot-#?.ppm' % DEST, timeout=20)
    if os.environ.get('DTRACE'):
        lines.append('SetEnv Doom64Trace 1')
    lines += ['%s/Doom64 -warp %s -skill 3 -quitafter %s %s%s >>%s/%s.out' %
              (DEST, os.environ.get('DMAP', '1'), os.environ.get('DTICS', '600'), sound, args,
               DEST, tag),
              'Echo "Doom64 rc=$RC" >>%s/%s.out' % (DEST, tag),
              'UnSetEnv Doom64Shot', 'UnSetEnv Doom64Trace',
              'Echo >%s/done done' % DEST]
    a.write_file(DEST + '/run', ('\n'.join(lines) + '\n').encode('latin-1'))
    a.exec_command('Delete >NIL: %s/done %s/%s.out' % (DEST, DEST, tag), timeout=20)

    quit_blankers(a)
    a.exec_command('Run >NIL: Execute %s/run' % DEST, timeout=30)
    t0 = time.time()
    limit = float(os.environ.get('DLIMIT', '600'))
    done = False
    while time.time() - t0 < limit:
        try:
            a.read_file(DEST + '/done')
            done = True
            break
        except Exception:
            time.sleep(3)
    print('done' if done else 'NOT DONE after %.0f s' % limit, '%.0f s' % (time.time() - t0))
    try:
        data = a.read_file('%s/%s.out' % (DEST, tag))
        open(os.path.join(OUT, tag + '.out'), 'wb').write(data)
        print('=== %s.out' % tag)
        print(data.decode('latin-1').replace('\r', '\n'))
    except Exception as e:
        print('no output', e)
    if shot and done:
        name = 'Doom64Shot-%s.ppm' % shot
        try:
            data = connect_slow().read_file(DEST + '/' + name)
            path = os.path.join(OUT, '%s-%s' % (tag, name))
            open(path, 'wb').write(data)
            print('shot', path, len(data))
        except Exception as e:
            print('no shot', e)


if __name__ == '__main__':
    main()
