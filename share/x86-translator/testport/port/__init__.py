"""The synthetic test port's facts (translator/port.py): the profile of a single MZ,
8086 only, no overlays, no drivers, its own IRQ0 and INT 9 handlers delivered
asynchronously behind the footprint proof."""

from __future__ import annotations

import os
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO / "tools"))
import tp_model as MODEL  # noqa: E402

VERSION = "tp-gen 1 (ir, 68020)"
OPTIONS = {"cpu": "8086", "overlays": "none", "interrupts": "async", "drivers": False, "ems": False}
GEN_INPUTS = ("ref/TP.EXE",)
LOADSEG = 0x0100
GUEST_VECTORS = frozenset({0x08, 0x09})
SYNC_SYMBOL = "TP_SYNC"

# Sabotage plants (scripts/test_x86_translator.py): TP_PLANT=noversion drops a required
# name, TP_PLANT=badvariant names a variant the translator lacks, TP_PLANT=badlineage a
# lineage_b module it lacks, TP_PLANT=thunks and TP_PLANT=plink an overlay scheme without
# the lineage_b modules that implement it, and TP_PLANT=noreturn drops the noreturn.csv
# row of the exit routine (the indirect exit call then falls through into its padding,
# a start inside the next routine); each must stop generation.
if os.environ.get("TP_PLANT") == "noversion":
    del VERSION
if os.environ.get("TP_PLANT") == "badvariant":
    VARIANTS = {"no_such_variant": True}
if os.environ.get("TP_PLANT") == "badlineage":
    VARIANTS = {"lineage_b": ("no_such_module",)}
if os.environ.get("TP_PLANT") in ("thunks", "plink"):
    OPTIONS = dict(OPTIONS, overlays=os.environ["TP_PLANT"])


def annotation_rows(name, rows):
    """The noreturn plant (above): noreturn.csv without its rows."""
    if name == "noreturn.csv" and os.environ.get("TP_PLANT") == "noreturn":
        return []
    return rows
