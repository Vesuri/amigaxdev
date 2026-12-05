"""The test port's image model: one MZ (TP.EXE, tools/tp_build.py), no overlays, no
drivers. The names are the translator's model interface (translator/port.py
MODEL_NAMES), plus root_code_segs for its two code segments.
"""

from __future__ import annotations

import struct
from dataclasses import dataclass, field
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
REF = REPO / "ref"                  # tools/tp_build.py writes TP.EXE here
RUNS = REPO / "ref/runs"            # no reference runs
ROOT = "TP.EXE"
X86_SCOPE = [ROOT]
SCOPE = [ROOT]
OUT_OF_SCOPE: list[str] = []
CODE_END = 0x200                    # code segments 0000 and 001A; data from 0020


@dataclass
class Module:
    name: str
    data: bytes                     # the load image, unrelocated
    code_start: int
    link_seg: int
    fixups: list[int] = field(default_factory=list)   # image offsets of segment words

    @property
    def link_lo(self) -> int:
        return self.link_seg * 16

    @property
    def link_hi(self) -> int:
        return self.link_lo + len(self.data) - self.code_start

    def to_link(self, off: int) -> int:
        return self.link_lo + off - self.code_start

    def from_link(self, linear: int) -> int:
        return linear - self.link_lo + self.code_start


@dataclass
class CodeRange:
    name: str
    module: str
    lo: int
    hi: int
    base: int | None                # None: the highest root code segment at or below

    def has(self, off: int) -> bool:
        return self.lo <= off < self.hi


def mz(path: Path):
    data = path.read_bytes()
    last, pages, nrel, hdr = struct.unpack_from("<HHHH", data, 2)
    size = pages * 512 - (512 - last if last else 0) - hdr * 16
    ip, cs = struct.unpack_from("<HH", data, 0x14)
    relo = struct.unpack_from("<H", data, 0x18)[0]
    rels = [struct.unpack_from("<HH", data, relo + 4 * i) for i in range(nrel)]
    return data[hdr * 16: hdr * 16 + size], rels, (cs, ip)


def module_path(name: str, ref: Path = REF) -> Path:
    return ref / name


def image_file(ref: Path = REF) -> bytes:
    return mz(ref / ROOT)[0]


def root_code_segs(image: bytes) -> list[int]:
    return [0x0000, 0x001A]


def code_ranges(ref: Path = REF) -> list[CodeRange]:
    return [CodeRange(ROOT, ROOT, 0, CODE_END, None)]


def load_modules(ref: Path = REF) -> dict[str, Module]:
    image, rels, _ = mz(ref / ROOT)
    return {ROOT: Module(ROOT, image, 0, 0, sorted(s * 16 + o for o, s in rels))}


def entry(ref: Path = REF) -> int:
    _, _, (cs, ip) = mz(ref / ROOT)
    return cs * 16 + ip


def runs(patterns: str = "") -> list[Path]:
    return sorted(p / "trace" for p in RUNS.glob("*") if (p / "trace/summary.txt").exists())


def executed(traces: list[Path]) -> dict[str, set[int]]:
    out: dict[str, set[int]] = {}
    for t in traces:
        for f in t.glob("executed-*.bin"):
            out.setdefault(f.name[9:-4], set()).update(i for i, b in enumerate(f.read_bytes()) if b)
    return out


def residency(path: Path) -> list[tuple[int, int, str, int]]:
    import csv
    with path.open() as f:
        return [(int(r["first_para"], 16) * 16, (int(r["last_para"], 16) + 1) * 16, r["module"],
                 int(r["module_offset"], 16)) for r in csv.DictReader(f)]
