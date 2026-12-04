#!/usr/bin/env python3
"""amigaxdev.x86affected on synthetic generated trees and executed bitmaps.

    python3 scripts/test_x86_affected.py
"""
import contextlib
import io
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
"""


def tree(root, stub='', support='\trts\n', inputs='a'):
    g = root / 'build/gen'
    g.mkdir(parents=True)
    (g / 'T.EXE.s').write_text(MOD.format(stub=stub, inputs=inputs))
    (g / 'T.EXE.ir').write_text(f'listing {stub}\n')
    (g / 'support.s').write_text(support)
    return g


def run(old, new, traces):
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        A.main([str(old), str(new)] + [arg for n, d in traces for arg in ('--trace', f'{n}={d}')])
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
             ['0 changed instructions', 'clear hot', 'clear cold']),
            ('a stub of instruction 1 changed', dict(stub=' ; changed'),
             ['1 changed instructions', 'affected hot (1 changed', 'clear cold']),
            ('the support code changed', dict(support='\tnop\n\trts\n'),
             ['contract: support.s', 'affected hot (contract', 'affected cold (contract']),
        ]
        for i, (what, kw, want) in enumerate(cases):
            new = tree(t / f'n{i}', **kw)
            out = run(base, new, traces)
            missing = [w for w in want if w not in out]
            if missing:
                sys.exit(f'FAIL: {what}: missing {missing} in\n{out}')
    print(f'AFFECTED PASS: {len(cases)} cases: header-only change clear, a stub attributed to its '
          'instruction and selected by the executed bitmap, a support change contract-wide')


if __name__ == '__main__':
    main()
