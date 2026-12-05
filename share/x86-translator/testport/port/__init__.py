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
# a start inside the next routine), and TP_PLANT=nohook drops the irq-hooks.csv row of the
# INT 09h handler's indirect call (the footprint proof then fails on it), and
# TP_PLANT=hookport drops the irq-ports.csv row of port 61h, which only the hooked call's
# switch target reads (the proof, following it, then fails on the port), and
# TP_PLANT=nodead, deadreader and deadspan take the key clear's irq-dead-stores.csv row
# away, its reader, and the slot's second byte (the store then leaves the span); each must
# stop generation. TP_PLANT=narrowjs makes the proof's branch narrowing bound the wrong
# edge of JS and JNS (annotation_rows patches it once the proof module is loaded); the
# key clear's loop rows must then fail the footprint check.
if os.environ.get("TP_PLANT") == "noversion":
    del VERSION
if os.environ.get("TP_PLANT") == "badvariant":
    VARIANTS = {"no_such_variant": True}
if os.environ.get("TP_PLANT") == "badlineage":
    VARIANTS = {"lineage_b": ("no_such_module",)}
if os.environ.get("TP_PLANT") in ("thunks", "plink"):
    OPTIONS = dict(OPTIONS, overlays=os.environ["TP_PLANT"])


def annotation_rows(name, rows):
    """The annotation plants (above): noreturn.csv or irq-hooks.csv without its rows,
    irq-ports.csv without port 61h, irq-dead-stores.csv without its row, its reader or
    its span's second byte."""
    plant = os.environ.get("TP_PLANT")
    if plant == "narrowjs" and name == "irq-dead-stores.csv":     # read as a handler starts
        irq = sys.modules.get("translator.irq")
        if irq is not None and not getattr(irq.Handler.narrow, "planted", False):
            right = irq.Handler.narrow

            def narrow(self, n, i, q, taken):
                return right(self, n, i, q, not taken if i.cc in ("s", "ns") else taken)
            narrow.planted = True
            irq.Handler.narrow = narrow
    if (name, plant) in (("noreturn.csv", "noreturn"), ("irq-hooks.csv", "nohook")):
        return []
    if (name, plant) == ("irq-ports.csv", "hookport"):
        return [r for r in rows if int(r["port"], 16) != 0x61]
    if name == "irq-dead-stores.csv" and plant == "nodead":
        return []
    if name == "irq-dead-stores.csv" and plant in ("deadreader", "deadspan"):
        col, val = ("readers", "") if plant == "deadreader" else ("last", "0x000e")
        return [dict(r, **{col: val}) for r in rows]
    return rows
