#!/usr/bin/env python3
"""Lint the canonical DOS runtime: lint_dos_runtime.py [TREE] [--port DIR]... [--names FILE]...
The rules are in share/pylib/amigaxdev/dosrtlint.py."""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "share/pylib"))
from amigaxdev import dosrtlint  # noqa: E402

if __name__ == "__main__":
    sys.exit(dosrtlint.main(sys.argv[1:], ROOT / "share/dos-runtime"))
