#!/usr/bin/env python3
"""Checks of amigaxdev.ledger, each with a control, and planted defects that must fail them.

In a scratch directory, a check that counts its own runs:
  hit        a second run with the same inputs does not run (the count stays 1)
  input      an input file's content changed: it runs again (2)
  tool       a tool's output changed: it runs again (3)
  failure    a failing command records nothing, and reruns (exit 1 twice, no .ok)
  bound      with a recorded pass of 0.1 CPU s, a run spinning past its CPU bound is
             stopped as a named failure (RUN / OVER ITS BOUND), and records nothing;
             control: a quick run passes
  wall       a run that waits (sleeps) for longer than that bound passes: the bound
             is CPU time, so the machine's load cannot fail a check
  idle       a run whose CPU time stops growing is stopped (RUN / NO CPU PROGRESS);
             control: one that keeps starting short processes is not
  stall      a run whose log stops growing is stopped (RUN / NO PROGRESS)
  affected   `affected` lists exactly the checks whose inputs changed
  parallel   threads saving the digest cache at once all succeed, and leave a readable
             cache and no temporary file
  cache      an input rewritten with the same size and its mtime set back still reruns
             (the digest cache keys on ctime too); control: the cache holds the file
  watch      with --watch: a read of an undeclared watched file fails the run
             (RUN / UNDECLARED INPUT) and records nothing; so does one under a sibling
             whose name starts with a declared input's (in2/ against in), and one named to
             a subprocess (cat w/x.txt); controls: a declared read passes, a write to a
             watched file passes (writes are not inputs), and a sitecustomize already on
             PYTHONPATH still runs

--sabotage plants each defect in turn and requires the checks to fail:
  names-only (the key hashes file names, not content), no-tools (tool output ignored),
  record-failures (a failing run is recorded), no-bound (the limit is never enforced),
  wall-bound (the group's CPU time counted as wall time), no-idle (idle never enforced),
  stat-only (the digest cache trusts size and mtime alone), no-readlog (the read log not
  loaded), loose-prefix (an input covers any path starting with its name), no-args
  (subprocess arguments not logged), writes-read (writes logged as reads), shared-tmp (every
  cache writer uses one temporary name).
"""
from __future__ import annotations

import argparse
import contextlib
import io
import os
import itertools
import json
import shutil
import sys
import tempfile
import threading
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / 'share' / 'pylib'))
from amigaxdev import ledger as L  # noqa: E402

REAL = dict(save_cache=L.save_cache, file_digest=L.file_digest, digest=L.digest, run=L.run, bound=L.bound, group_cpu=L.group_cpu,
            stat_key=L.stat_key, READLOG=L.READLOG, undeclared=L.undeclared)


def quiet(fn, *args, **kw):
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        rc = fn(*args, **kw)
    return rc, out.getvalue()


def checks() -> list[str]:
    fails = []
    with tempfile.TemporaryDirectory() as tmp:
        base = Path(tmp)
        L.RESULTS, L.LOGS, L._cache = base / 'results', base / 'logs', None
        (base / 'in').mkdir()
        (base / 'in/a.txt').write_text('one\n')
        (base / 'tool.txt').write_text('v1\n')
        count = base / 'count'
        count.write_text('0')
        cmd = [sys.executable, '-c', f"p='{count}'; n=int(open(p).read())+1; open(p,'w').write(str(n)); print('ran', n)"]

        def go(name='c', command=cmd, limit=60.0, stall=0.0, idle=0.0):
            return quiet(L.run, name, ['in'], [f'cat "{base / "tool.txt"}"'], command, limit, stall, base, idle)

        go()
        go()
        if count.read_text() != '1':
            fails.append(f'hit: ran {count.read_text()} times for unchanged inputs')
        (base / 'in/a.txt').write_text('two\n')
        go()
        if count.read_text() != '2':
            fails.append('input: a changed input did not rerun')
        go()
        if count.read_text() != '2':
            fails.append('input control: unchanged after the change, yet it reran')
        (base / 'tool.txt').write_text('v2\n')
        go()
        if count.read_text() != '3':
            fails.append('tool: a changed tool output did not rerun')

        bad = [sys.executable, '-c', 'import sys; print("no"); sys.exit(3)']
        r1, _ = go('f', bad)
        r2, _ = go('f', bad)
        if (r1, r2) != (1, 1) or (L.RESULTS / 'f.ok').exists():
            fails.append(f'failure: exits {r1},{r2}; recorded={(L.RESULTS / "f.ok").exists()}')

        L.LIMIT_FLOOR, L.CPU_POLL = 1.0, 0.2
        spin = 'import time; print("x", flush=True)\nt = time.time()\nwhile time.time() - t < 8: pass'
        (L.RESULTS / 'slow.ok').write_text('{"key": "old", "cpu": 0.1}\n')
        rc, out = go('slow', [sys.executable, '-c', spin])
        if rc != 1 or 'OVER ITS BOUND' not in out or L.load('slow')['key'] != 'old':
            fails.append(f'bound: rc={rc}, {out.strip()[:80]}')
        rc, out = go('quick', [sys.executable, '-c', 'import time; print("x", flush=True); time.sleep(0.3)'])
        if rc != 0:
            fails.append(f'bound control: a run within its bound failed: {out.strip()[:80]}')
        (L.RESULTS / 'waits.ok').write_text('{"key": "old", "cpu": 0.1}\n')
        rc, out = go('waits', [sys.executable, '-c', 'import time; print("x", flush=True); time.sleep(3)'])
        if rc != 0:
            fails.append(f'wall: a run that only waited past its CPU bound failed: {out.strip()[:80]}')
        rc, out = go('idle', [sys.executable, '-c', 'import time; print("x", flush=True); time.sleep(5)'],
                     idle=1.0)
        if rc != 1 or 'NO CPU PROGRESS' not in out:
            fails.append(f'idle: rc={rc}, {out.strip()[:80]}')
        churn = ('import subprocess, sys, time\nfor _ in range(12):\n'
                 '    subprocess.run([sys.executable, "-c", "import time; time.sleep(0.5)"]); time.sleep(0.1)')
        rc, out = go('churn', [sys.executable, '-c', churn], idle=1.5)
        if rc != 0:
            fails.append(f'idle control: a run starting short processes was stopped: {out.strip()[:80]}')
        rc, out = go('stall', [sys.executable, '-c', 'import time; print("x", flush=True); time.sleep(5)'],
                     stall=1.0)
        if rc != 1 or 'NO PROGRESS' not in out:
            fails.append(f'stall: rc={rc}, {out.strip()[:80]}')
        L.LIMIT_FLOOR, L.CPU_POLL = 30.0, 2.0

        a = base / 'in/a.txt'
        a.write_text('ten\n')
        go()
        before = count.read_text()
        st = a.stat()
        a.write_text('six\n')                       # same size
        os.utime(a, ns=(st.st_atime_ns, st.st_mtime_ns))
        go()
        if count.read_text() == before:
            fails.append('cache: a same-size rewrite with its mtime set back did not rerun')
        if str(a.resolve()) not in (L._cache or {}):
            fails.append('cache control: the digest cache does not hold the input')

        (base / 'in/a.txt').write_text('three\n')
        _, out = quiet(L.affected, base)
        listed = set(out.split())
        if listed != {'c', 'quick', 'slow', 'waits', 'churn'}:   # slow: an incomplete record never stands
            fails.append(f'affected: listed {sorted(listed)}, expected c, quick, slow, waits and churn')

        for d, f in (('w', 'x.txt'), ('in2', 'b.txt')):
            (base / d).mkdir()
            (base / d / f).write_text('data\n')

        def watched(name, code, watch):
            rc, out = quiet(L.run, name, ['in'], [], [sys.executable, '-c', code], 60.0, 0.0, base, 0.0,
                            watch=watch)
            return rc, out, (L.RESULTS / f'{name}.ok').exists()

        for name, code, watch, bad in (
                ('r-undeclared', "open('w/x.txt').read()", ['w'], 'w/x.txt'),
                ('r-prefix', "open('in2/b.txt').read()", ['in2'], 'in2/b.txt'),
                ('r-arg', "import subprocess; subprocess.run(['cat', 'w/x.txt'], capture_output=True)", ['w'],
                 'w/x.txt')):
            rc, out, ok = watched(name, code, watch)
            if rc != 1 or f'UNDECLARED INPUT {bad}' not in out or ok:
                fails.append(f'watch: {name}: rc={rc}, recorded={ok}, {out.strip()[:100]}')
        for name, code, watch in (('r-declared', "open('in/a.txt').read()", ['in', 'w']),
                                  ('r-write', "open('w/out.txt', 'w').write('x')", ['w'])):
            rc, out, ok = watched(name, code, watch)
            if rc != 0 or not ok:
                fails.append(f'watch control: {name}: rc={rc}, {out.strip()[:100]}')
        theirs = base / 'theirs'
        theirs.mkdir()
        (theirs / 'sitecustomize.py').write_text('print("their sitecustomize")\n')
        old = os.environ.get('PYTHONPATH')
        os.environ['PYTHONPATH'] = str(theirs)
        try:
            rc, out, ok = watched('r-chain', 'pass', ['w'])
        finally:
            if old is None:
                del os.environ['PYTHONPATH']
            else:
                os.environ['PYTHONPATH'] = old
        if rc != 0 or 'their sitecustomize' not in (L.LOGS / 'r-chain.log').read_text():
            fails.append(f'watch control: an existing sitecustomize did not run: rc={rc}')

        # parallel: concurrent saves of the digest cache neither fail nor leave a broken
        # or stray file.
        errors = []

        def saves():
            try:
                for _ in range(40):
                    L.save_cache()
            except Exception as e:
                errors.append(repr(e))
        threads = [threading.Thread(target=saves) for _ in range(8)]
        for t in threads:
            t.start()
        for t in threads:
            t.join()
        try:
            json.loads((L.results() / '.digests.json').read_text())
        except (OSError, ValueError) as e:
            errors.append(f'cache unreadable: {e!r}')
        stray = sorted(p.name for p in L.results().glob('*.tmp'))
        if errors or stray:
            fails.append(f'parallel: concurrent cache saves: {(errors + stray)[:2]}')
    return fails


PLANTS = {
    'names-only': lambda: setattr(L, 'file_digest', lambda p: 'same'),
    'no-tools': lambda: setattr(L, 'digest', lambda i, t, c, b=None: REAL['digest'](i, [], c, b)),
    'record-failures': lambda: setattr(L, 'run', _record_always),
    'no-bound': lambda: setattr(L, 'bound', lambda prev, lim: 1e9),
    'wall-bound': lambda: setattr(L, 'group_cpu', _wall_clock()),
    'no-idle': lambda: setattr(L, 'run', lambda *a, **k: REAL['run'](*a[:7], 0.0, **k)),
    'stat-only': lambda: setattr(L, 'stat_key', lambda p: [p.stat().st_size, p.stat().st_mtime_ns]),
    'no-readlog': lambda: setattr(L, 'READLOG', Path('/nonexistent')),
    'loose-prefix': lambda: setattr(L, 'undeclared', _loose),
    'no-args': lambda: setattr(L, 'READLOG', _readlog_copy('elif event == "subprocess.Popen":', 'elif False:')),
    'shared-tmp': lambda: setattr(L, 'save_cache', _shared_tmp),
    'writes-read': lambda: setattr(L, 'READLOG', _readlog_copy('def _reading(mode, flags) -> bool:',
                                                               'def _reading(mode, flags) -> bool:\n    return True')),
}
_copies = []


def _readlog_copy(old, new):
    """The read log with one edit, in a scratch directory."""
    d = Path(tempfile.mkdtemp())
    _copies.append(d)
    text = (REAL['READLOG'] / 'sitecustomize.py').read_text()
    assert text.count(old) == 1, old
    (d / 'sitecustomize.py').write_text(text.replace(old, new))
    return d


def _loose(reads, inputs, base):
    covers = [os.path.realpath(base / spec) for spec in inputs]
    return sorted({os.path.relpath(r.split(' ', 1)[1], os.path.realpath(base)) for r in reads
                   if not any(r.split(' ', 1)[1].startswith(c) for c in covers)})


def _shared_tmp():
    """One fixed temporary name for every writer."""
    if L._cache is not None:
        L.results().mkdir(parents=True, exist_ok=True)
        tmp = L._cache_file().with_suffix('.tmp')
        tmp.write_text(json.dumps(L._cache))
        tmp.replace(L._cache_file())


def _wall_clock():
    """A CPU measure that counts elapsed time: one poll interval per sample."""
    ticks = itertools.count(1)
    return lambda pgid, seen: next(ticks) * L.CPU_POLL


def _record_always(name, inputs, tools, command, limit, stall, base, idle=600.0, watch=None):
    rc = REAL['run'](name, inputs, tools, command, limit, stall, base, idle, watch)
    if rc:
        L.RESULTS.mkdir(parents=True, exist_ok=True)
        L.record_path(name).write_text('{"key": "x", "seconds": 1}\n')
    return rc


def restore():
    for k, v in REAL.items():
        setattr(L, k, v)
    while _copies:
        shutil.rmtree(_copies.pop(), ignore_errors=True)
    L.LIMIT_FLOOR, L.CPU_POLL = 30.0, 2.0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--sabotage', action='store_true')
    a = ap.parse_args()
    if not a.sabotage:
        fails = checks()
        for f in fails:
            print('FAIL', f)
        print('LEDGER PASS' if not fails else f'LEDGER FAIL: {len(fails)}')
        return 1 if fails else 0
    missed = []
    for name, plant in PLANTS.items():
        plant()
        try:
            fails = checks()
        finally:
            restore()
        print(f'{name:16} caught: {fails[0] if fails else "NOT CAUGHT"}')
        if not fails:
            missed.append(name)
    print('LEDGER SABOTAGE PASS' if not missed else 'LEDGER SABOTAGE FAIL: ' + ', '.join(missed))
    return 1 if missed else 0


if __name__ == '__main__':
    sys.exit(main())
