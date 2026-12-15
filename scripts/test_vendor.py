#!/usr/bin/env python3
"""amigaxdev.vendor on a synthetic AmigaXDev checkout and a synthetic port (git repos in a temp
directory): sync, verify and its refusals, diff, baseline and fleet; and amigaxdev.dosrt lint on a project with the canonical runtime vendored.

    python3 scripts/test_vendor.py
"""
import contextlib
import io
import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'share/pylib'))
from amigaxdev import vendor as V  # noqa: E402
from amigaxdev.x86tr import TREE  # noqa: E402
from amigaxdev import dosrtlint  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]

GEN = '''import os, hashlib, sys
from pathlib import Path
sys.path.insert(0, '.')
from translator import core
out = Path('build/gen'); out.mkdir(parents=True, exist_ok=True)
body = core.body() + open('ref/input.txt').read() + ''.join(sorted(os.listdir('runs')))
digest = hashlib.sha256(body.encode()).hexdigest()
(out / 'prog.s').write_text(f'; generated\\n; inputs {os.getcwd()}\\n; generator x\\n; body {digest}\\n' + body)
Path('build/prog.o').write_bytes(b'OBJ' + os.getcwd().encode() + b'\\0' + body.encode())
'''


def sh(cwd, *cmd):
    subprocess.run(cmd, cwd=cwd, check=True, capture_output=True)


def repo(path):
    path.mkdir(parents=True)
    sh(path, 'git', 'init', '-q')
    sh(path, 'git', 'config', 'user.email', 't@t')
    sh(path, 'git', 'config', 'user.name', 't')
    sh(path, 'git', 'config', 'commit.gpgsign', 'false')


def commit(path, msg='c'):
    sh(path, 'git', 'add', '-A')
    sh(path, 'git', 'commit', '-q', '-m', msg)


def expect_fail(what, fn, text):
    try:
        with contextlib.redirect_stdout(io.StringIO()):
            fn()
    except SystemExit as e:
        if text in str(e):
            return
        sys.exit(f'FAIL: {what}: stopped with {e!r}, want {text!r}')
    sys.exit(f'FAIL: {what}: did not stop')


def quiet(fn):
    buf = io.StringIO()
    with contextlib.redirect_stdout(buf):
        r = fn()
    return r, buf.getvalue()


def main():
    with tempfile.TemporaryDirectory() as tmp:
        t = Path(tmp)
        ax, port = t / 'amigaxdev', t / 'port'
        repo(ax)
        canon = ax / 'share/x86-translator/translator'
        canon.mkdir(parents=True)
        (canon / '__init__.py').write_text('')
        (canon / 'core.py').write_text('def body():\n    return "code v1\\n"\n')
        (canon / 'harness').mkdir()
        (canon / 'harness/h.py').write_text('X = 1\n')
        (canon / 'harness/h.py').chmod(0o755)      # a tool: it stays executable in the port
        commit(ax, 'tree v1')
        repo(port)
        (port / 'gen.py').write_text(GEN)
        (port / '.gitignore').write_text('ref/\nruns/\nbuild/\n')
        (port / 'translator').mkdir()
        (port / 'translator/old.py').write_text('stale\n')
        (port / 'ref').mkdir()
        (port / 'ref/input.txt').write_text('game bytes\n')
        (port / 'runs/r1').mkdir(parents=True)
        commit(port, 'port')

        # sync refuses a DEST it did not vendor, unless told to replace it; then sync, verify
        expect_fail('sync over an unvendored directory', lambda: V.sync(TREE, port, str(ax), None), 'NOT VENDORED')
        if not (port / 'translator/old.py').is_file():
            sys.exit('FAIL: a refused sync changed the directory')
        quiet(lambda: V.sync(TREE, port, str(ax), None, replace=True))
        if (port / 'translator/old.py').exists() or not (port / 'translator/harness/h.py').is_file():
            sys.exit('FAIL: sync did not replace the copy')
        if not os.access(port / 'translator/harness/h.py', os.X_OK):
            sys.exit('FAIL: sync dropped an executable file\'s mode')
        commit(port, 'sync')
        r, out = quiet(lambda: V.verify(TREE, port))
        if r or '3 files' not in out:
            sys.exit(f'FAIL: verify after sync: {out}')
        pin = V.read_vendor(port / 'translator/VENDOR')[1]
        if pin != V.git(ax, 'rev-parse', 'HEAD').strip():
            sys.exit(f'FAIL: VENDOR commit {pin}')

        # verify's refusals: each plant is restored afterwards
        core = port / 'translator/core.py'
        good = core.read_text()
        plants = [
            ('a local edit', lambda: core.write_text(good + '# local\n'), lambda: core.write_text(good), 'local edit'),
            ('an added file', lambda: (port / 'translator/extra.py').write_text(''),
             lambda: (port / 'translator/extra.py').unlink(), 'not in the tree'),
            ('a lost file', lambda: core.unlink(), lambda: core.write_text(good), 'missing'),
        ]
        vendor = port / 'translator/VENDOR'
        vtext = vendor.read_text()
        plants.append(('a forged VENDOR digest', lambda: vendor.write_text(vtext.replace(vtext.split()[2], '0' * 64, 1)),
                       lambda: vendor.write_text(vtext), 'digest'))
        for what, plant, restore, text in plants:
            plant()
            expect_fail(what, lambda: V.verify(TREE, port), text)
            restore()
        quiet(lambda: V.verify(TREE, port))

        # sync's refusals
        vendor.write_text(vtext.replace(f'amigaxdev {TREE.name} ', 'amigaxdev other-tree ', 1))
        expect_fail('sync over another tree\'s VENDOR', lambda: V.sync(TREE, port, str(ax), None, replace=True), 'ANOTHER TREE')
        vendor.write_text(vtext)
        (port / 'dirty').write_text('')
        expect_fail('sync into a dirty port', lambda: V.sync(TREE, port, str(ax), None), 'DIRTY PORT TREE')
        (port / 'dirty').unlink()
        (canon / 'core.py').write_text('def body():\n    return "code v2\\n"\n')
        expect_fail('sync from a dirty canonical tree', lambda: V.sync(TREE, port, str(ax), None), 'DIRTY CANONICAL')
        commit(ax, 'tree v2')

        # diff: the changed file and the commits since the pin
        _, out = quiet(lambda: V.diff(TREE, port, str(ax)))
        if 'differs         core.py' not in out or '1 AmigaXDev commits since the pin' not in out:
            sys.exit(f'FAIL: diff: {out}')

        # baseline and fleet, at another path than the baseline's export
        recipe = dict(link=['ref'], freeze=['runs'], run=['python3 gen.py'], gen='build/gen',
                      exe=[], obj=['build/*.o'])
        quiet(lambda: V.baseline(port, t / 'base/port', recipe))
        meta = json.loads((t / 'base/port/baseline.json').read_text())
        if list(meta['record']['gen']) != ['build/gen/prog.s'] or 'g1_body' not in meta['record']['gen']['build/gen/prog.s']:
            sys.exit(f'FAIL: baseline record {meta["record"]}')
        if os.access(t / 'base/port/frozen/runs', os.W_OK):
            sys.exit('FAIL: the frozen input is writable')
        (port / 'runs/r2').mkdir()            # the session adds a run: the frozen clone holds
        v1 = t / 'v1'
        sh(ax, 'git', 'archive', '-o', str(t / 'v1.tar'), 'HEAD~1', 'share/x86-translator/translator')
        v1.mkdir()
        sh(v1, 'tar', '-xf', str(t / 'v1.tar'))
        r, out = quiet(lambda: V.fleet(TREE, v1 / 'share/x86-translator/translator', [t / 'base/port'], {}, False))
        if r or 'same  port' not in out:
            sys.exit(f'FAIL: fleet with the pinned tree: {out}')
        r, out = quiet(lambda: V.fleet(TREE, canon, [t / 'base/port'], {}, True))
        if not r or 'differs build/gen/prog.s' not in out or 'differs build/prog.o' not in out:
            sys.exit(f'FAIL: fleet with a changed tree: {out}')
        # an ELF object (the Amiga cross compiler: the host's cc writes Mach-O): a debug-only
        # change is apart, a code change counts
        CC = shutil.which('m68k-amiga-elf-gcc')
        if not CC:
            sys.exit('FAIL: m68k-amiga-elf-gcc not on PATH (source ~/.local/share/amiga/env.sh)')
        src = t / 'f.c'
        src.write_text('int f(int x) { return x * 3; }\n')
        sh(t, CC, '-g', '-O1', '-c', '-o', 'f1.o', 'f.c')
        src.write_text('\n\nint f(int x) { return x * 3; }\n')
        sh(t, CC, '-g', '-O1', '-c', '-o', 'f2.o', 'f.c')
        src.write_text('int f(int x) { return x * 5; }\n')
        sh(t, CC, '-g', '-O1', '-c', '-o', 'f3.o', 'f.c')
        c1, c2, c3 = (V.elf_code((t / f).read_bytes()) for f in ('f1.o', 'f2.o', 'f3.o'))
        raw_same = (t / 'f1.o').read_bytes() == (t / 'f2.o').read_bytes()
        if c1 is None or c1 != c2 or c1 == c3 or raw_same:
            sys.exit(f'FAIL: elf_code: debug-only {c1 == c2}, code change seen {c1 != c3}, raw same {raw_same}')
        # the port tree was never written
        if V.git(port, 'status', '--porcelain').strip() != '':
            sys.exit('FAIL: the port tree changed')

        # dosrt lint: a project's vendored runtime and its port; a planted option mismatch fails
        proj = t / 'dosproj'
        shutil.copytree(ROOT / 'share/dos-runtime', proj / 'src/runtime')
        shutil.copytree(ROOT / 'share/dos-runtime/example-port', proj / 'src/port')
        cfg = proj / 'src/port/port_config.h'
        cfg.write_text(cfg.read_text().replace('"EX"', '"QZ"').replace('"PROGRAM.EXE"', '"QZGAME.EXE"')
                       .replace('"GAMEDIR"', '"QZDIR"'))
        r, out = quiet(lambda: dosrtlint.project_main([str(proj)]))
        if r != 0 or ' 0 violations' not in out:
            sys.exit(f'FAIL: dosrt lint on a clean project: {r} {out}')
        with open(proj / 'src/port/port_entry.i', 'a') as f:
            f.write('RT_EMS macro\n')
        r, out = quiet(lambda: dosrtlint.project_main([str(proj)]))
        if r != 1 or 'RT_EMS is 0' not in out:
            sys.exit(f'FAIL: dosrt lint missed a planted option mismatch: {r} {out}')
        r, _ = quiet(lambda: dosrtlint.project_main([str(t / 'nowhere')]))
        if r != 2:
            sys.exit(f'FAIL: dosrt lint on a missing project: {r}')
    print('VENDOR PASS: sync, verify (4 plants refused), dirty trees, an unvendored DEST and another tree refused, diff with commits, '
          'baseline with frozen inputs, fleet same at another path and a changed tree caught, '
          'ELF debug-only changes told apart from code changes, dosrt lint on a project (a planted '
          'option mismatch exits 1)')


if __name__ == '__main__':
    main()
