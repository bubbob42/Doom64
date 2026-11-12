"""doom64_ab.py <tag> <variant>=<Doom64Tune> ... [-- extra args]: an A/B of
Doom64Tune variants of ONE binary on a real Amiga, in ABBA order (A B C C B A
for three), each a -tour run of 600 tics (doom64_run.py does the run: logs in
RAM: during it, blankers quit first, Run + done file).

    A4K_HOST=192.168.2.132 python3 tools/hw/doom64_ab.py ab1 base= LD=LD q=q

One binary for all variants: a rebuild moves code and the 060's caches turn
that into +-1% (RadeonGL memory code-layout-060); a run-time switch does
not. The program is uploaded once, by the first run. The table at the end
has fps per run, the mean per variant and the library's dwords and lock
time (RadeonGLLog) where the library writes them.
"""
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, '..', '..'))


def run(tag, tune, extra, upload):
    env = dict(os.environ)
    env['DTUNE'] = tune
    env['DUPLOAD'] = '1' if upload else '0'
    env.setdefault('DLIMIT', '900')
    env.setdefault('DTICS', '600')
    cmd = [sys.executable, '-I', os.path.join(HERE, 'doom64_run.py'), tag, '-tour'] + extra
    out = subprocess.run(cmd, env=env, capture_output=True, text=True).stdout
    fps = re.search(r'([\d.]+) fps', out)
    dw = re.search(r'dwords: (\d+)', out)
    lock = re.search(r'lock per flush: mean (\d+) us', out)
    rc = re.search(r'Doom64 rc=(\d+)', out)
    if 'NOT STARTED' in out or 'NOT DONE' in out or not fps:
        print(out[-2000:])
        raise SystemExit('%s: no result' % tag)
    return (float(fps.group(1)), int(dw.group(1)) if dw else None,
            int(lock.group(1)) if lock else None, rc.group(1) if rc else '?')


def main():
    args = sys.argv[1:]
    if len(args) < 3:
        raise SystemExit(__doc__)
    extra = []
    if '--' in args:
        extra = args[args.index('--') + 1:]
        args = args[:args.index('--')]
    tag = args[0]
    variants = [a.split('=', 1) for a in args[1:]]
    order = variants + variants[::-1]
    results = {}
    first = True
    for i, (name, tune) in enumerate(order):
        t = '%s-%d-%s' % (tag, i, name)
        r = run(t, tune, extra, first)
        first = False
        results.setdefault(name, []).append(r)
        print('%-14s Doom64Tune=%-4s %6.1f fps  dwords %s  lock %s us  rc %s' %
              (t, tune or '-', r[0], r[1], r[2], r[3]), flush=True)
    print()
    base = sum(r[0] for r in results[variants[0][0]]) / len(results[variants[0][0]])
    for name, tune in variants:
        rs = results[name]
        mean = sum(r[0] for r in rs) / len(rs)
        print('%-6s %-4s mean %6.2f fps (%+.1f%% vs %s)  runs %s' %
              (name, tune or '-', mean, (mean / base - 1) * 100, variants[0][0],
               ' '.join('%.1f' % r[0] for r in rs)))


if __name__ == '__main__':
    main()
