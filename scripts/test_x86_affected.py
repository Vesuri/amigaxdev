#!/usr/bin/env python3
"""amigaxdev.x86affected on synthetic generated trees and executed bitmaps.

    python3 scripts/test_x86_affected.py
"""
import contextlib
import io
import os
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'share/pylib'))
from amigaxdev import x86affected as A  # noqa: E402

MOD = """; gen 1
; module T.EXE
; inputs {inputs}
; body 0
R_00000:\t; 0000:0000 push bp
\tmove.w d4,d5
R_00001:\t; 0000:0001 mov bp, sp
\tmove.w d5,d4
R_00003:\t; 0000:0003 ret
\trts
R_00001_np:
\tjsr rt_poll{stub}
\tbra R_00003
{end}\tsection\t.text,code
"""


def tree(root, stub='', support='\trts\n', inputs='a', end=''):
    g = root / 'build/gen'
    g.mkdir(parents=True)
    (g / 'T.EXE.s').write_text(MOD.format(stub=stub, inputs=inputs, end=end))
    (g / 'T.EXE.ir').write_text(f'listing {stub}\n')
    (g / 'support.s').write_text(support)
    return g


def run(old, new, traces):
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        A.main([str(old), str(new)] + [arg for n, d in traces for arg in ('--trace', f'{n}={d}')])
    return out.getvalue()


def quiet(fn):
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        fn()
    return out.getvalue()


def main():
    with tempfile.TemporaryDirectory() as tmp:
        t = Path(tmp)
        hot, cold = t / 'hot', t / 'cold'
        hot.mkdir()
        cold.mkdir()
        (hot / 'executed-T.EXE.bin').write_bytes(bytes([1, 1, 0, 1]))   # ran 0, 1, 3
        (cold / 'executed-T.EXE.bin').write_bytes(bytes([1, 0, 0, 1]))  # ran 0, 3 only
        traces = [('hot', hot), ('cold', cold)]
        base = tree(t / 'a')
        cases = [
            ('an identical tree with another inputs line', dict(inputs='b'),
             ['0 changed instructions', 'clear hot', 'clear cold'], set()),
            ('a stub of instruction 1 changed', dict(stub=' ; changed'),
             ['1 changed instructions', 'affected hot (1 changed', 'clear cold'], {1}),
            ('a label added at the end, before the closing section', dict(end='R_00004:\t; 0000:0004 ret\n\trts\n'),
             ['1 changed instructions', 'clear hot', 'clear cold'], {4}),
            ('a section split before the closing one', dict(end='\tsection\t.text.T1,code\n'),
             ['0 changed instructions', 'clear hot', 'clear cold'], set()),
            ('the support code changed', dict(support='\tnop\n\trts\n'),
             ['contract: support.s', 'affected hot (contract', 'affected cold (contract'], None),
        ]
        for i, (what, kw, want, offsets) in enumerate(cases):
            new = tree(t / f'n{i}', **kw)
            out = run(base, new, traces)
            missing = [w for w in want if w not in out]
            if missing:
                sys.exit(f'FAIL: {what}: missing {missing} in\n{out}')
            got = A.changes(base, new)[0].get('T.EXE', set())
            if offsets is not None and got != offsets:
                sys.exit(f'FAIL: {what}: changed offsets {sorted(got)}, expected {sorted(offsets)}')
        # a side table added (as a newer generator writes one): every check, unless ignored
        side = tree(t / 'side')
        (side / 'report.csv').write_text('a,b\n')
        out = quiet(lambda: A.main([str(base), str(side), '--trace', f'hot={hot}']))
        if 'contract: report.csv added' not in out or 'affected hot (contract' not in out:
            sys.exit(f'FAIL: a side table added is not a contract change:\n{out}')
        out = quiet(lambda: A.main([str(base), str(side), '--trace', f'hot={hot}', '--ignore', 'report.csv']))
        if '0 contract-wide changes' not in out or 'clear hot' not in out:
            sys.exit(f'FAIL: --ignore report.csv still affects:\n{out}')
        # record and plan: each check against the code it passed on, and its other inputs
        os.environ['AMIGA_LEDGER_DIR'] = str(t / 'results')
        rest = t / 'harness.py'
        rest.write_text('v1\n')
        for name in ('hot', 'cold'):
            quiet(lambda: A.main(['record', name, '--gen', str(base), '--rest', str(rest)]))
        stub = tree(t / 'p1', stub=' ; changed')
        out = quiet(lambda: A.main(['plan', f'hot={hot}', f'cold={cold}', 'never', '--gen', str(stub),
                                    '--make', 't-host-', '--blocks', str(t / 'blocks.txt')]))
        want = ['run   hot (1 changed instructions executed)', 'clear cold', 'run   never (no record)',
                't-host-hot t-host-never']
        if [w for w in want if w not in out] or (t / 'blocks.txt').read_text() != 'T.EXE+00001\n':
            sys.exit(f'FAIL: plan after a stub change:\n{out}\nblocks {(t / "blocks.txt").read_text()!r}')
        out = quiet(lambda: A.main(['plan', f'cold={cold}', '--gen', str(side), '--ignore', 'report.csv']))
        if 'clear cold' not in out:
            sys.exit(f'FAIL: plan with an ignored side table added:\n{out}')
        out = quiet(lambda: A.main(['plan', f'cold={cold}', '--gen', str(side)]))
        if 'run   cold (contract: report.csv added' not in out:
            sys.exit(f'FAIL: plan with a side table added:\n{out}')
        rest.write_text('v2\n')
        out = quiet(lambda: A.main(['plan', f'cold={cold}', '--gen', str(base)]))
        if f'run   cold (inputs: {rest}' not in out:
            sys.exit(f'FAIL: plan after another input changed:\n{out}')
        # two images of the same modules (the build's and a diagnostic one): a change in
        # either is a change, a directory dropped from the plan runs the check
        diag = tree(t / 'd')
        quiet(lambda: A.main(['record', 'two', '--gen', str(base), '--gen', str(diag)]))
        diag2 = tree(t / 'd2', stub=' ; changed')
        diag.parent.parent.rename(t / 'd-old')
        diag2.parent.parent.rename(t / 'd')
        out = quiet(lambda: A.main(['plan', f'two={hot}', '--gen', str(base), '--gen', str(diag)]))
        if 'run   two (1 changed instructions executed)' not in out:
            sys.exit(f'FAIL: plan after a change in the second image only:\n{out}')
        out = quiet(lambda: A.main(['plan', f'two={hot}', '--gen', str(base)]))
        if 'run   two (contract: 2 generated directories recorded, 1 given' not in out:
            sys.exit(f'FAIL: plan without a recorded image:\n{out}')
        import gzip, json    # a record in the one-directory form ('gen', 'snapshot')
        with gzip.open(A.records() / 'old.json.gz', 'wt') as f:
            json.dump({'gen': str(base), 'snapshot': A.snapshot(base), 'rest': {}}, f)
        out = quiet(lambda: A.main(['plan', f'old={hot}', '--gen', str(stub)]))
        if 'run   old (1 changed instructions executed)' not in out:
            sys.exit(f'FAIL: a record in the one-directory form:\n{out}')
        # a caller of record and plan passing one directory, as before several images
        quiet(lambda: A.record('single', base, []))
        out = quiet(lambda: A.plan([f'single={hot}'], stub, None, None, []))
        if 'run   single (1 changed instructions executed)' not in out:
            sys.exit(f'FAIL: record and plan given one directory:\n{out}')
    print(f'AFFECTED PASS: {len(cases)} comparisons (header-only change clear, a stub attributed to its '
          'instruction and selected by the executed bitmap, a label added at the end and a section split '
          'leaving the code around them clear, a support change contract-wide); '
          'plan from per-check records: executed changes, unexecuted ones clear, a missing record, '
          'a changed other input, make goals and the block list; two generated images, a change in '
          'the second only selected, a recorded image missing from the plan run, a one-directory record, '
          'record and plan called with one directory')


if __name__ == '__main__':
    main()
