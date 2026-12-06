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
# key clear's loop rows must then fail the footprint check. TP_PLANT=nocallfacts,
# nofactpaths, nosignedbytes and nodeccalls turn the proof's irq_call_facts,
# irq_fact_paths, irq_signed_bytes and irq_dec_calls off, and TP_PLANT=nowordtable drops the irq-bounds.csv word table:
# each must fail the footprint check of its row, as must TP_PLANT=noloadbound, which
# drops the irq-load-bounds.csv row, TP_PLANT=noindexends, which leaves widening only
# the FFh step below 7FFFh, and TP_PLANT=nofactnarrow, which keeps the not-FFh edge
# from narrowing the memory fact the compared register was loaded from, and
# TP_PLANT=joinx, which makes two unknown bytes a pair again rather than X (a joined
# context's entry then changes on every caller with or without the interrupted frame
# in its window, and the changes widen its index).
# TP_PLANT=noexcept drops the channel bytes' `except` sentinel (the handler's store of
# FFh then breaks their bound) and TP_PLANT=badexcept gives them a sentinel inside the
# bound: each must stop generation. TP_PLANT=nogap keeps a sentinel apart from its bound
# from narrowing the not-equal edge (the script pointer's store then takes the hull). TP_PLANT=deadbound extends the dead slot's bound
# past its span and TP_PLANT=loadsite moves the load bound to the store after its load,
# and TP_PLANT=entrymid moves an irq-entry-bounds.csv row into its instruction:
# each must stop generation. TP_PLANT=noentrybound drops the irq-entry-bounds.csv rows:
# the bounded store's row and the cut path's runtime row must fail the footprint check.
_OFF = {"nocallfacts": "irq_call_facts", "nofactpaths": "irq_fact_paths",
        "nosignedbytes": "irq_signed_bytes", "nodeccalls": "irq_dec_calls"}
if os.environ.get("TP_PLANT") in _OFF:     # one of the proof's precision rules off
    VARIANTS = {_OFF[os.environ["TP_PLANT"]]: False}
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
    its span's second byte, irq-bounds.csv without its word table or with the dead
    slot's bound past the span or the channel bytes without their sentinel or with one
    inside their bound, irq-load-bounds.csv without its row or at a store,
    irq-entry-bounds.csv without its rows or inside an instruction."""
    plant = os.environ.get("TP_PLANT")
    irq = sys.modules.get("translator.irq")
    if plant == "noindexends" and irq is not None:
        irq.INDEX_ENDS = {0xFF}
    if plant == "joinx" and irq is not None and not getattr(irq.combine, "planted", False):
        right = irq.combine

        def combine(lo, hi):
            return ("p", lo, hi) if lo == irq.X and hi == irq.X else right(lo, hi)
        combine.planted = True
        irq.combine = combine
    if plant == "nofactnarrow" and irq is not None and not getattr(irq.Handler.mem_bound, "planted", False):
        right = irq.Handler.loaded_from

        def loaded_from(self, at, q, a):
            got = right(self, at, q, a)
            return got if got is None or got[1] < irq.FACT else None
        irq.Handler.loaded_from = loaded_from
        irq.Handler.mem_bound.planted = True
    if plant == "nogap" and irq is not None and not getattr(irq.Handler.mem_gap, "planted", False):
        def none(self, q, x):
            return None
        none.planted = True
        irq.Handler.mem_gap = irq.Handler.operand_gap = none
    if name == "irq-bounds.csv" and plant in ("noexcept", "badexcept"):
        return [dict(r, **{"except": "" if plant == "noexcept" else "0x04"})
                if r.get("except") and r["variable"] == "01F0-01F2" else r for r in rows]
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
    if (name, plant) == ("irq-bounds.csv", "nowordtable"):
        return [r for r in rows if r["variable"] != "0040-0045"]
    if (name, plant) == ("irq-load-bounds.csv", "noloadbound"):
        return []
    if (name, plant) == ("irq-load-bounds.csv", "loadsite"):     # the store: no load
        return [dict(r, offset="0x000f8") for r in rows]
    if (name, plant) == ("irq-entry-bounds.csv", "noentrybound"):
        return []
    if (name, plant) == ("irq-entry-bounds.csv", "entrymid"):    # inside its instruction
        return [dict(r, offset="0x00154") if r["offset"] == "0x00153" else r for r in rows]
    if (name, plant) == ("irq-bounds.csv", "deadbound"):    # past the dead slot
        return [dict(r, variable="000E-0010") if r["variable"] == "000E-000F" else r for r in rows]
    if name == "irq-dead-stores.csv" and plant == "nodead":
        return []
    if name == "irq-dead-stores.csv" and plant in ("deadreader", "deadspan"):
        col, val = ("readers", "") if plant == "deadreader" else ("last", "0x000e")
        return [dict(r, **{col: val}) for r in rows]
    return rows
