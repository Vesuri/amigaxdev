#!/usr/bin/env python3
"""A port's vendored, unedited copy of a canonical AmigaXDev tree, and checks across ports.

A port holds the tree byte-identical at DEST, with DEST/VENDOR recording the tree's digest, the
AmigaXDev commit it came from (or -) and each file's sha256. The front ends name the trees:
`amigaxdev.x86tr` (the x86 translator, at translator/) and `amigaxdev.dosrt` (the DOS runtime,
at src/runtime/).

    verify PROJECT                  the copy matches VENDOR: no local edit, no file added or lost
    diff PROJECT [--from SRC]       files that differ from the canonical tree; with SRC an
                                    AmigaXDev checkout, its commits since the pin
    sync PROJECT [--from SRC] [--commit C] [--replace]
                                    replace the copy and VENDOR; refuses a dirty port tree, and
                                    never touches anything outside DEST. DEST must be absent or
                                    empty, or hold this tree's VENDOR: a DEST with files and no
                                    VENDOR (the port's own code there, or a hand copy) is refused
                                    unless --replace says to replace it, and a VENDOR naming
                                    another tree always is
    baseline PROJECT DIR [recipe]   export the port's HEAD to DIR/tree, run the recipe there,
                                    record DIR/baseline.json
    fleet TREE DIR... [--overlay N=OVERLAY]...
                                    for each baseline DIR: export the same commit again, put TREE
                                    at DEST (and OVERLAY's files over the export), run the same
                                    recipe, report what differs from the baseline

The canonical tree (SRC) is an AmigaXDev checkout, the tree directory itself, or by default the
installed copy under $AMIGA_SHARE.

A recipe (baseline options, kept in baseline.json for fleet):
    --link PATH      an ignored input the commands read, linked from the port (fixed inputs)
    --freeze PATH    an ignored input the port's session keeps adding to: an APFS clone (cp -c,
                     shared blocks), made read-only, linked, so every build reads the same inputs
    --run CMD        a command run in the export at nice 10 (repeatable, in order)
    --gen DIR        generated files to record (default build/gen): a G1 file by its body digest
    --exe GLOB, --obj GLOB
                     executables and objects to record. Their bytes are hashed with the export's
                     path replaced (-g puts the build directory in debug info), and a hunk
                     executable also by its loaded hunks and with elf2hunk's uninitialised
                     symbol-name padding zeroed.
An export is `git archive` of the commit; the port's own tree is never written.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

SKIP_NAMES = {'__pycache__', '.DS_Store', 'VENDOR'}
PLACEHOLDER = b'@EXPORT@'


class Tree:
    """A canonical tree: its directory under share/ and where a port vendors it."""

    def __init__(self, name: str, share: str, dest: str, tool: str):
        self.name, self.share, self.dest, self.tool = name, share, dest, tool

    def fail(self, what: str, detail: str = '') -> SystemExit:
        return SystemExit(f'{self.tool.upper()} / {what}' + (f': {detail}' if detail else ''))


# -- files and digests ------------------------------------------------------------------------

def sha(b: bytes) -> str:
    return hashlib.sha256(b).hexdigest()


def files(root: Path) -> dict[str, str]:
    """relative path -> sha256 of every file of a tree (caches and VENDOR skipped)."""
    out = {}
    for p in sorted(root.rglob('*')):
        rel = p.relative_to(root)
        if p.is_file() and not SKIP_NAMES & set(rel.parts) and p.suffix != '.pyc':
            out[rel.as_posix()] = sha(p.read_bytes())
    return out


def tree_digest(listing: dict[str, str]) -> str:
    return sha(''.join(f'{h}  {p}\n' for p, h in sorted(listing.items())).encode())


def read_vendor(path: Path) -> tuple[str, str, dict[str, str]]:
    lines = path.read_text().splitlines()
    head = lines[0].split()
    if len(head) != 4 or head[0] != 'amigaxdev':
        raise ValueError(f'{path}: not a VENDOR file')
    listing = {}
    for line in lines[1:]:
        h, p = line.split('  ', 1)
        listing[p] = h
    return head[2], head[3], listing


def write_vendor(path: Path, tree: Tree, listing: dict[str, str], commit: str) -> None:
    path.write_text(f'amigaxdev {tree.name} {tree_digest(listing)} {commit}\n' +
                    ''.join(f'{h}  {p}\n' for p, h in sorted(listing.items())))


# -- the canonical source ---------------------------------------------------------------------

def git(cwd: Path, *args: str, check: bool = True) -> str:
    r = subprocess.run(['git', '-C', str(cwd), *args], capture_output=True, text=True)
    if check and r.returncode:
        raise SystemExit(f'git {" ".join(args)} in {cwd}: {r.stderr.strip()}')
    return r.stdout


def source(tree: Tree, src: str | None, commit: str | None, scratch: Path) -> tuple[Path, str, Path | None]:
    """(the canonical tree's directory, its commit or -, the checkout or None)."""
    if src is None:
        share = Path(os.environ.get('AMIGA_SHARE') or Path.home() / '.local/share/amiga')
        root = share / tree.share
        if commit:
            raise tree.fail('NO CHECKOUT', '--commit needs --from with an AmigaXDev checkout')
        if not root.is_dir():
            raise tree.fail('NOT INSTALLED', f'{root}; run make share in AmigaXDev')
        return root, '-', None
    s = Path(src).resolve()
    if (s / 'share' / tree.share).is_dir():
        if commit:
            out = scratch / 'canonical'
            out.mkdir()
            data = subprocess.run(['git', '-C', str(s), 'archive', commit, f'share/{tree.share}'],
                                  capture_output=True, check=True).stdout
            subprocess.run(['tar', '-x', '-C', str(out)], input=data, check=True)
            return out / 'share' / tree.share, git(s, 'rev-parse', commit).strip(), s
        if git(s, 'status', '--porcelain', '--', f'share/{tree.share}').strip():
            raise tree.fail('DIRTY CANONICAL TREE', f'{s}/share/{tree.share}: commit it first')
        return s / 'share' / tree.share, git(s, 'rev-parse', 'HEAD').strip(), s
    if s.is_dir():
        return s, '-', None
    raise tree.fail('NO TREE', str(s))


# -- verify, diff, sync -----------------------------------------------------------------------

def verify(tree: Tree, project: Path) -> int:
    dest = project / tree.dest
    vendor = dest / 'VENDOR'
    if not vendor.is_file():
        raise tree.fail('NOT VENDORED', f'{vendor} missing')
    digest, commit, want = read_vendor(vendor)
    have = files(dest)
    problems = [f'local edit: {p}' for p in sorted(want) if p in have and have[p] != want[p]]
    problems += [f'missing: {p}' for p in sorted(want) if p not in have]
    problems += [f'not in the tree: {p}' for p in sorted(have) if p not in want]
    if not problems and tree_digest(want) != digest:
        problems.append('VENDOR digest does not match its listing')
    if problems:
        raise tree.fail('COPY DIFFERS FROM VENDOR', f'{dest}\n  ' + '\n  '.join(problems))
    print(f'ok    {tree.dest} = {tree.name} {digest[:12]} (commit {commit[:12]}), {len(want)} files')
    return 0


def diff(tree: Tree, project: Path, src: str | None) -> int:
    with tempfile.TemporaryDirectory() as tmp:
        root, commit, checkout = source(tree, src, None, Path(tmp))
        canon, have = files(root), files(project / tree.dest)
        for p in sorted(set(canon) | set(have)):
            if p not in have:
                print(f'only canonical  {p}')
            elif p not in canon:
                print(f'only in port    {p}')
            elif canon[p] != have[p]:
                print(f'differs         {p}')
        pin = None
        if (project / tree.dest / 'VENDOR').is_file():
            pin = read_vendor(project / tree.dest / 'VENDOR')[1]
        if checkout and pin and pin != '-':
            log = git(checkout, 'log', '--oneline', f'{pin}..{commit}', '--', f'share/{tree.share}')
            print(f'{len(log.splitlines())} AmigaXDev commits since the pin {pin[:12]}:')
            sys.stdout.write(log)
    return 0


def sync(tree: Tree, project: Path, src: str | None, commit: str | None, replace: bool = False) -> int:
    dest = project / tree.dest
    vendor = dest / 'VENDOR'
    if vendor.is_file():
        try:
            name = vendor.read_text().split()[1]
        except IndexError:
            name = '?'
        if name != tree.name:
            raise tree.fail('ANOTHER TREE', f'{vendor} names {name!r}, not {tree.name!r}')
    elif dest.is_dir() and files(dest) and not replace:
        raise tree.fail('NOT VENDORED', f'{dest} holds files and no VENDOR: the port\'s own code, '
                        f'or a copy made by hand. Vendor this tree elsewhere, or replace that '
                        f'directory with --replace (its files are deleted)')
    if git(project, 'status', '--porcelain').strip():
        raise tree.fail('DIRTY PORT TREE', f'{project}: commit or stash first')
    with tempfile.TemporaryDirectory() as tmp:
        root, sha_commit, _ = source(tree, src, commit, Path(tmp))
        listing = files(root)
        if not listing:
            raise tree.fail('EMPTY TREE', str(root))
        old = set(files(dest)) if dest.is_dir() else set()
        for p in sorted(old - set(listing)):
            (dest / p).unlink()
        for p in listing:
            (dest / p).parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(root / p, dest / p)
            shutil.copymode(root / p, dest / p)   # a tool stays runnable
        for d in sorted((x for x in dest.rglob('*') if x.is_dir()), reverse=True):
            if not any(d.iterdir()):
                d.rmdir()
        write_vendor(dest / 'VENDOR', tree, listing, sha_commit)
    print(f'synced {tree.dest}: {len(listing)} files, {len(old - set(listing))} removed, commit {sha_commit[:12]}')
    return 0


# -- exports, recipes, records ----------------------------------------------------------------

def export(project: Path, commit: str, out: Path) -> None:
    out.mkdir(parents=True)
    data = subprocess.run(['git', '-C', str(project), 'archive', commit], capture_output=True,
                          check=True).stdout
    subprocess.run(['tar', '-x', '-C', str(out)], input=data, check=True)


def place_inputs(recipe: dict, project: Path, export_dir: Path, frozen: Path) -> None:
    for rel in recipe['link']:
        target = export_dir / rel
        if target.exists() or target.is_symlink():
            raise SystemExit(f'{rel}: tracked in the export, not an ignored input')
        target.parent.mkdir(parents=True, exist_ok=True)
        target.symlink_to(project / rel)
    for rel in recipe['freeze']:
        clone = frozen / rel
        if not clone.exists():
            clone.parent.mkdir(parents=True, exist_ok=True)
            subprocess.run(['/bin/cp', '-cR', str(project / rel), str(clone)], check=True)
            subprocess.run(['chmod', '-R', 'a-w', str(clone)], check=True)
        target = export_dir / rel
        target.parent.mkdir(parents=True, exist_ok=True)
        target.symlink_to(clone)


def run_recipe(recipe: dict, export_dir: Path, log: Path) -> None:
    with log.open('w') as out:
        for cmd in recipe['run']:
            out.write(f'$ {cmd}\n')
            out.flush()
            r = subprocess.run(cmd, shell=True, cwd=export_dir, stdout=out, stderr=subprocess.STDOUT,
                               preexec_fn=lambda: os.nice(10))
            if r.returncode:
                raise SystemExit(f'{cmd}: exit {r.returncode} in {export_dir} (log {log})')


def hunks(data: bytes) -> tuple[bytes, bytes]:
    """An Amiga hunk executable: (its bytes with symbol-name padding zeroed, the bytes of every
    hunk except symbol and debug hunks). elf2hunk leaves that padding uninitialised."""
    L = lambda i: struct.unpack_from('>I', data, i)[0]
    W = lambda i: struct.unpack_from('>H', data, i)[0]
    out, load = bytearray(data), bytearray()
    i = 4
    while L(i):
        i += 4 + 4 * L(i)
    i += 4
    first, last = L(i + 4), L(i + 8)
    i += 12 + 4 * (last - first + 1)
    load += data[:i]
    while i < len(data):
        start, kind = i, L(i) & 0x3FFFFFFF
        i += 4
        if kind in (0x3E9, 0x3EA):
            i += 4 + 4 * L(i)
        elif kind == 0x3EB:
            i += 4
        elif kind == 0x3EC:
            while L(i):
                i += 8 + 4 * L(i)
            i += 4
        elif kind in (0x3FC, 0x3F7):
            while W(i):
                i += 4 + 2 * W(i)
            i = (i + 2 + 3) & ~3
        elif kind == 0x3F0:
            while L(i):
                n = L(i) & 0xFFFFFF
                name = i + 4
                body = data[name:name + 4 * n]
                end = name + body.index(b'\0') if b'\0' in body else name + 4 * n
                out[end:name + 4 * n] = bytes(name + 4 * n - end)
                i = name + 4 * n + 4
            i += 4
            continue
        elif kind == 0x3F1:
            i += 4 + 4 * L(i)
            continue
        elif kind != 0x3F2:
            raise ValueError(f'hunk type {kind:x} at {start}')
        load += data[start:i]
    return bytes(out), bytes(load)


def elf_code(data: bytes) -> bytes | None:
    """An ELF file's bytes without its .debug* sections (-g line tables move with any edit to a
    source or header, the code does not): each other section's name, header fields and contents."""
    if data[:4] != b'\x7fELF':
        return None
    wide, end = data[4] == 2, '<' if data[5] == 1 else '>'
    if wide:
        shoff, = struct.unpack_from(end + 'Q', data, 0x28)
        shentsize, shnum, shstrndx = struct.unpack_from(end + 'HHH', data, 0x3A)
        fmt, fields = end + 'IIQQQQIIQQ', 10
    else:
        shoff, = struct.unpack_from(end + 'I', data, 0x20)
        shentsize, shnum, shstrndx = struct.unpack_from(end + 'HHH', data, 0x2E)
        fmt, fields = end + 'IIIIIIIIII', 10
    heads = [struct.unpack_from(fmt, data, shoff + k * shentsize) for k in range(shnum)]
    if not heads or shstrndx >= shnum:
        return None
    names = heads[shstrndx]
    strtab = data[names[4]:names[4] + names[5]]
    out = bytearray()
    for h in heads:
        name = strtab[h[0]:strtab.index(b'\0', h[0])]
        if name.startswith(b'.debug') or name.startswith(b'.rela.debug') or name.startswith(b'.rel.debug'):
            continue
        out += name + b'\0' + struct.pack('>QQQ', h[1], h[2], h[5])
        if h[1] != 8:                                     # SHT_NOBITS has no contents
            out += data[h[4]:h[4] + h[5]]
    return bytes(out)


def record(export_dir: Path, recipe: dict) -> dict:
    gen = {}
    gdir = export_dir / recipe['gen']
    for f in sorted(gdir.rglob('*')) if gdir.is_dir() else []:
        if not f.is_file():
            continue
        data = f.read_bytes()
        lines = data.split(b'\n', 4)
        rel = f.relative_to(export_dir).as_posix()
        if len(lines) == 5 and lines[3].startswith(b'; body '):
            gen[rel] = {'g1_body': lines[3][7:].decode(), 'body_sha256': sha(lines[4])}
        else:
            gen[rel] = {'sha256': sha(data)}
    me = str(export_dir.resolve()).encode()

    def binaries(globs):
        out = {}
        for g in globs:
            for f in sorted(export_dir.glob(g)):
                if f.is_file():
                    data = f.read_bytes()
                    entry = {'sha256': sha(data.replace(me, PLACEHOLDER))}
                    code = elf_code(data)
                    if code is not None:
                        entry['code'] = sha(code.replace(me, PLACEHOLDER))
                    if data[:4] == bytes.fromhex('000003f3'):
                        norm, load = hunks(data)
                        entry.update(normalised=sha(norm.replace(me, PLACEHOLDER)),
                                     loaded_hunks=sha(load.replace(me, PLACEHOLDER)))
                    out[f.relative_to(export_dir).as_posix()] = entry
        return out
    return {'gen': gen, 'executables': binaries(recipe['exe']), 'objects': binaries(recipe['obj'])}


def compare(base: dict, now: dict) -> list[str]:
    """What differs. An ELF file whose sections other than .debug* match is reported apart, as
    `debug only`, and does not count as a difference."""
    out = []
    for section in ('gen', 'executables', 'objects'):
        a, b = base[section], now[section]
        for k in sorted(set(a) | set(b)):
            if k not in b:
                out.append(f'{section}: missing {k}')
            elif k not in a:
                out.append(f'{section}: new {k}')
            else:
                x, y = a[k], b[k]
                if 'normalised' in x:
                    same = (x['normalised'], x['loaded_hunks']) == (y.get('normalised'), y.get('loaded_hunks'))
                else:
                    same = x == y
                if not same and 'code' in x and x['code'] == y.get('code'):
                    out.append(f'debug only {section}: {k}')
                elif not same:
                    out.append(f'{section}: differs {k}')
    return out


def baseline(project: Path, out: Path, recipe: dict, commit: str = 'HEAD') -> int:
    head = git(project, 'rev-parse', commit).strip()
    if out.exists():
        raise SystemExit(f'{out} exists; baselines are never overwritten')
    export(project, head, out / 'tree')
    place_inputs(recipe, project, out / 'tree', out / 'frozen')
    run_recipe(recipe, out / 'tree', out / 'baseline.log')
    rec = record(out / 'tree', recipe)
    (out / 'baseline.json').write_text(json.dumps(
        {'project': str(project.resolve()), 'commit': head, 'recipe': recipe, 'record': rec},
        indent=1, sort_keys=True) + '\n')
    print(f'baseline {project.name} at {head[:12]}: {len(rec["gen"])} generated, '
          f'{len(rec["executables"])} executables, {len(rec["objects"])} objects')
    return 0


def overlay(src: Path, export_dir: Path) -> None:
    for p in sorted(src.rglob('*')):
        if p.is_file() and not SKIP_NAMES & set(p.relative_to(src).parts):
            dst = export_dir / p.relative_to(src)
            dst.parent.mkdir(parents=True, exist_ok=True)
            if dst.is_symlink():
                raise SystemExit(f'overlay {p} would write through the input link {dst}')
            shutil.copyfile(p, dst)


def fleet(tree: Tree, candidate: Path, baselines: list[Path], overlays: dict[str, Path],
          keep: bool) -> int:
    canon = files(candidate)
    if not canon:
        raise tree.fail('EMPTY TREE', str(candidate))
    bad = 0
    for b in baselines:
        meta = json.loads((b / 'baseline.json').read_text())
        project, recipe = Path(meta['project']), meta['recipe']
        work = b / 'fleet'
        if work.exists():
            shutil.rmtree(work)
        export(project, meta['commit'], work / 'tree')
        place_inputs(recipe, project, work / 'tree', b / 'frozen')
        dest = work / 'tree' / tree.dest
        if dest.exists():
            shutil.rmtree(dest)
        for p in canon:
            (dest / p).parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(candidate / p, dest / p)
            shutil.copymode(candidate / p, dest / p)
        write_vendor(dest / 'VENDOR', tree, canon, '-')
        name = b.name
        if name in overlays:
            overlay(overlays[name], work / 'tree')
        try:
            run_recipe(recipe, work / 'tree', work / 'fleet.log')
        except SystemExit as e:
            print(f'FAIL  {name}: {e}')
            bad += 1
            continue
        found = compare(meta['record'], record(work / 'tree', recipe))
        debug = [d for d in found if d.startswith('debug only')]
        diffs = [d for d in found if not d.startswith('debug only')]
        if debug:
            print(f'note  {b.name}: {len(debug)} files differ in debug sections only')
        if diffs:
            bad += 1
            print(f'DIFF  {name}: {len(diffs)}\n  ' + '\n  '.join(diffs[:40]))
        else:
            print(f'same  {name}: generated bodies, executables and objects equal the baseline')
            if not keep:
                shutil.rmtree(work)
    return 1 if bad else 0


# -- command line ----------------------------------------------------------------------------

def main(tree: Tree, argv: list[str] | None = None, epilog: str | None = None) -> int:
    """`epilog`: the tool's commands outside this module, for --help."""
    ap = argparse.ArgumentParser(prog=f'python3 -m amigaxdev.{tree.tool}',
                                 description=__doc__.split('\n')[0], epilog=epilog,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest='action', required=True)
    p = sub.add_parser('verify'); p.add_argument('project', type=Path)
    p = sub.add_parser('diff'); p.add_argument('project', type=Path); p.add_argument('--from', dest='src')
    p = sub.add_parser('sync'); p.add_argument('project', type=Path); p.add_argument('--from', dest='src')
    p.add_argument('--commit')
    p.add_argument('--replace', action='store_true', help='replace a DEST that holds files and no VENDOR')
    p = sub.add_parser('baseline'); p.add_argument('project', type=Path); p.add_argument('dir', type=Path)
    p.add_argument('--commit', default='HEAD')
    p.add_argument('--link', action='append', default=[]); p.add_argument('--freeze', action='append', default=[])
    p.add_argument('--run', action='append', default=[]); p.add_argument('--gen', default='build/gen')
    p.add_argument('--exe', action='append', default=[]); p.add_argument('--obj', action='append', default=[])
    p = sub.add_parser('fleet'); p.add_argument('tree', type=Path); p.add_argument('baselines', type=Path, nargs='+')
    p.add_argument('--overlay', action='append', default=[], help='NAME=DIR: files put over that export')
    p.add_argument('--keep', action='store_true', help='keep identical exports too')
    a = ap.parse_args(argv)
    if a.action == 'verify':
        return verify(tree, a.project.resolve())
    if a.action == 'diff':
        return diff(tree, a.project.resolve(), a.src)
    if a.action == 'sync':
        return sync(tree, a.project.resolve(), a.src, a.commit, a.replace)
    if a.action == 'baseline':
        if not a.run:
            ap.error('baseline needs --run')
        recipe = dict(link=a.link, freeze=a.freeze, run=a.run, gen=a.gen, exe=a.exe, obj=a.obj)
        return baseline(a.project.resolve(), a.dir.resolve(), recipe, a.commit)
    ov = {}
    for o in a.overlay:
        n, _, d = o.partition('=')
        ov[n] = Path(d).resolve()
    return fleet(tree, a.tree.resolve(), [b.resolve() for b in a.baselines], ov, a.keep)
