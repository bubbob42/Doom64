"""doom64_run.py <tag> [args...]: Doom64 on a real Amiga through AmiAgent,
with the minigl.library its LIBS: has: a map started with -warp, run
untouched for some game tics (-quitafter), then quit.

  A4K_HOST   the machine (default the PiStorm CM4, 192.168.2.69; the A4000D
             is 192.168.2.132 -- only when the user frees it)
  DMAP=n     the map (default 1); DMAP=none: no -warp, the normal start
             (legal screen, title, intro)
  DTICS=n    game tics before quitting (default 600 = 20 s of game time)
  DSHOT=N    Doom64 writes frame N to Doom64Shot-N.ppm (N,M,... for several; its own
             read-back through mglWriteShotPPM; no AmiAgent screenshot while
             GL draws -- those coincided with hangs on the A4000D)
  DSHOTMENU=1  Doom64ShotMenu: a shot 15 frames after each time a menu opens
             (up to four, Doom64Shot-menu-N.ppm), fetched after the run
  DSOUND=1   with sound (default -nosound)
  DPROF=1    a PC profile of the level (Doom64Profile) -> build/hw/<tag>.prof;
             read it with tools/prof_report.py (the sampler costs a few
             percent: time profiled runs separately); DPROFLONGS=n (64..512)
             keeps more of the stack per sample
  DTRACE=1   the serial trace (Doom64Trace)
  DTUNE=xy   test switches for the run (Doom64Tune, see amiga/sys_amiga.c users)
  DENV=a=1,b=2  further variables for the run (e.g. Doom64Phases=1,
             Doom64WorldHash=50), set before and unset after it
  DRESTART=f,w,h[,f,w,h...]  open the screen anew in w x h at frame f
             (Doom64Restart: Options > Video's live mode change)
  DLIMIT=s   how long to wait for the end (default 600)
  DBIN=path  upload that build of Doom64 instead of dist's (two-binary A/B:
             a compile-time change, e.g. FixedMul inlined; keep its
             build/Doom64.syms beside it as <path>.syms for DPROF)
  DUPLOAD=0  skip copying the program; the data files go up only when missing
             or of another size
  DQUIET=s   do not poll the Amiga for the first s seconds of the run (the
             polls are network traffic that the game's frames then share)
  DLIB=path  a minigl.library to put FIRST in LIBS: for the run (else the
             installed one), with an Avail FLUSH before and after so a resident
             copy of the other does not answer; LIBS: is put back as it was

The program and data go to Work:Doom64; everything the run writes (log,
library log, profile, shot) goes to RAM:Doom64Log while Doom64 runs and is
copied to Work:Doom64 after it, before the done file. The game data
(DOOM64.WAD) comes from dist/, where `gmake gog-data` put the player's own
GOG copy; DOOM64.WAD goes up in
4 MB pieces joined on the Amiga (a single 15 MB AmiAgent put dies with a
broken pipe). Before a run NewMode/Blanker/DPMSManager get CTRL-C (CxBreak);
the run refuses to start while a blank screen is up or a GL program runs.
The program's text ends up in Work:Doom64/<tag>.out, fetched to build/hw/;
RadeonGL's own log (RadeonGLLog, the library's statistics) in <tag>-lib.log
beside it (PiStorm3D ignores the variable). Files over 64 KB come back in
64 KB parts (dist/Test/FileSplit on the Amiga, pauses between the parts).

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
from a4k import connect, libs_dirs, token, put_program, lib_drawer  # noqa: E402
import amiga  # noqa: E402  (a4k put its folder on the path)

DEST = 'Work:Doom64'
LOG = 'RAM:Doom64Log'       # the run's output while it runs; copied to DEST after
OUT = os.path.join(ROOT, 'build', 'hw')
DIST = os.path.join(ROOT, 'dist', 'Doom64')
BIN = os.environ.get('DBIN') or os.path.join(DIST, 'Doom64')
PIECE = 4 * 1024 * 1024


def connect_slow():
    return amiga.Amiga(os.environ['A4K_HOST'], 7846, token=token(), timeout=180.0)


def fetch_big(a, path):
    """A file of the Amiga's in 64 KB parts with pauses (GLTron's runner: one
    long read_file coincided with the A4000D's network dropping)."""
    tool = os.path.join(ROOT, 'dist', 'Test', 'FileSplit')
    a.write_file(DEST + '/FileSplit', open(tool, 'rb').read())
    a.exec_command('Protect %s/FileSplit +rwed' % DEST, timeout=20)
    rc, out = a.exec_command('%s/FileSplit "%s" 65536' % (DEST, path), timeout=60)
    if rc != 0:
        raise RuntimeError('FileSplit: %s' % out.strip())
    n = int(out.strip().splitlines()[-1])
    data = b''
    for i in range(n):
        data += a.read_file('%s.p%02d' % (path, i))
        time.sleep(2)
    a.exec_command('Delete >NIL: "%s.p#?"' % path, timeout=30)
    return data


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


def still_running(cx):
    """the names CxBreak reports as 'sent CTRL-C, STILL RUNNING'"""
    return [l.split(':')[0].strip() for l in cx.splitlines() if 'STILL RUNNING' in l]


def quit_blankers(a):
    host = os.environ['A4K_HOST']
    cmd = 'Work:RadeonGL/CxBreak NewMode Blanker DPMSManager' if host == '192.168.2.132' else \
        'Work:Testing/C/CxBreak NewMode Blanker DPMSManager'
    cx = a.exec_command(cmd, timeout=30)[1]
    stopped = 'sent CTRL-C' in cx
    print('CxBreak:', ' | '.join(l.strip() for l in cx.splitlines() if l.strip()))
    if [n for n in still_running(cx) if n != 'NewMode']:
        # a blanking blanker ignores CTRL-C until it wakes: a small mouse move
        # (GLTron's runner does the same), then once more
        a.input_move_rel(5, 0)
        time.sleep(0.5)
        a.input_move_rel(-5, 0)
        time.sleep(1.5)
        cx = a.exec_command(cmd, timeout=30)[1]
        print('CxBreak again:', ' | '.join(l.strip() for l in cx.splitlines() if l.strip()))
    still = still_running(cx)
    # NewMode (screen promoter) can hold a program's OpenScreen (the PiStorm,
    # 2026-11-11). On the A4000D it ignores CTRL-C (MEASURED 2026-11-12) and
    # every RadeonGL/GLTron/Herald run there went fine beside it: a warning,
    # and a hang gets a screenshot first. Blankers stay fatal.
    if 'NewMode' in still:
        print('WARNING: NewMode keeps running (ignores CTRL-C); a hang -> screenshot first')
    titles = [s['title'] for s in a.screens()]
    if [n for n in still if n != 'NewMode'] or \
            any('dpms' in t.lower() or 'blank' in t.lower() for t in titles):
        raise SystemExit('NOT STARTED: a blanker is still running or its screen is up %r' % titles)
    # 2026-11-13: two PiStorm freezes came right after a blanker that had
    # been blanking was stopped -- before Doom64 ran (its log was never
    # made); the run script began with Avail FLUSH at once. A blanker that
    # was running gets time to finish closing down first.
    if stopped or 'sent CTRL-C' in cx:
        print('a blanker was stopped: 10 s for it to close down')
        time.sleep(10)


def main():
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    tag = sys.argv[1]
    args = ' '.join(sys.argv[2:])
    os.makedirs(OUT, exist_ok=True)
    a = connect()

    rc, st = a.exec_command('Status FULL', timeout=20)
    # the user's own Herald (the notification daemon, from WBStartup on the
    # A4000D since 2026-11-13) is no GL run: Herald counts only as another
    # session's test (its GL client, a test drawer, RAM:)
    def herald_test(l):
        low = l.lower()
        return 'herald' in low and any(t in low for t in ('heraldgl', 'test', 'ram', 'dev:'))
    busy = [l for l in st.splitlines() if herald_test(l) or any(g in l for g in
                                              ('Doom64', 'GLTron', 'GLQuake', 'GLBench', 'GLSmoke',
                                               'RadeonStat', 'Reflector'))]
    if busy:
        raise SystemExit('NOT STARTED: a GL program runs already: %r' % busy)
    # 2026-11-13: another session's run had its own test drawer first in
    # LIBS: (RAM Disk:HeraldGL/Libs) and this runner started beside it. A
    # drawer in RAM: or a test drawer of another project in LIBS: means
    # somebody else's run is going (or did not clean up): do not start.
    rc, la = a.exec_command('Assign LIBS: EXISTS', timeout=20)
    tests = ('ram:', 'ram disk:', 'test', 'herald', 'gltron', 'glquake', 'radeongl', 'reflector',
             'prisma', 'wavesmith', 'amimatters')
    foreign = [l.strip() for l in la.splitlines()
               if any(t in l.lower() for t in tests) and 'doom64' not in l.lower()]
    if foreign:
        raise SystemExit('NOT STARTED: LIBS: has a drawer of another run: %r' % foreign)

    a.exec_command('MakeDir >NIL: %s' % DEST, timeout=20)
    if os.environ.get('DUPLOAD', '1') != '0':
        # sent once, kept under its checksum in DEST/bin and copied on the
        # Amiga (RadeonGL's a4k.py, 2026-11-15: the A4000D's USB network
        # dropped while runs sent their files)
        put_program(a, open(BIN, 'rb').read(), DEST + '/Doom64', DEST + '/bin')
        print('program in place')
    put_big(a, 'DOOM64.WAD')
    put_big(a, 'Doom64.kpf')     # map names and story texts ($keys)

    shot = os.environ.get('DSHOT', '')
    prof = os.environ.get('DPROF')
    sound = '' if os.environ.get('DSOUND') else '-nosound '
    # everything the run writes goes to RAM: while Doom64 runs and is copied
    # to Work: after it (standing rule: a crash must not leave a disk to
    # validate, and no disk writes during the measured frames)
    # Avail FLUSH only where a test library replaces the installed one (a
    # resident copy must not answer); not on every run (see quit_blankers)
    lines = ['FailAt 1000'] + (['Avail >NIL: FLUSH'] if os.environ.get('DLIB') else []) + [
             'Delete >NIL: %s ALL QUIET FORCE' % LOG, 'MakeDir %s' % LOG, 'CD %s' % DEST,
             'Version LIBS:minigl.library FULL >%s/%s.out' % (LOG, tag),
             'SetEnv RadeonGLLog %s/%s-lib.log' % (LOG, tag)]
    libs_q = None
    if os.environ.get('DLIB'):
        # a drawer per library, named by its checksum, shared with RadeonGL's
        # runs (Work:RadeonGL/L; sent once; libs_dirs leaves it out of the
        # LIBS: list it puts back)
        libdrawer = lib_drawer(a, open(os.environ['DLIB'], 'rb').read())
        libs_q = libs_dirs(a)
        # before the Version line, so the .out names the library that runs
        lines.insert(1, 'Assign LIBS: "%s" %s' % (libdrawer, libs_q))
    if prof:
        lines.append('SetEnv Doom64Profile %s/%s.prof' % (LOG, tag))
        if os.environ.get('DPROFLONGS'):
            lines.append('SetEnv Doom64ProfileLongs %s' % os.environ['DPROFLONGS'])
    if shot:
        lines += ['SetEnv Doom64Shot %s' % shot, 'SetEnv Doom64ShotDir %s' % LOG]
        a.exec_command('Delete >NIL: %s/Doom64Shot-#?.ppm' % DEST, timeout=20)
    shotmenu = os.environ.get('DSHOTMENU')
    if shotmenu:
        lines += ['SetEnv Doom64ShotMenu 1', 'SetEnv Doom64ShotDir %s' % LOG]
        a.exec_command('Delete >NIL: %s/Doom64Shot-#?.ppm' % DEST, timeout=20)
    if os.environ.get('DTRACE'):
        lines.append('SetEnv Doom64Trace 1')
    if os.environ.get('DTUNE'):
        lines.append('SetEnv Doom64Tune %s' % os.environ['DTUNE'])
    if os.environ.get('DRESTART'):
        lines.append('SetEnv Doom64Restart %s' % os.environ['DRESTART'])
    extra = [kv.split('=', 1) for kv in os.environ.get('DENV', '').split(',') if '=' in kv]
    for k, v in extra:
        lines.append('SetEnv %s %s' % (k, v))
    warp = '' if os.environ.get('DMAP') == 'none' else '-warp %s -skill 3 ' % os.environ.get('DMAP', '1')
    lines += ['%s/Doom64 %s-quitafter %s %s%s >>%s/%s.out' %
              (DEST, warp, os.environ.get('DTICS', '600'), sound, args,
               LOG, tag),
              'Echo "Doom64 rc=$RC" >>%s/%s.out' % (LOG, tag),
              'UnSetEnv Doom64Shot', 'UnSetEnv Doom64ShotDir', 'UnSetEnv Doom64Trace',
              'UnSetEnv RadeonGLLog', 'UnSetEnv Doom64Profile', 'UnSetEnv Doom64ProfileLongs',
              'UnSetEnv Doom64Tune', 'UnSetEnv Doom64Restart', 'UnSetEnv Doom64ShotMenu',
              ] + ['UnSetEnv %s' % k for k, v in extra] + (['Assign LIBS: %s' % libs_q, 'Avail >NIL: FLUSH'] if libs_q is not None else []) + [
              'Copy %s/#? TO %s QUIET' % (LOG, DEST),
              'Delete >NIL: %s ALL QUIET FORCE' % LOG,
              'Echo >%s/done done' % DEST]
    a.write_file(DEST + '/run', ('\n'.join(lines) + '\n').encode('latin-1'))
    a.exec_command('Delete >NIL: %s/done %s/%s.out %s/%s-lib.log %s/%s.prof' %
                   (DEST, DEST, tag, DEST, tag, DEST, tag), timeout=20)

    quit_blankers(a)
    a.exec_command('Run >NIL: Execute %s/run' % DEST, timeout=30)
    t0 = time.time()
    limit = float(os.environ.get('DLIMIT', '600'))
    done = False
    # DQUIET=s: no request to the Amiga for the first s seconds of the run
    # (the network traffic of the polls costs the PiStorm's pan refreshes)
    quiet = float(os.environ.get('DQUIET', '0'))
    if quiet > 0:
        time.sleep(min(quiet, limit))
    while time.time() - t0 < limit:
        try:
            a.read_file(DEST + '/done')
            done = True
            break
        except Exception:
            time.sleep(3)
    print('done' if done else 'NOT DONE after %.0f s' % limit, '%.0f s' % (time.time() - t0))
    if not done:
        # standing rule: a run that overstays gets a screenshot first (a
        # commodity's requester looks exactly like a GL hang)
        try:
            g = connect_slow().screenshot(x=0, y=0, w=640, h=480)
            path = os.path.join(OUT, tag + '-hang.ppm')
            with open(path, 'wb') as f:
                f.write(b'P6\n%d %d\n255\n' % (g.width, g.height))
                f.write(g.pixels if g.palette is None else
                        bytes(c for p in g.pixels for c in g.palette[p]))
            print('hang screenshot', path)
        except Exception as e:
            print('no screenshot', e)
    try:
        # not done: the log is still in RAM: (the copy comes after the program)
        data = a.read_file('%s/%s.out' % (DEST if done else LOG, tag))
        open(os.path.join(OUT, tag + '.out'), 'wb').write(data)
        print('=== %s.out' % tag)
        print(data.decode('latin-1').replace('\r', '\n'))
    except Exception as e:
        print('no output', e)
    try:
        data = connect_slow().read_file('%s/%s-lib.log' % (DEST, tag))
        open(os.path.join(OUT, tag + '-lib.log'), 'wb').write(data)
        print('=== %s-lib.log (%d bytes)' % (tag, len(data)))
        print(data.decode('latin-1').replace('\r', '\n')[-3000:])
    except Exception:
        pass
    if prof and done:
        try:
            data = fetch_big(connect_slow(), '%s/%s.prof' % (DEST, tag))
            path = os.path.join(OUT, tag + '.prof')
            open(path, 'wb').write(data)
            # the profile is only readable with the binary that ran
            exe = os.path.join(OUT, tag + '.Doom64')
            if os.environ.get('DUPLOAD', '1') == '0':
                print('  DUPLOAD=0: the saved binary is dist\'s -- check it is the one that ran')
            open(exe, 'wb').write(open(BIN, 'rb').read())
            syms = os.path.join(OUT, tag + '.syms')
            src_syms = BIN + '.syms' if os.environ.get('DBIN') else os.path.join(ROOT, 'build', 'Doom64.syms')
            open(syms, 'wb').write(open(src_syms, 'rb').read())
            print('profile', path, len(data))
            print('  python3 tools/prof_report.py %s %s --progsyms %s [--libfuncs ...]' %
                  (path, exe, syms))
        except Exception as e:
            print('no profile', e)
    if shot and done:
        for one in shot.split(','):      # DSHOT=N or N,M,...
            name = 'Doom64Shot-%s.ppm' % one.strip()
            try:
                data = fetch_big(connect_slow(), DEST + '/' + name)
                path = os.path.join(OUT, '%s-%s' % (tag, name))
                open(path, 'wb').write(data)
                print('shot', path, len(data))
            except Exception as e:
                print('no shot', name, e)


    if shotmenu and done:
        for k in range(1, 5):
            name = 'Doom64Shot-menu-%d.ppm' % k
            try:
                data = fetch_big(connect_slow(), DEST + '/' + name)
                path = os.path.join(OUT, '%s-%s' % (tag, name))
                open(path, 'wb').write(data)
                print('shot', path, len(data))
            except Exception as e:
                print('no shot', name, e)
                break


if __name__ == '__main__':
    main()
