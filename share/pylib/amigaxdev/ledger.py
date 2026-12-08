#!/usr/bin/env python3
"""The result ledger and the bounded runner: a check's result stands until its inputs change.

Each check names its inputs: files and directories (hashed by content, recursively, caches
skipped), tool commands (hashed by their output, e.g. a version line) and its own command
line. A pass writes RESULTS/NAME.ok with that key, the inputs and the time it took; a rerun
with the same key prints the stored result instead of running. A failure records nothing.

File digests are cached by (size, mtime, ctime, inode), so a key over gigabytes of unchanged
reference data costs a stat per file. ctime changes on every write and cannot be set back, so
an edit that restores the size and mtime still rehashes.

Every run is bounded by its own measured cost in CPU time, never wall-clock time, so the
machine's load from other work cannot fail a check. The cost is the CPU time of the run's
process group (every process it starts, emulators included). A run is stopped as a named
failure when it spins past twice its last pass's CPU time (at least LIMIT_FLOOR more; with no
record, --limit seconds at $AMIGA_JOBS cores), when its CPU time stops growing and it starts no
process for --idle seconds, or when its log stops growing for --stall seconds (where asked).

With --watch PATH, the run keeps a read log: every Python process it starts logs the files
under PATH it opens for reading or names to a subprocess (amigaxdev/readlog), and a run that
read one no --input covers fails (RUN / UNDECLARED INPUT) and records nothing. So a check
whose declaration leaves out a file it reads cannot stand while that file changes. Watch
what checks select among (annotation tables, generated code); a read by a process that is
not Python is not seen. The log is LOGS/NAME.reads.

    python3 -m amigaxdev.ledger [--root DIR] run NAME [--input PATH]... [--tool CMD]...
            [--watch PATH]... [--limit S] [--idle S] [--stall S] -- CMD...
    python3 -m amigaxdev.ledger [--root DIR] affected     the recorded checks whose keys changed
    python3 -m amigaxdev.ledger [--root DIR] forget NAME  drop one record

DIR is the project root (default: the current directory); RESULTS is DIR/tmp/results
($AMIGA_LEDGER_DIR) and the logs DIR/tmp/test/NAME.log ($AMIGA_LEDGER_LOGS). One status line is
printed per check.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path.cwd()
RESULTS = Path(os.environ['AMIGA_LEDGER_DIR']) if os.environ.get('AMIGA_LEDGER_DIR') else None
LOGS = Path(os.environ['AMIGA_LEDGER_LOGS']) if os.environ.get('AMIGA_LEDGER_LOGS') else None
SKIP = {'__pycache__', '.DS_Store'}
LIMIT_FLOOR = 30.0          # CPU seconds
CPU_POLL = 2.0              # seconds between samples of the group's CPU time
JOBS = int(os.environ.get('AMIGA_JOBS') or max(1, (os.cpu_count() or 2) // 2))
READLOG = Path(__file__).resolve().parent / 'readlog'
_cache: dict[str, list] | None = None


def results() -> Path:
    return RESULTS or ROOT / 'tmp/results'


def logs() -> Path:
    return LOGS or ROOT / 'tmp/test'


def _cache_file() -> Path:
    return results() / '.digests.json'


def stat_key(path: Path) -> list:
    s = path.stat()
    return [s.st_size, s.st_mtime_ns, s.st_ctime_ns, s.st_ino]


def file_digest(path: Path) -> str:
    global _cache
    if _cache is None:
        try:
            _cache = json.loads(_cache_file().read_text())
        except (OSError, ValueError):
            _cache = {}
    real = str(path.resolve())
    key = stat_key(path)
    hit = _cache.get(real)
    if hit and hit[0] == key:
        return hit[1]
    h = hashlib.sha256()
    with path.open('rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    _cache[real] = [key, h.hexdigest()]
    return h.hexdigest()


def save_cache() -> None:
    """Write the digest cache through a temporary file of this process's own: ledger runs in
    parallel each replace the cache whole (the last one wins, a lost entry is only rehashed),
    and none can rename or truncate another's half-written file."""
    if _cache is not None:
        results().mkdir(parents=True, exist_ok=True)
        fd, name = tempfile.mkstemp(prefix=_cache_file().name + '.', suffix='.tmp', dir=results())
        try:
            with os.fdopen(fd, 'w') as f:
                f.write(json.dumps(_cache))
            os.replace(name, _cache_file())
        except BaseException:
            Path(name).unlink(missing_ok=True)
            raise


def tree(path: Path) -> list[Path]:
    if path.is_file():
        return [path]
    if not path.is_dir():
        raise SystemExit(f'LEDGER / INPUT MISSING: {path}')
    return sorted(p for p in path.rglob('*') if p.is_file() and not SKIP & set(p.parts))


def digest(inputs: list[str], tools: list[str], command: list[str], base: Path | None = None) -> str:
    """The key: every input file's name and content, every tool's output, the command."""
    base = base or ROOT
    h = hashlib.sha256()
    for spec in sorted(inputs):
        for p in tree(base / spec):
            h.update(f'file {p.relative_to(base) if p.is_relative_to(base) else p}\0'.encode())
            h.update(file_digest(p).encode())
    for t in sorted(tools):
        out = subprocess.run(t, shell=True, capture_output=True, cwd=base)
        if out.returncode:
            raise SystemExit(f'LEDGER / TOOL FAILED: {t}')
        h.update(f'tool {t}\0'.encode() + out.stdout)
    h.update(('command ' + '\0'.join(command)).encode())
    save_cache()
    return h.hexdigest()


def keyed(command: list[str], watch: list[str]) -> list[str]:
    """The command as keyed: a run with other watched paths is another run."""
    return command + (['\0watch'] + sorted(watch) if watch else [])


def undeclared(reads: list[str], inputs: list[str], base: Path) -> list[str]:
    """The logged paths no input covers (the input itself, or a file under it)."""
    covers = [os.path.realpath(base / spec) for spec in inputs]
    out = set()
    for line in reads:
        p = line.split(' ', 1)[1] if ' ' in line else line
        if not any(p == c or p.startswith(c.rstrip('/') + '/') for c in covers):
            out.add(os.path.relpath(p, os.path.realpath(base)))
    return sorted(out)


def record_path(name: str) -> Path:
    return results() / f'{name}.ok'


def load(name: str) -> dict | None:
    p = record_path(name)
    return json.loads(p.read_text()) if p.exists() else None


def bound(previous: dict | None, limit: float) -> float:
    """The CPU seconds a run may use: from the last pass's CPU time, else --limit seconds of
    wall time at $AMIGA_JOBS cores."""
    if previous and previous.get('cpu'):
        c = previous['cpu']
        return max(2.0 * c, c + LIMIT_FLOOR)
    if previous and previous.get('seconds'):
        s = previous['seconds']
        return max(1.5 * s, s + LIMIT_FLOOR) * JOBS
    return limit * JOBS


def cpu_seconds(text: str) -> float:
    """ps's TIME, [[H:]M:]S[.ss], in seconds."""
    total = 0.0
    for part in text.split(':'):
        total = total * 60 + float(part)
    return total


def group_cpu(pgid: int, seen: dict[int, float]) -> float:
    """The process group's CPU time: each process's latest TIME, kept after it exits."""
    out = subprocess.run(['ps', '-A', '-o', 'pid=,pgid=,time='], capture_output=True, text=True).stdout
    for line in out.splitlines():
        f = line.split()
        if len(f) == 3 and f[1] == str(pgid):
            try:
                seen[int(f[0])] = max(seen.get(int(f[0]), 0.0), cpu_seconds(f[2]))
            except ValueError:
                pass
    return sum(seen.values())


def run(name: str, inputs: list[str], tools: list[str], command: list[str], limit: float,
        stall: float, base: Path | None = None, idle: float = 600.0, watch: list[str] | None = None) -> int:
    base = base or ROOT
    watch = watch or []
    key = digest(inputs, tools, keyed(command, watch), base)
    previous = load(name)
    if previous and previous.get('key') == key:
        print(f"ok    {name} (ledger: inputs unchanged; passed in {previous['seconds']:.1f} s)")
        return 0
    limit = bound(previous, limit)
    logs().mkdir(parents=True, exist_ok=True)
    log = logs() / f'{name}.log'
    wrap = ['caffeinate', '-i'] if shutil.which('caffeinate') else []
    env = None
    reads = logs() / f'{name}.reads'
    reads.unlink(missing_ok=True)
    if watch:
        env = dict(os.environ, AMIGA_LEDGER_READS=str(reads),
                   AMIGA_LEDGER_WATCH=':'.join(os.path.realpath(base / w) for w in watch),
                   PYTHONPATH=os.pathsep.join([str(READLOG)] + ([os.environ['PYTHONPATH']]
                                                                if os.environ.get('PYTHONPATH') else [])))
    start = time.monotonic()
    why = None
    with log.open('wb') as out:
        proc = subprocess.Popen(wrap + command, cwd=base, stdout=out, stderr=subprocess.STDOUT,
                                start_new_session=True, env=env)
        size, grew = 0, start
        seen: dict[int, float] = {}
        cpu, sampled, busy, busy_cpu = 0.0, start, start, 0.0
        while proc.poll() is None:
            time.sleep(0.2)
            now = time.monotonic()
            n = log.stat().st_size
            if n != size:
                size, grew = n, now
            if now - sampled >= CPU_POLL:
                known = len(seen)
                cpu, sampled = group_cpu(proc.pid, seen), now
                if cpu - busy_cpu >= 1.0 or len(seen) > known:   # work, or a new process
                    busy, busy_cpu = now, cpu
            if cpu > limit:
                why = f'RUN / OVER ITS BOUND {limit:.0f} CPU s'
            elif idle and now - busy > idle:
                why = f'RUN / NO CPU PROGRESS FOR {idle:.0f} s'
            elif stall and now - grew > stall:
                why = f'RUN / NO PROGRESS FOR {stall:.0f} s'
            if why:
                os.killpg(proc.pid, signal.SIGKILL)   # this run's own process group only
                proc.wait()
                break
    seconds = time.monotonic() - start
    cpu = group_cpu(proc.pid, seen) if not why else cpu
    if watch and not why and not proc.returncode:
        extra = undeclared(reads.read_text().splitlines() if reads.exists() else [], inputs, base)
        if extra:
            why = f"RUN / UNDECLARED INPUT {', '.join(extra[:5])}{' ...' if len(extra) > 5 else ''}"
            with log.open('a') as out:
                out.writelines(f'ledger: {name} read an undeclared input: {x}\n' for x in extra)
    if why or proc.returncode:
        print(f"FAIL  {name} ({why or f'exit {proc.returncode}'}; {log})")
        sys.stdout.write(''.join(log.read_text(errors='replace').splitlines(True)[-15:]))
        return 1
    results().mkdir(parents=True, exist_ok=True)
    tail = log.read_text(errors='replace').splitlines()[-3:]
    record_path(name).write_text(json.dumps(dict(
        key=key, seconds=round(seconds, 2), cpu=round(cpu, 1), inputs=sorted(inputs), tools=sorted(tools),
        command=command, watch=sorted(watch), when=time.strftime('%Y-%m-%d %H:%M:%S'), tail=tail), indent=1) + '\n')
    print(f'ok    {name} ({seconds:.1f} s, {cpu:.0f} CPU s)')
    return 0


def affected(base: Path | None = None) -> int:
    base = base or ROOT
    for p in sorted(results().glob('*.ok')):
        r = json.loads(p.read_text())
        try:
            same = digest(r['inputs'], r['tools'], keyed(r['command'], r.get('watch', [])), base) == r['key']
        except KeyError:
            same = False          # an incomplete record never stands
        except SystemExit as e:
            same = False
            print(f'{p.stem}: {e}')
        if not same:
            print(p.stem)
    return 0


def main(argv: list[str] | None = None) -> int:
    global ROOT
    argv = sys.argv[1:] if argv is None else argv
    if '--' in argv:
        k = argv.index('--')
        argv, command = argv[:k], argv[k + 1:]
    else:
        command = []
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--root', type=Path)
    ap.add_argument('action', choices=['run', 'affected', 'forget'])
    ap.add_argument('name', nargs='?')
    ap.add_argument('--input', action='append', default=[])
    ap.add_argument('--tool', action='append', default=[])
    ap.add_argument('--watch', action='append', default=[],
                    help='fail a run whose Python processes read a file under PATH no --input covers')
    ap.add_argument('--limit', type=float, default=3600.0,
                    help='bound with no recorded pass: wall seconds at $AMIGA_JOBS cores, in CPU time')
    ap.add_argument('--idle', type=float, default=600.0, help='stop when the CPU time stops growing (s)')
    ap.add_argument('--stall', type=float, default=0.0, help='stop when the log stops growing (s)')
    a = ap.parse_args(argv)
    if a.root:
        ROOT = a.root.resolve()
    if a.action == 'affected':
        return affected()
    if not a.name:
        ap.error('NAME needed')
    if a.action == 'forget':
        record_path(a.name).unlink(missing_ok=True)
        return 0
    if not command:
        ap.error('run needs -- CMD')
    return run(a.name, a.input, a.tool, command, a.limit, a.stall, idle=a.idle, watch=a.watch)


if __name__ == '__main__':
    sys.exit(main())
