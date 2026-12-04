#!/usr/bin/env python3
"""Lint the canonical x86 translator for game facts: lint_x86_translator.py [TREE]

The canonical tree (default share/x86-translator/translator) holds no game fact; a port
gives them in port/, its model and its annotations (docs/shared-x86-translator.md, "The
game's facts live in the port"). Files under a `testport/` directory (the synthetic test
port) are not checked. Two rules, pragmatic rather than complete:

- No DOS module file name: an uppercase 8.3 name with a module extension (FOO.EXE, .OVL,
  .ADV, .DRV, .COM), anywhere in the text: code, strings and comments.
- No hex literal that looks like a guest address: a hex number token of 100h or more in
  the code. Allowed:
  - powers of two and all-ones masks (0x100, 0x8000, 0x10000, 0xFF.., 0x7FFF, ...);
  - ALLOWED below, each a generic constant with its reason;
  - in decode.py, values up to FFFFh: the opcode and ModRM tables and 16-bit masks.
"""

from __future__ import annotations

import io
import re
import sys
import tokenize
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TREE = ROOT / "share/x86-translator/translator"
MODULE_NAME = re.compile(r"\b[A-Z0-9_$~!#%&-]{1,8}\.(?:EXE|OVL|ADV|DRV|COM)\b")
ALLOWED = {
    0x7FFE: "the largest even signed word (direct [bp+d] pairs)",
    0x7FFD: "the largest signed word a far pointer pair fits under",
    0xFFF8: "the 8-byte record mask of 16-bit offsets",
    0xFFFE: "the even-word mask",
    0x5AA5: "the probe word that finds a run-time operand in an encoding",
    0xFFA5: "the probe byte A5h sign-extended to a word",
    0x0106: "AAA/AAS's AX adjustment",
    0x7000: "FLAGS bits 12-14",
    0x1234: "the hole word in a self-modified cell form",
    0xFFFC: "the last offset a dword fits under in a 64 KiB segment",
    0x7FFC: "a dword's mirrored offset base (offset ^ 7FFFh, less its 3 bytes)",
    0xCBF29CE484222325: "the FNV-1a 64-bit offset basis",
    0x100000001B3: "the FNV-1a 64-bit prime",
}
DECODER = "decode.py"


def generic(v: int) -> bool:
    return v & (v - 1) == 0 or (v + 1) & v == 0 or v in ALLOWED


def lint_file(f: Path) -> list[str]:
    src = f.read_text()
    bad = []
    for k, line in enumerate(src.splitlines(), 1):
        for m in MODULE_NAME.finditer(line):
            bad.append(f"{f}:{k}: module file name {m.group(0)}")
    for t in tokenize.generate_tokens(io.StringIO(src).readline):
        if t.type != tokenize.NUMBER or not re.match(r"0[xX]", t.string):
            continue
        v = int(t.string, 16)
        if v < 0x100 or generic(v) or (f.name == DECODER and v <= 0xFFFF):
            continue
        bad.append(f"{f}:{t.start[0]}: hex literal {t.string} looks like a guest address")
    return bad


def lint(tree: Path) -> list[str]:
    bad = []
    for f in sorted(tree.rglob("*.py")):
        if "testport" in f.relative_to(tree).parts or "__pycache__" in f.parts:
            continue
        bad += lint_file(f)
    return bad


def main(argv: list[str]) -> int:
    tree = Path(argv[0]) if argv else TREE
    if not tree.is_dir():
        print(f"{tree}: no such tree")
        return 2
    bad = lint(tree)
    for b in bad:
        print(b)
    print(f"x86 translator lint: {len(bad)} violations")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
