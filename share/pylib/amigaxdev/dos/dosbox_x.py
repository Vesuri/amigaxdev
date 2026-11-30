"""The scripted DOSBox-X reference emulator: its patch series, tree check and installed build.

The shared series lives in ``dosbox-x/patches`` next to ``pylib`` (``share/`` in AmigaXDev,
``$AMIGA_SHARE`` once installed): ``BASE`` (tag, commit, URL), ``ORDER`` and the patches.
A project adds its own game-specific patches as a directory with its own ``ORDER``, applied
after the shared ones. ``dosbox-x/build.sh`` builds a tree; setup installs the shared-only
build in ``$AMIGA_SHARE/dosbox-x-ref`` (``AMIGA_DOSBOX_X`` in env.sh).

    python3 -m amigaxdev.dos.dosbox_x digest [--patches DIR]...
        sha256 over BASE, every ORDER and every patch in order: pin it in a project manifest
    python3 -m amigaxdev.dos.dosbox_x verify SOURCE [--patches DIR]... [--no-binary]
        SOURCE is at the BASE commit; every file the series touches equals the series applied
        to that commit (in a scratch index); no other tracked file changed (generated *.in
        files aside); the binary src/dosbox-x is newer than every patched file
    python3 -m amigaxdev.dos.dosbox_x installed
        the installed shared build was made from the series installed now and its binary is
        unchanged; prints the binary's path

Each failure is a ValueError (exit status 1 from the command line) whose message names it.
"""
import argparse
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile

SHARE = Path(__file__).resolve().parents[3]
PATCHES = SHARE / 'dosbox-x' / 'patches'
INSTALLED = SHARE / 'dosbox-x-ref'
BINARY = INSTALLED / 'bin' / 'dosbox-x'
REVISION = INSTALLED / 'source-revision.txt'


def base():
    """(tag, commit, url) of the commit the shared series applies to."""
    for line in (PATCHES / 'BASE').read_text().splitlines():
        if line and not line.startswith('#'):
            tag, commit, url = line.split('\t')
            return tag, commit, url
    raise ValueError(f'DOSBOX-X / NO BASE ROW IN {PATCHES / "BASE"}')


def series(patch_dirs=()):
    """The patch files in application order: the shared series, then each directory's ORDER."""
    out = []
    for d in (PATCHES, *map(Path, patch_dirs)):
        order = d / 'ORDER'
        if not order.is_file():
            raise ValueError(f'DOSBOX-X / NO ORDER FILE IN {d}')
        for name in order.read_text().split():
            patch = d / name
            if not patch.is_file():
                raise ValueError(f'DOSBOX-X / {order} NAMES A MISSING PATCH {name}')
            out.append(patch)
    return out


def digest(patch_dirs=()):
    """sha256 over BASE, the ORDER files and every patch, in application order."""
    h = hashlib.sha256()
    h.update((PATCHES / 'BASE').read_bytes())
    for d in (PATCHES, *map(Path, patch_dirs)):
        h.update(b'\0ORDER\0' + (d / 'ORDER').read_bytes())
    for patch in series(patch_dirs):
        h.update(b'\0' + patch.name.encode() + b'\0' + patch.read_bytes())
    return h.hexdigest()


def _git(source, *args, env=None):
    result = subprocess.run(['git', '-C', str(source), *args], capture_output=True, text=True,
                            env=env)
    if result.returncode:
        raise ValueError(f'DOSBOX-X / git {" ".join(args[:2])} FAILED IN {source}: '
                         f'{result.stderr.strip()}')
    return result.stdout


def expected_tree(source, patch_dirs=()):
    """Tree id of the BASE commit with the series applied, built in a scratch index."""
    commit = base()[1]
    with tempfile.TemporaryDirectory() as scratch:
        env = dict(os.environ, GIT_INDEX_FILE=str(Path(scratch) / 'index'))
        _git(source, 'read-tree', commit, env=env)
        for patch in series(patch_dirs):
            result = subprocess.run(['git', '-C', str(source), 'apply', '--cached', str(patch)],
                                    capture_output=True, text=True, env=env)
            if result.returncode:
                raise ValueError(f'DOSBOX-X / {patch.name} DOES NOT APPLY IN ORDER: '
                                 f'{result.stderr.strip()}')
        return _git(source, 'write-tree', env=env).strip()


def verify(source, patch_dirs=(), binary=True):
    """Raise ValueError unless SOURCE is exactly the series applied to BASE (and built)."""
    source = Path(source)
    commit = base()[1]
    if not (source / '.git').exists():
        raise ValueError(f'DOSBOX-X / {source} IS NOT A GIT CHECKOUT')
    if _git(source, 'rev-parse', 'HEAD').strip() != commit:
        raise ValueError(f'DOSBOX-X / {source} IS NOT AT {commit}')
    tree = expected_tree(source, patch_dirs)
    touched = _git(source, 'diff', '--name-only', '--no-renames', commit, tree).split()
    for path in touched:
        want = _git(source, 'rev-parse', f'{tree}:{path}').strip()
        have = (_git(source, 'hash-object', '--no-filters', path).strip()
                if (source / path).is_file() else '')
        if have != want:
            raise ValueError(f'DOSBOX-X / {path} DIFFERS FROM THE PATCH SERIES')
    stray = [p for p in _git(source, 'diff', '--name-only', '--no-renames', commit).split()
             if p not in touched and not p.endswith('.in')]
    if stray:
        raise ValueError('DOSBOX-X / UNEXPECTED CHANGES: ' + ', '.join(stray[:10]))
    if binary:
        exe = source / 'src' / 'dosbox-x'
        newest = max((source / p).stat().st_mtime for p in touched)
        if not exe.is_file() or exe.stat().st_mtime < newest:
            raise ValueError(f'DOSBOX-X / {exe} IS MISSING OR OLDER THAN ITS SOURCE')


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    return h.hexdigest()


def revision_text(binary):
    """What setup records in $AMIGA_SHARE/dosbox-x-ref/source-revision.txt."""
    tag, commit, url = base()
    return f'{tag} {commit} {url}\nseries {digest()}\nbinary {sha256(binary)}\n'


def installed():
    """The installed shared build's binary, after checking it against the installed series."""
    if not BINARY.is_file() or not REVISION.is_file():
        raise ValueError(f'DOSBOX-X / NO SHARED BUILD IN {INSTALLED}; run make dosbox-x in AmigaXDev')
    if REVISION.read_text() != revision_text(BINARY):
        raise ValueError(f'DOSBOX-X / {BINARY} IS NOT THE BUILD OF THE INSTALLED SERIES; '
                         'run make dosbox-x in AmigaXDev')
    return BINARY


def main(argv=None):
    parser = argparse.ArgumentParser(prog='python3 -m amigaxdev.dos.dosbox_x',
                                     description=__doc__.split('\n\n')[0])
    sub = parser.add_subparsers(dest='command', required=True)
    p = sub.add_parser('digest')
    p.add_argument('--patches', action='append', default=[])
    p = sub.add_parser('verify')
    p.add_argument('source')
    p.add_argument('--patches', action='append', default=[])
    p.add_argument('--no-binary', action='store_true')
    sub.add_parser('installed')
    sub.add_parser('revision').add_argument('binary')
    args = parser.parse_args(argv)
    try:
        if args.command == 'digest':
            print(digest(args.patches))
        elif args.command == 'verify':
            verify(args.source, args.patches, binary=not args.no_binary)
            print(f'TREE PASS: {args.source}')
        elif args.command == 'installed':
            print(installed())
        else:
            sys.stdout.write(revision_text(args.binary))
    except ValueError as e:
        print(e, file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
