#!/usr/bin/env python3
"""Lint a DOS runtime tree for game facts, and a port's option sets.

    python3 scripts/lint_dos_runtime.py [TREE] [--port DIR]... [--names FILE]...
        the canonical tree (default share/dos-runtime)
    python3 -m amigaxdev.dosrt lint PROJECT [--port DIR]... [--names FILE]...
        a port's vendored tree (PROJECT/src/runtime) and its port (default PROJECT/src/port)

Exit status 1 when there is a violation, 2 when a tree is missing.

The canonical tree holds no game fact; a port gives them in
its src/port/ (docs/shared-dos-runtime.md, "The game's facts and policies live in the
port"). Files under a `testport/` directory (the synthetic test port) are not checked.
Every text file is read: code, strings and comments. The rules, pragmatic rather than
complete:

- No DOS file name: an uppercase 8.3 name with an executable, overlay, driver or data
  extension (FOO.EXE, .COM, .OVL, .DRV, .ADV, .DAT, ...); not checked in `example-port/`,
  whose placeholder names are not a game's.
- No build or log tag of a port: an uppercase prefix other than RT_, FM_ and PORT_ before
  _SYNC, _REPLAY, _RELEASE, _PLANT, _STOP or _EXIT, or starting an #ifndef header guard
  (XY_SYNC, XY_STOP, #ifndef XY_FOO_H, ...).
- No game-name token. This repo names no game, so the tokens come from outside it:
  - --port DIR: a port's src/port/ directory; its port_config.h's RT_PORT_TAG,
    RT_PORT_EXE (and its base name) and RT_PORT_DIR are its tokens;
  - --names FILE: one token per line (# comments), e.g. a list kept under tmp/.
  A token matches as a whole word, case-sensitively for tokens of up to three
  characters, case-insensitively for longer ones.

And a port's two option sets agree: every option rt_entry.s and audio/fm_effect_run.s test
with `ifmacrod` (RT_ and FM_ names, but RT_REPLAY, a build variant) is 1 in port_config.h
exactly when port_entry.i defines its macro. Checked for the tree's example-port/ and for each --port DIR.
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

TEXT = {".c", ".h", ".s", ".i", ".inc", ".py", ".md", ".txt"}
DOS_NAME = re.compile(
    r"(?<![A-Za-z0-9_])[A-Z0-9_$~!#%&-]{1,8}\."
    r"(?:EXE|COM|OVL|OVR|DRV|ADV|DAT|BIN|CFG|SPL|PAK|VOC|CMF|XMI|AD|SYS)(?![A-Za-z0-9_])")
TAG = re.compile(r"\b([A-Z][A-Z0-9]{0,7})_(?:SYNC|REPLAY|RELEASE|PLANT|STOP|EXIT)\b")
GUARD = re.compile(r"^\s*#\s*ifndef\s+([A-Z][A-Z0-9]{0,7})_[A-Z0-9_]*H\b")
TAG_OK = {"RT", "FM", "PORT"}
CONFIG = re.compile(r'^\s*#\s*define\s+(RT_PORT_TAG|RT_PORT_EXE|RT_PORT_DIR)\s+"([^"]*)"', re.M)


def port_tokens(port: Path) -> set[str]:
    cfg = port / "port_config.h"
    if not cfg.is_file():
        raise SystemExit(f"{cfg}: no port_config.h")
    out = set()
    for name, value in CONFIG.findall(cfg.read_text()):
        if value:
            out.add(value)
            if name == "RT_PORT_EXE" and "." in value:
                out.add(value.split(".")[0])
    return out


def name_tokens(path: Path) -> set[str]:
    out = set()
    for line in path.read_text().splitlines():
        line = line.split("#", 1)[0].strip()
        if line:
            out.add(line)
    return out


def token_pattern(tokens: set[str]) -> re.Pattern | None:
    parts = []
    for t in sorted(tokens, key=len, reverse=True):
        body = re.escape(t)
        flags = "" if len(t) <= 3 else "(?i:"
        parts.append(f"{flags}{body}{')' if flags else ''}")
    if not parts:
        return None
    return re.compile(r"(?<![A-Za-z0-9_])(?:" + "|".join(parts) + r")(?![A-Za-z0-9])")


def lint_file(f: Path, names: re.Pattern | None, dos_names: bool = True) -> list[str]:
    bad = []
    for k, line in enumerate(f.read_text(errors="replace").splitlines(), 1):
        for m in DOS_NAME.finditer(line) if dos_names else ():
            bad.append(f"{f}:{k}: DOS file name {m.group(0)}")
        for m in list(TAG.finditer(line)) + list(GUARD.finditer(line)):
            if m.group(1) not in TAG_OK:
                bad.append(f"{f}:{k}: port tag {m.group(0).strip()}")
        if names:
            for m in names.finditer(line):
                bad.append(f"{f}:{k}: game name {m.group(0)}")
    return bad


def lint(tree: Path, names: re.Pattern | None) -> list[str]:
    bad = []
    for f in sorted(tree.rglob("*")):
        rel = f.relative_to(tree).parts
        if not f.is_file() or "testport" in rel or "__pycache__" in rel or f.suffix not in TEXT:
            continue
        bad += lint_file(f, names, "example-port" not in rel)
    return bad


ASM_OPTION = re.compile(r"^\s*ifmacrod\s+((?:RT|FM)_\w+)", re.M)


def option_agreement(tree: Path, port: Path) -> list[str]:
    """port_config.h's asm options against port_entry.i's macros."""
    sources = [f for f in (tree / "rt_entry.s", tree / "audio/fm_effect_run.s") if f.is_file()]
    if not sources:
        return []
    options = set(ASM_OPTION.findall("".join(f.read_text() for f in sources))) - {"RT_REPLAY"}
    cfg, asm = port / "port_config.h", port / "port_entry.i"
    if not cfg.is_file() or not asm.is_file():
        return [f"{port}: port_config.h or port_entry.i missing"]
    ctext, atext = cfg.read_text(), asm.read_text()
    bad = []
    for name in sorted(options):
        m = re.search(rf"^\s*#\s*define\s+{name}\s+(\d+)", ctext, re.M)
        if not m:
            bad.append(f"{cfg}: {name} undefined (the asm tests it)")
            continue
        macro = re.search(rf"^{name}\s+macro\b", atext, re.M) is not None
        if (m.group(1) != "0") != macro:
            bad.append(f"{asm}: {name} is {m.group(1)} in port_config.h but "
                       f"{'a' if macro else 'no'} macro here")
    return bad


def main(argv: list[str], tree: Path) -> int:
    tokens, ports = set(), []
    args = list(argv)
    while args:
        a = args.pop(0)
        if a == "--port":
            ports.append(Path(args.pop(0)))
            tokens |= port_tokens(ports[-1])
        elif a == "--names":
            tokens |= name_tokens(Path(args.pop(0)))
        else:
            tree = Path(a)
    if not tree.is_dir():
        print(f"{tree}: no such tree")
        return 2
    bad = lint(tree, token_pattern(tokens))
    for port in ([tree / "example-port"] if (tree / "example-port").is_dir() else []) + ports:
        bad += option_agreement(tree, port)
    for b in bad:
        print(b)
    print(f"DOS runtime lint: {len(bad)} violations ({len(tokens)} game-name tokens)")
    return 1 if bad else 0



def project_main(argv: list[str]) -> int:
    """lint PROJECT [--port DIR]... [--names FILE]...: PROJECT/src/runtime, and PROJECT/src/port
    unless --port names the port."""
    if not argv or argv[0].startswith("-"):
        print("usage: python3 -m amigaxdev.dosrt lint PROJECT [--port DIR]... [--names FILE]...")
        return 2
    project, rest = Path(argv[0]), list(argv[1:])
    if "--port" not in rest:
        rest = ["--port", str(project / "src/port")] + rest
    for i, a in enumerate(rest):
        if a == "--port" and i + 1 < len(rest) and not (Path(rest[i + 1]) / "port_config.h").is_file():
            print(f"{rest[i + 1]}: no port_config.h")
            return 2
    return main(rest, project / "src/runtime")
