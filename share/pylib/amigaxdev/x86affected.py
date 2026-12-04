#!/usr/bin/env python3
"""Which generated code changed, per guest instruction, and which reference traces ran it.

    python3 -m amigaxdev.x86tr affected OLD NEW [--trace NAME=DIR]... [--list]

OLD and NEW are generated directories (build/gen). In a module file (a G1 file whose header
names `; module NAME`), every line belongs to the guest instruction of the last label above it:
`PREFIX_OFFSET:` and its out-of-line stubs `PREFIX_OFFSET_tag:` (OFFSET hex). An instruction
changed if its lines changed. A trace (a DOSBox-X trace directory with executed-MODULE.bin) is
affected if it executed a changed instruction. A change anywhere else (support code, equates,
the program file, side tables) is a contract change and affects every trace.

Exit status 0 always; the report is the result. One line per trace: `affected NAME (N changed
instructions executed)` or `clear NAME`.
"""
from __future__ import annotations

import hashlib
import re
import sys
from collections import defaultdict
from pathlib import Path

LABEL = re.compile(rb'^([A-Za-z][A-Za-z0-9]*)_([0-9A-F]{4,6})(?:_[A-Za-z0-9_]+)?:')
MODULE = re.compile(rb'^; module (\S+)$', re.M)


def index(path: Path) -> tuple[str | None, dict[int | None, str]]:
    """(module name, guest offset -> digest of its lines); None for lines before any label."""
    data = path.read_bytes()
    lines = data.split(b'\n')
    m = MODULE.search(b'\n'.join(lines[:4]))
    if not m:
        return None, {}
    body = lines[4:] if len(lines) > 4 and lines[3].startswith(b'; body ') else lines
    blocks: dict[int | None, list[bytes]] = defaultdict(list)
    owner = None
    for line in body:
        lm = LABEL.match(line)
        if lm:
            owner = int(lm.group(2), 16)
        blocks[owner].append(line)
    return m.group(1).decode(), {k: hashlib.sha1(b'\n'.join(v)).hexdigest() for k, v in blocks.items()}


def changes(old: Path, new: Path) -> tuple[dict[str, set], list[str]]:
    """(module -> changed offsets, contract-wide changes)."""
    per_module: dict[str, set] = defaultdict(set)
    contract = []
    names = sorted({p.relative_to(old).as_posix() for p in old.rglob('*') if p.is_file()} |
                   {p.relative_to(new).as_posix() for p in new.rglob('*') if p.is_file()})
    for rel in names:
        a, b = old / rel, new / rel
        if not a.is_file() or not b.is_file():
            contract.append(f'{rel} {"added" if b.is_file() else "removed"}')
            continue
        if a.suffix == '.ir':
            continue                      # listings: their .s is compared
        ma, ia = index(a)
        mb, ib = index(b)
        if ma and ma == mb:
            changed = {k for k in set(ia) | set(ib) if ia.get(k) != ib.get(k)}
            if None in changed:
                contract.append(f'{rel}: lines before its first label')
                changed.discard(None)
            per_module[ma] |= changed
        elif strip(a) != strip(b):
            contract.append(rel)
    return per_module, contract


def strip(p: Path) -> bytes:
    """A file's body: a G1 file without its header (its inputs line names the generator)."""
    data = p.read_bytes()
    lines = data.split(b'\n', 4)
    return lines[4] if len(lines) == 5 and lines[3].startswith(b'; body ') else data


def executed(trace: Path, module: str) -> bytes:
    for p in (trace / f'executed-{module}.bin', trace / 'trace' / f'executed-{module}.bin'):
        if p.is_file():
            return p.read_bytes()
    return b''


def main(argv: list[str]) -> int:
    import argparse
    ap = argparse.ArgumentParser(prog='python3 -m amigaxdev.x86tr affected', description=__doc__.split('\n')[0])
    ap.add_argument('old', type=Path)
    ap.add_argument('new', type=Path)
    ap.add_argument('--trace', action='append', default=[], help='NAME=DIR')
    ap.add_argument('--list', action='store_true', help='print every changed offset')
    a = ap.parse_args(argv)
    per_module, contract = changes(a.old, a.new)
    total = sum(len(v) for v in per_module.values())
    print(f'{total} changed instructions in {sum(1 for v in per_module.values() if v)} modules; '
          f'{len(contract)} contract-wide changes')
    for c in contract:
        print(f'  contract: {c}')
    for mod, offs in sorted(per_module.items()):
        if offs:
            print(f'  {mod}: {len(offs)}' + (': ' + ' '.join(f'{o:05X}' for o in sorted(offs)) if a.list else ''))
    for spec in a.trace:
        name, _, d = spec.partition('=')
        if contract:
            print(f'affected {name} (contract-wide change)')
            continue
        hits = 0
        for mod, offs in per_module.items():
            bits = executed(Path(d), mod)
            hits += sum(1 for o in offs if o < len(bits) and bits[o])
        print(f'affected {name} ({hits} changed instructions executed)' if hits else f'clear {name}')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
