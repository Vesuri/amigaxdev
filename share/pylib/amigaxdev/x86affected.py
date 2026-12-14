#!/usr/bin/env python3
"""Which generated code changed, per guest instruction, and which checks must run again.

    python3 -m amigaxdev.x86tr affected OLD NEW [--trace NAME=DIR]... [--list] [--ignore FILE]...
        compare two generated directories (build/gen)
    python3 -m amigaxdev.x86tr affected record NAME [--gen DIR]... [--rest PATH]...
        after check NAME passes: keep the generated code it passed on and the digests of its
        other inputs (the runtime, the harness, the Makefile, its reference trace, ...)
    python3 -m amigaxdev.x86tr affected plan NAME[=TRACE]... [--gen DIR]... [--make PREFIX]
            [--blocks FILE] [--block-trace DIR]... [--ignore FILE]...
        for each check: `run NAME (why)` or `clear NAME`; with --make, the goals PREFIX+NAME of
        the checks to run; with --blocks, the changed instructions any --block-trace (or any
        check's TRACE) executed, one `MODULE+OFFSET` a line, for a block differential

In a module file (a G1 file whose header names `; module NAME`), every line belongs to the guest
instruction of the last label above it: `PREFIX_OFFSET:` and its out-of-line stubs
`PREFIX_OFFSET_tag:` (OFFSET hex). Lines under other labels (`R_rm0:`) belong to the label
before them. The generator's code-section starts (`\tsection\t.text...,code`, placed by line
count, and the module's closing one) and blank lines belong to no instruction: a label added
at the end, or a section split that moves, leaves the instructions around it unchanged (a
branch across a moved split changes its own text). An instruction changed if its lines changed. A trace (a DOSBox-X trace directory
with executed-MODULE.bin) is affected if it executed a changed instruction. A change anywhere
else in the generated directory (support code, equates, the program file, side tables) is a
contract change and affects every check. --ignore FILE (a path relative to the generated
directory, as a contract change prints it) leaves out a side table none of the port's checks
read, such as a report the generator writes for a host lockstep the port does not run; a check
that reads it must not be planned with it ignored.

A check that runs more than one generated image of the same modules (the build's and a
diagnostic one) names each directory with its own --gen, and the image is a build product
the check only reads: the directories are compared one by one, in the order given, an
instruction changed in any of them is changed, and a check recorded with another number
of directories runs. A check that
runs the generator itself has the translator and the annotations as inputs (--rest), not
generated code. A check is compared against the code it last passed on, so checks can stand at different
records after a partial run. A check with no record runs. Records go to RESULTS/affected/
(RESULTS as for amigaxdev.ledger: $AMIGA_LEDGER_DIR or tmp/results), as gzipped JSON.
"""
from __future__ import annotations

import gzip
import hashlib
import json
import os
import re
import sys
from collections import defaultdict
from pathlib import Path

LABEL = re.compile(rb'^([A-Za-z][A-Za-z0-9]*)_([0-9A-F]{4,6})(?:_[A-Za-z0-9_]+)?:')
MODULE = re.compile(rb'^; module (\S+)$', re.M)
SECTION = re.compile(rb'^\tsection\t\.text[A-Za-z0-9_.]*,code$')


def index(path: Path) -> tuple[str | None, dict]:
    """(module name, guest offset -> digest of its lines); key -1 for lines before any label."""
    lines = path.read_bytes().split(b'\n')
    m = MODULE.search(b'\n'.join(lines[:4]))
    if not m:
        return None, {}
    body = lines[4:] if len(lines) > 4 and lines[3].startswith(b'; body ') else lines
    blocks: dict[int, list[bytes]] = defaultdict(list)
    owner = -1
    for line in body:
        if not line.strip() or SECTION.match(line):
            continue
        lm = LABEL.match(line)
        if lm:
            owner = int(lm.group(2), 16)
        blocks[owner].append(line)
    return m.group(1).decode(), {k: hashlib.sha1(b'\n'.join(v)).hexdigest() for k, v in blocks.items()}


def strip(p: Path) -> bytes:
    """A file's body: a G1 file without its header (its inputs line names the generator)."""
    data = p.read_bytes()
    lines = data.split(b'\n', 4)
    return lines[4] if len(lines) == 5 and lines[3].startswith(b'; body ') else data


def snapshot(gen: Path) -> dict:
    """{'modules': {module: {offset: digest}}, 'other': {file: digest of its body}}."""
    mods: dict[str, dict] = {}
    other = {}
    for p in sorted(gen.rglob('*')):
        if not p.is_file() or p.suffix == '.ir':          # listings: their .s is compared
            continue
        name, idx = index(p)
        rel = p.relative_to(gen).as_posix()
        if name:
            mods.setdefault(name, {}).update({str(k): v for k, v in idx.items()})
            other[rel] = 'module'
        else:
            other[rel] = hashlib.sha1(strip(p)).hexdigest()
    return {'modules': mods, 'other': other}


def compare(old: dict, new: dict, ignore=()) -> tuple[dict[str, set], list[str]]:
    """(module -> changed offsets, contract-wide changes); files in ignore are left out."""
    per_module: dict[str, set] = defaultdict(set)
    contract = []
    for rel in sorted((set(old['other']) | set(new['other'])) - set(ignore)):
        a, b = old['other'].get(rel), new['other'].get(rel)
        if a is None or b is None:
            contract.append(f'{rel} {"added" if a is None else "removed"}')
        elif a != b:
            contract.append(rel)
    for mod in sorted(set(old['modules']) | set(new['modules'])):
        a, b = old['modules'].get(mod, {}), new['modules'].get(mod, {})
        changed = {int(k) for k in set(a) | set(b) if a.get(k) != b.get(k)}
        if -1 in changed:
            contract.append(f'{mod}: lines before its first label')
            changed.discard(-1)
        per_module[mod] |= changed
    return per_module, contract


def changes(old: Path, new: Path, ignore=()) -> tuple[dict[str, set], list[str]]:
    return compare(snapshot(old), snapshot(new), ignore)


def executed(trace: Path, module: str) -> bytes:
    for p in (trace / f'executed-{module}.bin', trace / 'trace' / f'executed-{module}.bin'):
        if p.is_file():
            return p.read_bytes()
    return b''


def hits(per_module: dict[str, set], trace: Path) -> set[tuple[str, int]]:
    out = set()
    for mod, offs in per_module.items():
        bits = executed(trace, mod)
        out |= {(mod, o) for o in offs if o < len(bits) and bits[o]}
    return out


# -- records of the code each check passed on ----------------------------------------------------

def records() -> Path:
    base = Path(os.environ['AMIGA_LEDGER_DIR']) if os.environ.get('AMIGA_LEDGER_DIR') else Path('tmp/results')
    return base / 'affected'


def rest_digests(paths: list[str]) -> dict[str, str]:
    """Each path's digest (a directory: every file's name and content), by the ledger's cache."""
    from . import ledger
    out = {}
    for spec in paths:
        p = Path(spec)
        if not p.exists():
            out[spec] = 'missing'
            continue
        h = hashlib.sha256()
        for f in ledger.tree(p):
            h.update(f'{f}\0'.encode() + ledger.file_digest(f).encode())
        out[spec] = h.hexdigest()
    ledger.save_cache()
    return out


def snapshots(rec: dict) -> list:
    """A record's [(generated directory, snapshot)], in --gen order (a record of one
    directory: 'gen', 'snapshot')."""
    return rec['gens'] if 'gens' in rec else [(rec['gen'], rec['snapshot'])]


def compare_all(old: list, new: list, ignore=()) -> tuple[dict[str, set], list[str]]:
    """compare() of each directory with the one in its place: changes united, contract
    changes by directory."""
    per_module: dict[str, set] = defaultdict(set)
    contract = [f'{len(old)} generated directories recorded, {len(new)} given'] if len(old) != len(new) else []
    for (_, a), (d, b) in zip(old, new):
        pm, c = compare(a, b, ignore)
        for m, o in pm.items():
            per_module[m] |= o
        contract += [f'{d}: {x}' for x in c] if len(new) > 1 else c
    return per_module, contract


def gen_dirs(gens) -> list[Path]:
    """gens as a list: one directory (a str or Path, the form before several images) or a
    sequence of them."""
    return [Path(gens)] if isinstance(gens, (str, os.PathLike)) else [Path(g) for g in gens]


def record(name: str, gens, rest: list[str]) -> int:
    gens = gen_dirs(gens)
    d = records()
    d.mkdir(parents=True, exist_ok=True)
    rec = {'gens': [(str(g), snapshot(g)) for g in gens], 'rest': rest_digests(rest)}
    tmp = d / f'{name}.json.gz.tmp'
    with gzip.open(tmp, 'wt') as f:
        json.dump(rec, f)
    tmp.replace(d / f'{name}.json.gz')
    n = sum(len(v) for _, s in rec['gens'] for v in s['modules'].values())
    print(f'recorded {name}: {n} instructions in {len(gens)} generated directories, '
          f'{len(rest)} other inputs')
    return 0


def plan(names: list[str], gens, make: str | None, blocks: Path | None,
         block_traces: list[Path], ignore=()) -> int:
    gens = gen_dirs(gens)
    now = [(str(g), snapshot(g)) for g in gens]
    goals, block_set, traces = [], set(), list(block_traces)
    any_changed: dict[str, set] = defaultdict(set)
    for spec in names:
        name, _, trace = spec.partition('=')
        if trace:
            traces.append(Path(trace))
        p = records() / f'{name}.json.gz'
        if not p.is_file():
            print(f'run   {name} (no record)')
            goals.append(name)
            continue
        with gzip.open(p, 'rt') as f:
            rec = json.load(f)
        per_module, contract = compare_all(snapshots(rec), now, ignore)
        for m, o in per_module.items():
            any_changed[m] |= o
        rest_now = rest_digests(list(rec['rest']))
        rest = [k for k, v in rec['rest'].items() if rest_now.get(k) != v]
        if contract:
            why = f'contract: {", ".join(contract[:3])}'
        elif rest:
            why = f'inputs: {", ".join(rest[:3])}'
        elif trace:
            n = len(hits(per_module, Path(trace)))
            why = f'{n} changed instructions executed' if n else None
        else:
            n = sum(len(v) for v in per_module.values())
            why = f'{n} changed instructions (no trace given)' if n else None
        if why:
            print(f'run   {name} ({why})')
            goals.append(name)
        else:
            print(f'clear {name}')
    if blocks is not None:
        for t in traces:
            block_set |= hits(any_changed, t)
        blocks.write_text(''.join(f'{m}+{o:05X}\n' for m, o in sorted(block_set)))
        unexecuted = sum(len(v) for v in any_changed.values()) - len(block_set)
        print(f'blocks: {len(block_set)} changed instructions executed by a trace ({blocks}); '
              f'{max(unexecuted, 0)} changed but executed by none')
    if make is not None:
        print(' '.join(make + g for g in goals))
    return 0


def main(argv: list[str]) -> int:
    import argparse
    if argv[:1] == ['record']:
        ap = argparse.ArgumentParser(prog='python3 -m amigaxdev.x86tr affected record')
        ap.add_argument('name')
        ap.add_argument('--gen', type=Path, action='append')
        ap.add_argument('--rest', action='append', default=[])
        a = ap.parse_args(argv[1:])
        return record(a.name, a.gen or [Path('build/gen')], a.rest)
    if argv[:1] == ['plan']:
        ap = argparse.ArgumentParser(prog='python3 -m amigaxdev.x86tr affected plan')
        ap.add_argument('names', nargs='+')
        ap.add_argument('--gen', type=Path, action='append')
        ap.add_argument('--make')
        ap.add_argument('--blocks', type=Path)
        ap.add_argument('--block-trace', type=Path, action='append', default=[])
        ap.add_argument('--ignore', action='append', default=[])
        a = ap.parse_args(argv[1:])
        return plan(a.names, a.gen or [Path('build/gen')], a.make, a.blocks, a.block_trace, a.ignore)
    ap = argparse.ArgumentParser(prog='python3 -m amigaxdev.x86tr affected', description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('old', type=Path)
    ap.add_argument('new', type=Path)
    ap.add_argument('--trace', action='append', default=[], help='NAME=DIR')
    ap.add_argument('--list', action='store_true', help='print every changed offset')
    ap.add_argument('--ignore', action='append', default=[], help='a side table no check reads')
    a = ap.parse_args(argv)
    per_module, contract = changes(a.old, a.new, a.ignore)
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
        n = len(hits(per_module, Path(d)))
        print(f'affected {name} ({n} changed instructions executed)' if n else f'clear {name}')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
