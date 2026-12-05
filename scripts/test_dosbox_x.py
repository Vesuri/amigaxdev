#!/usr/bin/env python3
"""The scripted DOSBox-X arms, pins its dates and records a guest program; its tree check
catches planted edits.

    test_dosbox_x.py BINARY [--source SOURCE] [--baseline BINARY]

Runs a 64-byte COM program (16 NOPs, then create OUT.TXT, write a byte, seek, close, exit) headless
with DOSREF_TRACE and checks: the trace arms at the program's entry (DOSREF_ROOT), the arm event
carries DOSREF_DATE, the root module's executed count is exactly the program's 33 instruction
starts, and with DOSREF_FIXED_FILE_CLOCK=1 the written file's host time is DOSREF_DATE at 12:00.
A run without DOSREF_DATE must stop with an error naming it. A second program checks the data-read
watch: DOSREF_READ_WATCH on one data byte logs exactly its four reads (direct, [bx] as a word,
lodsb, an es: override) by reader, and nothing on a range of code that is only fetched;
DOSREF_CODE_READS logs exactly the 16 reads of a checksum loop over the program's own executed
bytes; DOSREF_READ_WATCH_EVENTS=2 logs two events of each kind with the value read; a bad range
stops the run. A poll-loop program with a two-key script checks the snapshot forms: /0 is taken
before the first key, /1 while the second key is held, counting from the first key's release like
that key, and a plain snapshot after the script; each bad /K is refused. With --baseline (a build
of the series before a change), a run with plain snapshots and keys must give byte-identical
outputs on both binaries. With --source, the tree check
(amigaxdev.dos.dosbox_x verify) must pass on SOURCE and fail on each plant: an edit to a file the
series touches, a patched file newer than the binary, an edit to a tracked file it does not touch.
"""
from concurrent.futures import ThreadPoolExecutor
import csv
import gzip
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / 'share' / 'pylib'))
from amigaxdev.dos import dosbox_x  # noqa: E402

DATE = (1991, 2, 3)
# 16 NOPs, then at 110h: create OUT.TXT, write one byte, seek to 0, close, exit. The seek ends
# the write: a close straight after a write takes DOS's date and time instead of the host clock.
PROGRAM = bytes([0x90] * 16) + bytes([
    0xB4, 0x3C, 0x31, 0xC9, 0xBA, 0x37, 0x01, 0xCD, 0x21,   # mov ah,3Ch; xor cx,cx; mov dx,137h; int 21h
    0x89, 0xC3, 0xB4, 0x40, 0xB9, 0x01, 0x00,               # mov bx,ax; mov ah,40h; mov cx,1
    0xBA, 0x37, 0x01, 0xCD, 0x21,                           # mov dx,137h; int 21h
    0xB8, 0x00, 0x42, 0x31, 0xC9, 0x31, 0xD2, 0xCD, 0x21,   # mov ax,4200h; xor cx,cx; xor dx,dx; int 21h
    0xB4, 0x3E, 0xCD, 0x21,                                 # mov ah,3Eh; int 21h
    0xB8, 0x00, 0x4C, 0xCD, 0x21,                           # mov ax,4C00h; int 21h
]) + b'OUT.TXT\0'
assert PROGRAM.index(b'OUT.TXT') == 0x37
EXECUTED = 33  # instruction starts: 16 NOPs and 17 instructions (modules.csv counts starts)
PROGRAM += bytes(64 - len(PROGRAM))

# The read-watch program: four reads of the data byte at offset 60h (161h after 100h), a
# checksum over the first 16 code bytes, then exit; the exit's bytes are only fetched.
DATA = 0x60
READS = bytes([
    0xA0, 0x60, 0x01,             # 00 mov al,[160h]
    0xBB, 0x60, 0x01,             # 03 mov bx,160h
    0x8B, 0x07,                   # 06 mov ax,[bx]        (a word: 160h-161h)
    0x1E, 0x07,                   # 08 push ds; pop es
    0xBE, 0x60, 0x01,             # 0A mov si,160h
    0xFC, 0xAC,                   # 0D cld; 0E lodsb
    0x26, 0xA0, 0x60, 0x01,       # 0F mov al,es:[160h]
    0xBE, 0x00, 0x01,             # 13 mov si,100h
    0xB9, 0x10, 0x00,             # 16 mov cx,16
    0xAC, 0xE2, 0xFD,             # 19 lodsb; 1A loop 19h
    0xB8, 0x00, 0x4C, 0xCD, 0x21,  # 1C mov ax,4C00h; 1F int 21h
])
READS += bytes(DATA - len(READS)) + bytes([0x5A, 0xA5]) + bytes(14)
WATCH_ROWS = {('T.COM', 0x00, 0x60, 1), ('T.COM', 0x06, 0x60, 2), ('T.COM', 0x0E, 0x60, 1),
              ('T.COM', 0x0F, 0x60, 1)}
CODE_ROWS = {('T.COM', 0x19, n, 1) for n in range(16)}

# The joystick program: 3 x 65536 reads of 201h with IF clear (over 100 emulated ms, so IRQ0
# is pending), then sti and 16 more: the second run follows the tick (irq 08).
JOY = bytes([
    0xBA, 0x01, 0x02,             # 00 mov dx,201h
    0xFA,                         # 03 cli
    0xBB, 0x03, 0x00,             # 04 mov bx,3
    0xB9, 0x00, 0x00,             # 07 mov cx,0
    0xEC, 0xE2, 0xFD,             # 0A in al,dx; 0B loop 0Ah
    0x4B, 0x75, 0xF7,             # 0D dec bx; 0E jnz 07h
    0xFB,                         # 10 sti
    0xB9, 0x10, 0x00,             # 11 mov cx,16
    0xEC, 0xE2, 0xFD,             # 14 in al,dx; 15 loop 14h
    0xB8, 0x00, 0x4C, 0xCD, 0x21,  # 17 mov ax,4C00h; 1A int 21h
])
JOY += bytes(64 - len(JOY))

# The snapshot program: 4 x 65536 visits of the poll site at 06h, every second instruction.
POLL = 0x06
LOOP = bytes([
    0xBB, 0x04, 0x00,             # 00 mov bx,4
    0xB9, 0x00, 0x00,             # 03 mov cx,0
    0x90,                         # 06 nop               (the poll site)
    0xE2, 0xFD,                   # 07 loop 06h
    0x4B,                         # 09 dec bx
    0x75, 0xF7,                   # 0A jnz 03h
    0xB8, 0x00, 0x4C, 0xCD, 0x21,  # 0C mov ax,4C00h; 0F int 21h
])
LOOP += bytes(64 - len(LOOP))
HOLD = 1000
SCRIPT = {'DOSREF_DATE': '%04d-%02d-%02d' % DATE, 'DOSREF_KEY_HOLD': str(HOLD),
          'DOSREF_KEYS': f'T.COM+{POLL:x}#10=a,T.COM+{POLL:x}#5=b'}

CONF = """[sdl]
output=surface
[dosbox]
quit warning=false
memsize=4
[cpu]
core=normal
cputype=386
cycles=fixed 3000
[mixer]
nosound=false
[autoexec]
mount c "{drive}"
c:
T.COM
exit
"""


def run(binary, scratch, env_extra, program=PROGRAM, relative=False):
    """relative: mount C: as "c" from the run directory, so guest RAM does not hold the path."""
    drive = scratch / 'c'
    drive.mkdir()
    (drive / 'T.COM').write_bytes(program)
    conf = scratch / 'test.conf'
    conf.write_text(CONF.format(drive='c' if relative else drive))
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', HOME=str(scratch),
               DOSREF_TRACE='1', DOSREF_ROOT='T.COM', DOSREF_TRACE_DIR=str(scratch / 'out'),
               **env_extra)
    for name in ('DOSREF_DATE', 'DOSREF_FIXED_FILE_CLOCK'):
        if name not in env_extra:
            env.pop(name, None)
    result = subprocess.run([str(binary), '-nogui', '-nomenu', '-fastlaunch', '-time-limit', '30',
                             '-conf', str(conf)], cwd=scratch, env=env, capture_output=True,
                            text=True, errors='replace', timeout=120)
    return result, drive


def check_run(binary):
    with tempfile.TemporaryDirectory() as tmp:
        scratch = Path(tmp)
        result, drive = run(binary, scratch, {'DOSREF_DATE': '%04d-%02d-%02d' % DATE,
                                              'DOSREF_FIXED_FILE_CLOCK': '1'})
        out = scratch / 'out'
        if result.returncode or not (out / 'modules.csv').is_file():
            sys.exit(f'FAIL: the traced run exited {result.returncode} without modules.csv\n'
                     f'{result.stdout[-2000:]}{result.stderr[-2000:]}')
        rows = {r.split(',')[0]: r.split(',') for r in (out / 'modules.csv').read_text().split('\n')[1:] if r}
        if 'T.COM' not in rows or int(rows['T.COM'][2]) != EXECUTED:
            sys.exit(f'FAIL: modules.csv {rows} (want T.COM with {EXECUTED} instruction starts)')
        with gzip.open(out / 'events.csv.gz', 'rt') as f:
            arm = [line for line in f if ',arm,' in line]
        if len(arm) != 1 or 'dos_date=%04d-%02d-%02d' % DATE not in arm[0]:
            sys.exit(f'FAIL: arm events {arm}')
        written = drive / 'OUT.TXT'
        want = time.mktime((*DATE, 12, 0, 0, 0, 0, -1))
        if not written.is_file() or written.stat().st_mtime != want:
            sys.exit(f'FAIL: OUT.TXT host time {written.stat().st_mtime if written.is_file() else None}, '
                     f'want {want}')
    with tempfile.TemporaryDirectory() as tmp:
        result, _ = run(binary, Path(tmp), {})
        if result.returncode == 0 or 'DOSREF_DATE' not in result.stdout + result.stderr:
            sys.exit(f'FAIL: a run without DOSREF_DATE exited {result.returncode} without naming it')
    print(f'RUN PASS: armed at T.COM, {EXECUTED} instructions executed, DOSREF_DATE in DOS and on the host file')


def rows(path):
    out = set()
    for line in path.read_text().split('\n')[1:]:
        if line:
            m, o, tm, to, w, n = line.split(',')
            if tm != 'T.COM' or int(n) != 1:
                return {('unexpected', line)}
            out.add((m, int(o, 16), int(to, 16), int(w)))
    return out


def check_read_watch(binary):
    with tempfile.TemporaryDirectory() as tmp:
        scratch = Path(tmp)
        env = {'DOSREF_DATE': '%04d-%02d-%02d' % DATE, 'DOSREF_READ_WATCH': 'T.COM+60,T.COM+1C-20',
               'DOSREF_CODE_READS': '1', 'DOSREF_READ_WATCH_EVENTS': '2'}
        result, _ = run(binary, scratch, env, READS)
        out = scratch / 'out'
        if result.returncode or not (out / 'read-watch.csv').is_file() or not (out / 'code-reads.csv').is_file():
            sys.exit(f'FAIL: the read-watch run exited {result.returncode} without its outputs\n'
                     f'{result.stdout[-2000:]}{result.stderr[-2000:]}')
        got = rows(out / 'read-watch.csv')
        if got != WATCH_ROWS:
            sys.exit(f'FAIL: read-watch.csv {sorted(got)}, want {sorted(WATCH_ROWS)}')
        got = rows(out / 'code-reads.csv')
        if got != CODE_ROWS:
            sys.exit(f'FAIL: code-reads.csv {sorted(got)}, want {sorted(CODE_ROWS)}')
        with gzip.open(out / 'events.csv.gz', 'rt') as f:
            events = [line for line in f if ',read_watch,' in line or ',code_read,' in line]
        kinds = [e.split(',')[1] for e in events]
        if kinds.count('read_watch') != 2 or kinds.count('code_read') != 2 or ' v=5a ' not in events[0]:
            sys.exit(f'FAIL: read events {events}')
    with tempfile.TemporaryDirectory() as tmp:
        result, _ = run(binary, Path(tmp), {'DOSREF_DATE': '%04d-%02d-%02d' % DATE,
                                            'DOSREF_READ_WATCH': 'T.COM+60-50'}, READS)
        if result.returncode == 0 or 'DOSREF_READ_WATCH' not in result.stdout + result.stderr:
            sys.exit(f'FAIL: a bad DOSREF_READ_WATCH range exited {result.returncode} without naming it')
    print(f'READ WATCH PASS: {len(WATCH_ROWS)} watched reads, none on fetched code, '
          f'{len(CODE_ROWS)} code reads, events with values, a bad range refused')


def check_joystick(binary):
    with tempfile.TemporaryDirectory() as tmp:
        scratch = Path(tmp)
        result, _ = run(binary, scratch, {'DOSREF_DATE': '%04d-%02d-%02d' % DATE, 'DOSREF_JOYSTICK': '1'}, JOY)
        path = scratch / 'out' / 'joystick.csv'
        if result.returncode or not path.is_file():
            sys.exit(f'FAIL: the joystick run exited {result.returncode} without joystick.csv\n'
                     f'{result.stdout[-2000:]}{result.stderr[-2000:]}')
        with path.open() as f:
            got = [(r['write'], int(r['repeat']), r.get('irq'), r.get('irq_at'), r.get('irq_gap'))
                   for r in csv.DictReader(f)]
        if len(got) != 2 or got[0][:2] != ('0', 3 * 65536) or got[0][2] not in ('', '08') \
                or got[1][:4] != ('0', 16, '08', 'T.COM+0x00014') or not got[1][4].isdigit() \
                or int(got[1][4]) < 1:
            sys.exit(f'FAIL: joystick.csv runs {got}, want {3 * 65536} reads, then 16 after irq 08 '
                     'taken before T.COM+14h with a positive instruction gap')
    print(f'JOYSTICK PASS: a hardware interrupt splits a run of 201h reads and names its vector, '
          'the instruction it was taken before and the instructions to the next access')


def events(out, kinds):
    with gzip.open(out / 'events.csv.gz', 'rt') as f:
        return [(int(r['icount']), r['kind'], r['detail'].split(' ')[0])
                for r in csv.DictReader(f) if r['kind'] in kinds]


def outputs(out):
    """Every output file's bytes by relative path, the event log decompressed."""
    return {str(p.relative_to(out)): gzip.decompress(p.read_bytes()) if p.suffix == '.gz' else p.read_bytes()
            for p in sorted(out.rglob('*')) if p.is_file()}


def check_snapshots(binary, baseline=None):
    snaps = f's0@T.COM+{POLL:x}#3/0,s1@T.COM+{POLL:x}#20/1,s2@T.COM+{POLL:x}#3'
    with tempfile.TemporaryDirectory() as tmp:
        scratch = Path(tmp)
        result, _ = run(binary, scratch, dict(SCRIPT, DOSREF_SNAPSHOTS=snaps), LOOP)
        out = scratch / 'out'
        if result.returncode or not (out / 'events.csv.gz').is_file():
            sys.exit(f'FAIL: the snapshot run exited {result.returncode} without events.csv.gz\n'
                     f'{result.stdout[-2000:]}{result.stderr[-2000:]}')
        got = events(out, ('snapshot', 'key_down', 'key_up'))
        order = [(k, d) for _, k, d in got]
        want = [('snapshot', 's0'), ('key_down', 'a'), ('key_up', 'a'), ('key_down', 'b'),
                ('snapshot', 's1'), ('key_up', 'b'), ('snapshot', 's2')]
        if order != want:
            sys.exit(f'FAIL: snapshot and key events {order}, want {want}')
        at = {(k, d): i for i, k, d in got}
        # The poll site is every second instruction. /0 counts from arming (the 3rd visit is
        # instruction 7); /1 counts from the instruction that releases a, as key b does;
        # a plain snapshot from the instruction after the last release.
        rel = {'s0': at['snapshot', 's0'],
               'b': at['key_down', 'b'] - at['key_up', 'a'],
               's1': at['snapshot', 's1'] - at['key_up', 'a'],
               's2': at['snapshot', 's2'] - at['key_up', 'b']}
        if rel != {'s0': 7, 'b': 2 * (5 - 1), 's1': 2 * (20 - 1), 's2': 2 * 3}:
            sys.exit(f'FAIL: snapshot positions {rel} (s0 at an instruction, the rest after a key_up)')
        for name, n in (('s0', 3), ('s1', 20), ('s2', 3)):
            regs = (out / f'snap-{name}' / 'regs.txt').read_text()
            if f'hits={n}\n' not in regs or f'ip={0x100 + POLL:04x}' not in regs:
                sys.exit(f'FAIL: snap-{name}/regs.txt {regs!r}, want hits={n} at {0x100 + POLL:04x}')
    bad = [(f'x@T.COM+{POLL:x}/3', 'waits for 3 keys, DOSREF_KEYS has 2'),
           (f'x@T.COM+{POLL:x}/1,y@T.COM+{POLL:x}/0', 'fewer than the snapshot before it (1)'),
           (f'x@T.COM+{POLL:x},y@T.COM+{POLL:x}/1', 'fewer than the snapshot before it (2)'),
           (f'x@T.COM+{POLL:x}/', 'bad snapshot spec'),
           (f'x@T.COM+{POLL:x}/1x', 'bad snapshot spec'),
           (f'x@T.COM+{POLL:x}/-1', 'bad snapshot spec')]

    def refused(case):
        spec, message = case
        with tempfile.TemporaryDirectory() as tmp:
            result, _ = run(binary, Path(tmp), dict(SCRIPT, DOSREF_SNAPSHOTS=spec), LOOP)
            return result.returncode != 0 and message in result.stdout + result.stderr
    jobs = int(os.environ.get('AMIGA_JOBS') or (os.cpu_count() + 1) // 2)
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        missed = [spec for (spec, _), ok in zip(bad, pool.map(refused, bad)) if not ok]
    if missed:
        sys.exit(f'FAIL: snapshot specs not refused with their message: {missed}')
    identical = ''
    if baseline:
        plain = dict(SCRIPT, DOSREF_SNAPSHOTS=f's0@T.COM+{POLL:x}#3,s1@T.COM+{POLL:x}#7')

        def traced(b):
            tmp = tempfile.TemporaryDirectory()
            result, _ = run(b, Path(tmp.name), plain, LOOP, relative=True)
            if result.returncode:
                sys.exit(f'FAIL: the plain snapshot run on {b} exited {result.returncode}')
            return tmp, outputs(Path(tmp.name) / 'out')
        with ThreadPoolExecutor(max_workers=2) as pool:
            (t1, new), (t2, old) = pool.map(traced, (binary, baseline))
        t1.cleanup()
        t2.cleanup()
        differ = sorted(k for k in new.keys() | old.keys() if new.get(k) != old.get(k))
        if differ or 'snap-s1/regs.txt' not in new:
            sys.exit(f'FAIL: plain snapshots differ from the baseline in {differ or "(no snapshots)"}')
        identical = f', plain snapshots byte-identical to the baseline in {len(new)} files'
    print(f'SNAPSHOT PASS: /0 before the script, /1 while the next key is held, plain after it, '
          f'{len(bad)} bad specs refused{identical}')


def plant(source, path, change):
    """Apply change(path), return verify()'s error or None, then restore bytes and times."""
    path = source / path
    data, stat = path.read_bytes(), path.stat()
    try:
        change(path)
        dosbox_x.verify(source)
        return None
    except ValueError as e:
        return str(e)
    finally:
        path.write_bytes(data)
        os.utime(path, ns=(stat.st_atime_ns, stat.st_mtime_ns))


def check_tree(source):
    dosbox_x.verify(source)
    binary = (source / 'src' / 'dosbox-x').stat().st_mtime
    plants = [
        ('edit to a patched file', 'src/misc/dosref_trace.cpp',
         lambda p: (p.write_bytes(p.read_bytes() + b'\n'), os.utime(p, (binary - 10, binary - 10))),
         'DIFFERS FROM THE PATCH SERIES'),
        ('patched file newer than the binary', 'src/misc/dosref_trace.cpp',
         lambda p: os.utime(p, (binary + 10, binary + 10)), 'OLDER THAN ITS SOURCE'),
        ('edit to an unpatched tracked file', 'README.md',
         lambda p: p.write_bytes(p.read_bytes() + b'\n'), 'UNEXPECTED CHANGES'),
    ]
    missed = [what for what, path, change, expect in plants
              if expect not in (plant(source, path, change) or '')]
    dosbox_x.verify(source)
    if missed:
        sys.exit('FAIL: the tree check missed: ' + ', '.join(missed))
    print(f'TREE PASS: {len(plants)} plants caught, tree restored')


def main():
    args = sys.argv[1:]
    if not args or args[0].startswith('-'):
        sys.exit(__doc__)
    check_run(Path(args[0]).resolve())
    check_read_watch(Path(args[0]).resolve())
    check_joystick(Path(args[0]).resolve())
    check_snapshots(Path(args[0]).resolve(),
                    Path(args[args.index('--baseline') + 1]).resolve() if '--baseline' in args else None)
    if '--source' in args:
        check_tree(Path(args[args.index("--source") + 1]).resolve())


if __name__ == '__main__':
    main()
