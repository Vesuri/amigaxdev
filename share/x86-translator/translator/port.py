"""The port package: the game's facts and hooks, outside the shared translator.

The translator holds no game fact. A port gives them in three places: its
`annotations/*.csv` (tables), its image model (a module of its own tools) and
`port/`, a Python package at the project root. This module finds the project,
imports `port/` and checks that every name the selected contract options need is
present; a missing name or an option value the translator does not implement
fails generation here, before any module is read.

The project root is, in order:
- `$X86TR_PORT`, when set (and then nothing else);
- the directory above this tree, when it holds `port/` (the vendored copy:
  `<project>/translator/port.py`);
- the current directory, when it holds `port/`.

`port/` exposes:
- `MODEL`: the image model module (the names in MODEL_NAMES and the option rows);
- `OPTIONS`: the contract options (OPTION_VALUES);
- `VERSION`: the generator name in the generated-file header;
- `GEN_INPUTS`: the ignored files and trees `make gen` reads (project-relative);
- `LOADSEG`: the load segment the generated code adds to every link paragraph;
- `GUEST_VECTORS`: the interrupt vectors the game installs handlers for;
- the facts the options need (OPTION_NAMES), and optional facts with a default
  here (DEFAULTS);
- hooks (HOOKS): functions the translator calls at named points, each with a
  default below.
The options, the model's names and every annotation file are described in the
translator's ANNOTATIONS.md (share/x86-translator/ANNOTATIONS.md in AmigaXDev).
"""

from __future__ import annotations

import importlib.util
import os
import sys
from pathlib import Path


class PortError(Exception):
    pass


# Each option and the values the translator implements.
OPTION_VALUES = {
    "cpu": ("8086", "8086+186"),    # 8086 only, or with the 80186 forms (decode.py)
    "overlays": ("none", "stubs"),  # none, or a stub-based manager: stub cells and its trap
    "interrupts": ("async",),       # asynchronous, behind the handler footprint proof
    "drivers": (True, False),       # loaded drivers translated as modules
    "ems": (True, False),           # EMS page-frame segments checked at segment loads
}
# Names every port gives.
BASE_NAMES = ("MODEL", "OPTIONS", "VERSION", "GEN_INPUTS", "LOADSEG", "GUEST_VECTORS")
# Names every model gives.
MODEL_NAMES = ("ROOT", "SCOPE", "X86_SCOPE", "OUT_OF_SCOPE", "REF", "Module", "load_modules",
               "module_path", "image_file", "mz", "entry", "executed", "runs", "residency",
               "code_ranges")
# (option, value) -> (port names, model names) it needs.
OPTION_NAMES = {
    ("overlays", "stubs"): ((), ("STUBS", "overlays", "root_code_segs", "ROOT_CODE_END")),
    ("drivers", True): ((), ("driver_table",)),
}
# Optional facts and their defaults.
DEFAULTS = {
    "VRAM_MODULES": (),     # modules whose stores to A000h mark display rows
    "IRQ_ENTRY": {},        # handler -> ({register: class}, {flag: class}) beyond its vector's
    "SYNC_SYMBOL": "X86_SYNC",  # the assembler symbol a sync build defines
    "BIOS_ENTRY": None,     # linear address of the BIOS INT 08h handler a timer handler chains to
    "BIOS_INT15": None,     # linear address of the BIOS INT 15h a keyboard hook chains to
}


def coverage_checks(traces) -> list[str]:
    """Hook: extra coverage failures of the trace corpus, one message each."""
    return []


HOOKS = {"coverage_checks": coverage_checks}


def _root() -> Path:
    env = os.environ.get("X86TR_PORT")
    if env:
        cands = [Path(env)]
    else:
        cands = [Path(__file__).resolve().parent.parent, Path.cwd()]
    for c in cands:
        if (c / "port" / "__init__.py").is_file():
            return c.resolve()
    raise PortError("no port package: looked for port/__init__.py in "
                    + ", ".join(str(c) for c in cands) + " (set X86TR_PORT to the project)")


def _load(root: Path):
    mod = sys.modules.get("port")
    if mod is not None and Path(getattr(mod, "__file__", "") or "").resolve() == root / "port" / "__init__.py":
        return mod
    if str(root) not in sys.path:
        sys.path.insert(0, str(root))
    spec = importlib.util.spec_from_file_location(
        "port", root / "port" / "__init__.py", submodule_search_locations=[str(root / "port")])
    mod = importlib.util.module_from_spec(spec)
    sys.modules["port"] = mod
    spec.loader.exec_module(mod)
    return mod


def check(p) -> list[str]:
    """The names the port's options need that it lacks, and unknown option values."""
    bad = [f"port.{n}" for n in BASE_NAMES if not hasattr(p, n)]
    if bad:
        return bad
    opts, model = p.OPTIONS, p.MODEL
    for k, vals in OPTION_VALUES.items():
        if k not in opts:
            bad.append(f"port.OPTIONS[{k!r}]")
        elif opts[k] not in vals:
            bad.append(f"port.OPTIONS[{k!r}] = {opts[k]!r} (implemented: {vals})")
    bad += [f"port.OPTIONS[{k!r}] (unknown option)" for k in opts if k not in OPTION_VALUES]
    bad += [f"port.MODEL.{n}" for n in MODEL_NAMES if not hasattr(model, n)]
    for (k, v), (names, mnames) in OPTION_NAMES.items():
        if opts.get(k) == v:
            bad += [f"port.{n} (option {k}={v!r})" for n in names if not hasattr(p, n)]
            bad += [f"port.MODEL.{n} (option {k}={v!r})" for n in mnames if not hasattr(model, n)]
    for n, f in HOOKS.items():
        if hasattr(p, n) and not callable(getattr(p, n)):
            bad.append(f"port.{n} is not callable")
    return bad


REPO = _root()
P = _load(REPO)
_bad = check(P)
if _bad:
    raise PortError(f"port package {REPO / 'port'} is incomplete: " + "; ".join(_bad))
MODEL = P.MODEL
OPTIONS = dict(P.OPTIONS)
VERSION = P.VERSION
GEN_INPUTS = tuple(P.GEN_INPUTS)
LOADSEG = P.LOADSEG
GUEST_VECTORS = frozenset(P.GUEST_VECTORS)


def required_annotations() -> set[str]:
    """The annotation files the options require; any other missing one is empty
    (share/x86-translator/ANNOTATIONS.md)."""
    out = {"modules.csv"}
    if OPTIONS["interrupts"] == "async":
        out.add("irq-handlers.csv")
    return out


def get(name: str):
    """An optional fact: the port's, else its default."""
    return getattr(P, name, DEFAULTS[name])


def need(name: str):
    """A fact the port's options require (checked at load)."""
    return getattr(P, name)


def hook(name: str):
    return getattr(P, name, HOOKS[name])


def files() -> list[Path]:
    """The port's sources and its model: inputs of every generated file."""
    out = sorted(f for f in (REPO / "port").rglob("*.py") if "__pycache__" not in f.parts)
    return out + [Path(MODEL.__file__)]
