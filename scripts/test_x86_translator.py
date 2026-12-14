#!/usr/bin/env python3
"""The shared x86 translator on its synthetic test port (share/x86-translator/testport):

    python3 scripts/test_x86_translator.py [--keep]

The test port is a small MZ built from encoded 8086 instructions (testport/tools/tp_build.py)
with the profile cpu=8086, overlays=none, interrupts=async, drivers=False, ems=False: its own
IRQ0 and INT 9 handlers installed with INT 21h AH=25h, near and far calls, a loop, REP STOSB
and stores to A000h. In an export under tmp/ (the testport with the canonical translator
vendored as translator/), the test

1. builds TP.EXE and runs `python3 -m translator.gen`, then `translator.check gen`;
2. checks the interrupt proof covered both handlers (irq-footprint.csv: the tick count's
   bytes, the PIC and keyboard ports, both IRETs) and gave sync points;
3. assembles build/gen/program.s with vasm ($VASM, else vasmm68k_mot on PATH), with and
   without the sync symbol;
4. runs each straight-line block of the program (from a seed to its first transfer, IN, OUT
   or INT) on Unicorn x86-16 and its test-mode 68020 lowering on Unicorn 68020 (the shared
   build, $AMIGA_UNICORN), over the same guest RAM and registers, and compares registers,
   segment registers, CF/OF/ZF/SF/PF and guest RAM;
5. runs each guest-calls.csv entry (gc_NAME: a near call, a far call, `push cs; call near`)
   on Unicorn 68020 from outside its site against the site's call on Unicorn x86-16, and
   compares registers, segment registers and guest RAM;
6. checks `translator.gen --fresh`: clear on the tree it generated, stale after an annotation
   edit, clear again when it is undone, and never on a directory with no modules;
7. plants, each of which must fail: an 80186 form (push imm) under cpu=8086 stops
   generation; a missing required port name (VERSION) stops it; a missing required
   annotation file (modules.csv) stops it; a 68k block with its last store dropped differs;
   a guest-call entry pushing another return IP stops at rt_ret_mismatch; a guest-calls.csv
   row at no call, a repeated name, or under the es-guard EMS model stops generation.
"""

from __future__ import annotations

import ast
import ctypes as C
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TESTPORT = ROOT / "share/x86-translator/testport"
TREE = ROOT / "share/x86-translator/translator"
SEEDS = (0x0000, 0x0018, 0x001E, 0x0047, 0x004F, 0x01C0)   # image offsets of block starts
STOP_OPS = {"int", "in", "out", "outs", "ins", "call", "callf", "jmp", "jmpf", "jcc", "loop",
            "loope", "loopne", "jcxz", "ret", "retf", "iret", "hlt", "int3", "into"}


def vasm() -> str:
    v = os.environ.get("VASM") or shutil.which("vasmm68k_mot")
    if not v:
        sys.exit("no vasm: set VASM or source ~/.local/share/amiga/env.sh")
    return v


def other_variants() -> dict:
    """Every transitional variant (translator/port.py VARIANT_DEFAULTS) away from its
    default: a boolean negated, a number halved. Not lineage_b: its modules need an
    overlay scheme the test port lacks (thunks or PLINK records); the fleet regenerates
    the ports that use it, and the lineage's own variants are no-ops here."""
    tree = ast.parse((TREE / "port.py").read_text())
    node = next(n for n in tree.body if isinstance(n, ast.AnnAssign)
                and getattr(n.target, "id", None) == "VARIANT_DEFAULTS")
    defaults = ast.literal_eval(node.value)
    return {k: (not v) if isinstance(v, bool) else v // 2 for k, v in defaults.items()
            if not isinstance(v, tuple)}


def export(base: Path, name: str, plant: str = "") -> Path:
    work = base / name
    shutil.copytree(TESTPORT, work, ignore=shutil.ignore_patterns("__pycache__"))
    shutil.copytree(TREE, work / "translator", ignore=shutil.ignore_patterns("__pycache__"))
    env = dict(os.environ, TP_PLANT=plant)
    subprocess.run([sys.executable, "-I", str(work / "tools/tp_build.py"), str(work / "ref")],
                   check=True, env=env)
    return work


def gen(work: Path, plant: str = "") -> subprocess.CompletedProcess:
    env = dict(os.environ, TP_PLANT=plant, PYTHONDONTWRITEBYTECODE="1")
    env.pop("X86TR_PORT", None)
    return subprocess.run([sys.executable, "-m", "translator.gen"], cwd=work, env=env,
                          capture_output=True, text=True)


def freshness(work: Path) -> list[str]:
    """`translator.gen --fresh`: clear on the tree it generated; an annotation edited since
    stales it, and the edit undone clears it again; a directory with no modules is not fresh."""
    def fresh(out: Path | None = None):
        cmd = [sys.executable, "-m", "translator.gen", "--fresh"] + (["--out", str(out)] if out else [])
        r = subprocess.run(cmd, cwd=work, capture_output=True, text=True,
                           env=dict(os.environ, PYTHONDONTWRITEBYTECODE="1"))
        return r.returncode, r.stdout
    bad = []
    ann = work / "annotations/entries.csv"
    text = ann.read_text()
    rc, out = fresh()
    if rc or "generated from the current inputs" not in out:
        bad.append(f"gen --fresh: the tree just generated is not fresh: {out[-300:]}")
    ann.write_text(text + "\n")
    try:
        rc, out = fresh()
        if rc != 1 or "TP.EXE.s: generated from other inputs" not in out:
            bad.append(f"gen --fresh: an edited annotation left the tree fresh: rc={rc} {out[-300:]}")
    finally:
        ann.write_text(text)
    rc, _ = fresh()
    if rc:
        bad.append("gen --fresh: the annotation restored, the tree is still stale")
    (work / "tmp-empty").mkdir(exist_ok=True)
    rc, out = fresh(work / "tmp-empty")
    if rc != 1 or "no generated modules" not in out:
        bad.append(f"gen --fresh: an empty directory passed: rc={rc} {out[-200:]}")
    return bad


def check_outputs(work: Path, exact: bool = True) -> list[str]:
    """The generated files and the footprint rows; `exact` False (the other variants:
    the proof's precision options off) leaves out the write rows, which then merge."""
    bad = []
    out = work / "build/gen"
    for f in ("TP.EXE.ir", "TP.EXE.s", "program.s", "support.s", "equates.i", "irq-footprint.csv",
              "poll-points.csv", "irq-hold.csv", "outline-sites.csv"):
        if not (out / f).exists():
            bad.append(f"build/gen/{f} missing")
    r = subprocess.run([sys.executable, "-m", "translator.check", "gen"], cwd=work,
                       capture_output=True, text=True, env=dict(os.environ, PYTHONDONTWRITEBYTECODE="1"))
    if r.returncode:
        bad.append(f"translator.check gen: {r.stdout[-400:]}")
    fp = (out / "irq-footprint.csv").read_text() if (out / "irq-footprint.csv").exists() else ""
    for want in ("mem,0020,0x0000,0x0001,r,TP.EXE+00056",     # the timer's inc word [0]
                 "mem,0020,0x0000,0x0002,w,",                  # ... and the scan code store
                 "mem,0020,0x000a,0x000a,w,TP.EXE+00089",     # the hooked key tick's store
                 "mem,0020,0x000c,0x000c,w,TP.EXE+0008F",     # ... its switch target's store
                 "port,system,0x061,0x061,r,TP.EXE+0008D",    # ... and port read (untraced)
                 "mem,0020,0x0020,0x0024,w,TP.EXE+000A5",     # ... its `dec bx; jns` loop's stores
                 "mem,0020,0x0028,0x002c,w,TP.EXE+000B2",     # ... and its `dec bx; js` loop's
                 "mem,0020,0x0050,0x0053,w,TP.EXE+000C4",     # ... its word-table loop's stores
                 "mem,0020,0x006a,0x006a,w,TP.EXE+00195",     # ... a fact entering a callee
                 "mem,0020,0x0073,0x0073,w,TP.EXE+000D7",     # ... and one leaving it
                 "mem,0020,0x01a0,0x01a0,w,TP.EXE+000E4",     # ... paths apart by a flag byte
                 "mem,0020,0x0084,0x0184,w,TP.EXE+000F0",     # ... a signed high byte
                 "mem,0020,0x01d0,0x01d5,w,TP.EXE+000F8",     # ... an index a load bound gives
                 "runtime,load bound 0000..0005 (irq-load-bounds.csv; I3 checks every execution),,,,"
                 "TP.EXE+000F4",                              # ... which the monitor checks
                 "mem,0020,0x0400,0x05ff,w,TP.EXE+0010D",     # ... an index widened by the 1FFh step
                 "mem,0020,0x0210,0x0218,w,TP.EXE+0017A",     # ... a channel byte not FFh (except)
                 "mem,0020,0x0700,0x072f,w,TP.EXE+0018C",     # ... a joined context, frame or not
                 "mem,0020,0x0a80,0x0a9f,w,TP.EXE+0016E",     # ... a pointer not its apart sentinel
                 "mem,0020,0x0800,0x0801,w,TP.EXE+00141",     # ... a `dec dx; jne` loop calling far
                 "mem,0020,0x0900,0x090a,w,TP.EXE+00153",     # ... an index an entry bound gives
                 "entry,si,0x0000,0x000a,2,TP.EXE+00153",     # ... the monitor's rule for it
                 "entry,si,0x0000,0x000a,2,TP.EXE+00161",
                 # ... and the path the bound cuts, which the monitor stops
                 "runtime,entry bound SI 0000..000A step 2 cuts a path the proof reached "
                 "(irq-entry-bounds.csv; I3 stops there),,,,TP.EXE+00161",
                 "dead,0020,0x000e,0x000f,w,TP.EXE+00098",    # ... its dead store (irq-dead-stores.csv)
                 "dead,0020,0x000e,0x000f,r,TP.EXE+00095",    # ... and the slot's reader
                 # ... whose bound the monitor checks at that read (not after the dead store)
                 "runtime,bounded 0020:000E in the dead-store span 0020:000E..000F "
                 "(I3 checks it at the listed reads),,,,TP.EXE+00095",
                 "port,PIC,0x020,0x020,w,TP.EXE+0005C TP.EXE+00073",
                 "port,keyboard,0x060,0x060,r,TP.EXE+00068",
                 "exit,iret,,,,TP.EXE+00060 TP.EXE+00077"):
        if want not in fp and (exact or not (want.startswith("mem,") and ",w," in want)):
            bad.append(f"irq-footprint.csv: no row {want}")
    if any(r.startswith("mem,") and "TP.EXE+00161" in r for r in fp.splitlines()):
        bad.append("irq-footprint.csv: the store the entry bound cuts is in the footprint")
    if exact and "bounded 0020:000E store" in fp:
        bad.append("irq-footprint.csv: the dead store's interrupted DI checked against the slot's bound")
    polls = (out / "poll-points.csv").read_text().splitlines()[1:] if (out / "poll-points.csv").exists() else []
    kinds = {p.split(",")[2] for p in polls}
    if not {"loop", "access", "int"} <= kinds:
        bad.append(f"poll-points.csv: kinds {sorted(kinds)}, want loop, access and int")
    return bad


def assemble(work: Path) -> list[str]:
    bad = []
    for defs in ((), ("-DTP_SYNC=1",)):
        r = subprocess.run([vasm(), "-quiet", "-m68020", "-Felf", "-x", "-nowarn=62", *defs, "-o",
                            str(work / "tmp-program.o"), "program.s"], cwd=work / "build/gen",
                           capture_output=True, text=True)
        if r.returncode:
            bad.append(f"vasm program.s {' '.join(defs)}: {(r.stdout + r.stderr)[-600:]}")
    return bad


# -- Unicorn ---------------------------------------------------------------------------
LIB = os.environ.get("UNICORN_LIB") or os.path.join(
    os.environ.get("AMIGA_UNICORN") or os.path.expanduser("~/.local/share/amiga/unicorn"),
    "lib/libunicorn.2.dylib")
ARCH_X86, MODE_16 = 4, 2
ARCH_M68K, MODE_BIG, CPU_68020 = 7, 1 << 30, 2
HOOK_CODE, HOOK_MEM_WRITE = 4, 1 << 11
X86 = {"ax": 3, "bx": 8, "cx": 12, "dx": 18, "sp": 47, "bp": 6, "si": 45, "di": 14,
       "es": 28, "cs": 11, "ss": 49, "ds": 17, "ip": 34, "flags": 252}
M68K = {**{f"a{k}": 1 + k for k in range(8)}, **{f"d{k}": 9 + k for k in range(8)}, "sr": 17, "pc": 18}
M68 = {"ax": "d0", "cx": "d1", "dx": "d2", "bx": "d3", "sp": "d4", "bp": "d5", "si": "a4", "di": "a5"}
REGS = ("ax", "bx", "cx", "dx", "sp", "bp", "si", "di")
MIRROR = {"sp": 0x7FFF, "bp": 0x7FFF}
RAM = 0x110000                      # guest linear 0 .. FFFF:FFFF
GUEST_LO = 0x100000
TOP = GUEST_LO + 0x120000 - 1       # a6: guest linear L at TOP - L
STATE = TOP + 1
CODE, STUB, STACK = 0x400000, 0x300000, 0x380000
PENDING = STATE + 0x800
STUBS = ("T_JUMP", "T_CALL", "T_JUMPF", "T_CALLF", "T_INT", "T_FAULT", "T_HALT", "T_END",
         "rt_in8", "rt_in16", "rt_out8", "rt_out16", "T_RET", "T_TRAP", "rt_ems_seg", "rt_irq")
STUB_AT = {n: STUB + 4 * k for k, n in enumerate(STUBS)}
CODE_CB = C.CFUNCTYPE(None, C.c_void_p, C.c_uint64, C.c_uint32, C.c_void_p)


class Engine:
    def __init__(self, arch, mode, model=None):
        self.uc = uc = C.CDLL(LIB)
        uc.uc_open.argtypes = [C.c_int, C.c_int, C.POINTER(C.c_void_p)]
        uc.uc_mem_map.argtypes = [C.c_void_p, C.c_uint64, C.c_size_t, C.c_uint32]
        uc.uc_mem_write.argtypes = [C.c_void_p, C.c_uint64, C.c_char_p, C.c_size_t]
        uc.uc_mem_read.argtypes = [C.c_void_p, C.c_uint64, C.c_void_p, C.c_size_t]
        uc.uc_reg_write.argtypes = [C.c_void_p, C.c_int, C.c_void_p]
        uc.uc_reg_read.argtypes = [C.c_void_p, C.c_int, C.c_void_p]
        uc.uc_emu_start.argtypes = [C.c_void_p, C.c_uint64, C.c_uint64, C.c_uint64, C.c_size_t]
        uc.uc_emu_stop.argtypes = [C.c_void_p]
        uc.uc_hook_add.argtypes = [C.c_void_p, C.POINTER(C.c_size_t), C.c_int, C.c_void_p, C.c_void_p,
                                   C.c_uint64, C.c_uint64]
        uc.uc_ctl.argtypes = [C.c_void_p, C.c_int]
        self.h = C.c_void_p()
        assert uc.uc_open(arch, mode, C.byref(self.h)) == 0
        if model is not None:
            assert uc.uc_ctl(self.h, 7 | (1 << 26) | (1 << 30), C.c_int(model)) == 0
        self.keep = []

    def map(self, a, n):
        assert self.uc.uc_mem_map(self.h, a, n, 7) == 0, hex(a)

    def write(self, a, data):
        assert self.uc.uc_mem_write(self.h, a, bytes(data), len(data)) == 0

    def read(self, a, n):
        b = C.create_string_buffer(n)
        assert self.uc.uc_mem_read(self.h, a, b, n) == 0
        return b.raw

    def reg(self, r, v=None):
        x = C.c_uint64(0 if v is None else v)
        if v is None:
            self.uc.uc_reg_read(self.h, r, C.byref(x))
            return x.value
        self.uc.uc_reg_write(self.h, r, C.byref(x))

    def hook_code(self, fn):
        cb, hh = CODE_CB(fn), C.c_size_t()
        self.keep.append(cb)
        assert self.uc.uc_hook_add(self.h, C.byref(hh), HOOK_CODE, C.cast(cb, C.c_void_p), None,
                                   C.c_uint64(1), C.c_uint64(0)) == 0

    def start(self, begin, until, count=0):
        return self.uc.uc_emu_start(self.h, begin, until, 0, count)


def state(rng, loadseg):
    regs = {r: rng.randrange(0x10000) for r in REGS}
    regs.update(sp=0x0100, ds=loadseg + 0x20, es=rng.choice((loadseg + 0x20, 0xA000)), ss=loadseg + 0x30)
    flags = {f: rng.randrange(2) for f in ("CF", "OF", "ZF", "SF", "PF", "AF")}
    flags.update(DF=0, IF=1, TF=0)
    return regs, flags


def run_x86(bg, code_at, code, cs, ip, regs, flags):
    e = Engine(ARCH_X86, MODE_16)
    e.map(0, RAM)
    e.write(0, bg)
    e.write(code_at, code)
    for r in REGS + ("es", "ss", "ds"):
        e.reg(X86[r], regs[r])
    e.reg(X86["cs"], cs)
    fl = 2 | flags["CF"] | flags["PF"] << 2 | flags["AF"] << 4 | flags["ZF"] << 6 | flags["SF"] << 7 \
        | flags["IF"] << 9 | flags["OF"] << 11
    e.reg(X86["flags"], fl)
    err = e.start(code_at, code_at + len(code))
    out = {r: e.reg(X86[r]) & 0xFFFF for r in REGS + ("es", "ss", "ds")}
    f = e.reg(X86["flags"])
    of = {"CF": f & 1, "PF": f >> 2 & 1, "ZF": f >> 6 & 1, "SF": f >> 7 & 1, "OF": f >> 11 & 1}
    return err, out, of, e.read(0, RAM)


def run_68k(bg, image, regs, flags):
    e = Engine(ARCH_M68K, MODE_BIG, CPU_68020)
    e.map(STATE, 0x1000)
    e.map(GUEST_LO, TOP + 1 - GUEST_LO)
    e.write(TOP - RAM + 1, bg[::-1])
    e.map(STUB, 0x1000)
    e.write(STUB, b"\x4a\xfc\x4e\x75" * len(STUB_AT))
    e.map(STACK - 0x10000, 0x20000)
    e.map(CODE, 0x100000)
    e.write(CODE, image)
    stop = []
    by_addr = {a: n for n, a in STUB_AT.items()}

    def code(h, addr, size, user):
        n = by_addr.get(addr)
        if n is None:
            return
        if n in ("rt_ems_seg", "rt_irq"):
            e.reg(M68K["pc"], addr + 2)
            return
        stop.append(n)
        e.uc.uc_emu_stop(h)
    e.hook_code(code)
    for r in REGS:
        e.reg(M68K[M68[r]], regs[r] ^ MIRROR.get(r, 0))
    for s, a in (("es", "a1"), ("ss", "a2"), ("ds", "a3")):
        e.reg(M68K[a], TOP - regs[s] * 16 - 0x7FFF)
    e.reg(M68K["a6"], TOP)
    st = bytearray(16)
    ccr = flags["CF"] | flags["OF"] << 1 | flags["ZF"] << 2 | flags["SF"] << 3
    st[14:16] = bytes([0, ccr])
    st[13] = 0 if flags["PF"] else 1
    st[12] = flags["AF"] << 4
    st[11], st[10], st[9] = flags["DF"], flags["IF"], flags["TF"]
    for s, at in (("es", 12), ("ss", 14), ("ds", 16)):
        st[16 - at:16 - at + 2] = regs[s].to_bytes(2, "big")
    e.write(STATE, st)
    e.write(PENDING, b"\0")
    e.write(STACK - 0x100, STUB_AT["T_RET"].to_bytes(4, "big"))
    e.reg(M68K["sr"], 0)
    e.reg(M68K["a7"], STACK - 0x100)
    err = e.start(CODE, 0xFFFFFFFF, 100_000)
    out = {r: (e.reg(M68K[M68[r]]) ^ MIRROR.get(r, 0)) & 0xFFFF for r in REGS}
    st = e.read(STATE, 16)
    for s, at in (("es", 12), ("ss", 14), ("ds", 16)):
        out[s] = int.from_bytes(st[16 - at:16 - at + 2], "big")
    fl = st[15]
    f = {"CF": fl & 1, "OF": fl >> 1 & 1, "ZF": fl >> 2 & 1, "SF": fl >> 3 & 1,
         "PF": int(bin(st[13]).count("1") % 2 == 0)}
    return err, stop, out, f, e.read(TOP - RAM + 1, RAM)[::-1]


def blocks(work: Path, plant_drop: bool = False) -> tuple[list[str], int]:
    """Each SEEDS block on both cores; returns the differences and the cases run."""
    sys.path.insert(0, str(work))
    from translator import cfg, port                          # noqa: E402
    units = cfg.build()
    u = units[port.MODEL.ROOT]
    fixups = set(u.module.fixups)
    loadseg = port.LOADSEG
    rng = random.Random(7)
    bad, cases = [], 0
    for seed in SEEDS:
        insns, off = [], seed
        while off in u.insns and u.insns[off].op not in STOP_OPS:
            insns.append((off, u.insns[off]))
            off += u.insns[off].size
        if not insns:
            bad.append(f"block {seed:05X}: no straight-line instructions")
            continue
        cs = loadseg + u.cs[seed]
        code = bytearray(u.module.data[seed:off])
        for p in range(seed, off):          # the x86 side runs the relocated bytes
            if p in fixups:
                v = int.from_bytes(code[p - seed:p - seed + 2], "little") + loadseg
                code[p - seed:p - seed + 2] = (v & 0xFFFF).to_bytes(2, "little")
        why = differential(work, insns, bytes(code), cs, u.ip_of(seed), fixups, loadseg, rng,
                           plant_drop)
        cases += why[1]
        if why[0]:
            bad.append(f"block {seed:05X} ({len(insns)} instructions): {why[0]}")
    sys.path.remove(str(work))
    return bad, cases


def differential(work, insns, code, cs, ip, fixups, loadseg, rng, plant_drop=False, stats=None):
    """One straight-line block (`insns`: (offset, Insn), `code` its bytes as the x86
    runs them at cs:ip) on both cores, four random states; returns (difference, cases)."""
    from translator import flags as F, support          # noqa: E402
    from translator.lower import Ctx, hx                 # noqa: E402
    lives = F.seq_lives([i for _, i in insns])
    lines, cold = ["case:"], []

    def ctx_for(k):
        o, i = insns[k]
        return Ctx(cs=hx(cs), label=f"case_{k}",
                   reloc=frozenset(p for p in range(i.size) if o + p in fixups))
    for k, lw in enumerate(F.plan([i for _, i in insns], lives, set(), ctx_for)):
        lines.append(f"case_{k}:")
        lines.extend(lw.out)
        cold += lw.cold
        if stats is not None:
            stats.update(lw.stats)
    if plant_drop:      # the plant: the block's last store to guest memory dropped
        stores = [k for k, x in enumerate(lines) if x.startswith("\t") and "," in x
                  and "(" in x.split(",")[-1] and not any(
                      t in x.split(",")[-1] for t in ("G_", "a6)", "sp)", "a7)"))]
        if stores:
            lines[stores[-1]] = "\tnop"
    lines += ["case_end:", f"\tmove.l #{hx(insns[-1][1].ip + insns[-1][1].size)},d7", "\tjmp T_END"]
    src = [support.equates()] + [f"{n}\tequ\t${a:x}" for n, a in STUB_AT.items()]
    src += [f"rt_irq_pending\tequ\t${PENDING:x}", f"\torg\t${CODE:x}"] + lines + cold
    src.append(support.HELPERS)
    s = work / "tmp-case.s"
    s.write_text("\n".join(src) + "\n")
    r = subprocess.run([vasm(), "-quiet", "-m68020", "-Fbin", "-o", str(work / "tmp-case.bin"), str(s)],
                       capture_output=True, text=True)
    if r.returncode:
        return f"vasm: {(r.stdout + r.stderr)[-500:]}", 0
    image = (work / "tmp-case.bin").read_bytes()
    cases = 0
    for _ in range(4):
        cases += 1
        regs, flags = state(rng, loadseg)
        bg = bytearray(rng.randrange(256) for _ in range(0x1000)) * (RAM // 0x1000)
        bg[cs * 16 + ip:cs * 16 + ip + len(code)] = code      # guest RAM holds the code
        bg = bytes(bg)
        xerr, xout, xf, xmem = run_x86(bg, cs * 16 + ip, bytes(code), cs, ip, regs, flags)
        merr, stop, mout, mf, mmem = run_68k(bg, image, regs, flags)
        why = []
        if xerr or merr or stop != ["T_END"]:
            why.append(f"errors x86 {xerr} 68k {merr} stop {stop}")
        why += [f"{r} {xout[r]:04x} vs {mout[r]:04x}" for r in xout if xout[r] != mout[r]]
        why += [f"{f} {xf[f]} vs {mf[f]}" for f in xf if xf[f] != mf[f]]
        if xmem != mmem:
            d = [a for a in range(RAM) if xmem[a] != mmem[a]]
            why.append(f"{len(d)} guest bytes differ, first {d[0]:05X}")
        if why:
            return "; ".join(why), cases
    return "", cases


# BP set to a constant and read by ALU instructions and a MOV (reglive.bp_consts: five reads
# take the constant), changed by INC (the two reads after it take the register), then set again
BP_CONST = bytes([0xBD, 0x00, 0x28,         # mov bp,2800h
                  0x39, 0xE8,               # cmp ax,bp
                  0x29, 0xE9,               # sub cx,bp
                  0x89, 0xEA,               # mov dx,bp
                  0x45,                     # inc bp
                  0x01, 0xEB,               # add bx,bp
                  0x31, 0xEE,               # xor si,bp
                  0xBD, 0xFF, 0xFF,         # mov bp,0FFFFh
                  0x21, 0xEF,               # and di,bp
                  0x19, 0xE8])              # sbb ax,bp


def bp_const_check(work: Path, plant: bool = False) -> list[str]:
    """BP_CONST on both cores. The plant: a write to BP keeps the constant."""
    sys.path.insert(0, str(work))
    from collections import Counter
    from translator import port, region             # noqa: E402
    from translator.decode import decode            # noqa: E402
    insns, off = [], 0
    while off < len(BP_CONST):
        i = decode(BP_CONST, off, off)
        insns.append((off, i))
        off += i.size
    if not plant:     # a conditional jump's fall-through keeps the constant, in a VRAM module too
        from translator import reglive                  # noqa: E402
        from translator.lower import Ctx                # noqa: E402
        seq = bytes([0xBD, 0x00, 0x28, 0x78, 0x00, 0x39, 0xE8])   # mov bp,2800h; js $+2; cmp ax,bp
        js = [decode(seq, 0), decode(seq, 3, 3), decode(seq, 5, 5)]
        got = reglive.bp_consts(js, set(), [Ctx(cs="0", label="x", vram=True) for _ in js])
        if got != [None, 0x2800, 0x2800]:
            sys.path.remove(str(work))
            return [f"BP constant across a conditional jump: {got}"]
    real = region.writes_bp
    if plant:
        region.writes_bp = lambda i: False
    stats = Counter()
    try:
        why, cases = differential(work, insns, BP_CONST, port.LOADSEG + 0x10, 0, set(), port.LOADSEG,
                                  random.Random(11), stats=stats)
    finally:
        region.writes_bp = real
        sys.path.remove(str(work))
    if plant:
        return [] if why else ["plant: a BP write keeping BP's constant passed the differential"]
    if why:
        return [f"BP constant: {why}"]
    if stats["BP constant read"] != 5:
        return [f"BP constant: {stats['BP constant read']} reads of the constant, want 5"]
    print(f"BP constant: 5 reads take BP's constant, {cases} cases on Unicorn x86-16 and 68020")
    return []


# guest-calls.csv: the name, where the x86 side starts (a far form's `push cs`), the return IP
GUEST_CALLS = (("fill_near", 0x30, 0x33), ("add_far", 0x33, 0x38), ("far_near", 0x1B4, 0x1B8))


def guest_calls(work: Path, plant: bool = False) -> tuple[list[str], int]:
    """Each guest-calls.csv entry (gc_NAME) on Unicorn 68020, from outside its site, against
    the site's call on Unicorn x86-16 over the same guest RAM and registers: registers,
    segment registers and guest RAM (the flags the callee leaves are only those live at the
    site's return). The module text is assembled whole; the runtime symbols it reaches are
    stops. The plant pushes another return IP: the entry must stop at rt_ret_mismatch."""
    sys.path.insert(0, str(work))
    from translator import cfg, port, support      # noqa: E402
    units = cfg.build()
    u = units[port.MODEL.ROOT]
    loadseg = port.LOADSEG
    data = bytearray(u.module.data)
    for p in sorted(u.module.fixups):               # the x86 side runs the relocated bytes
        v = int.from_bytes(data[p:p + 2], "little") + loadseg
        data[p:p + 2] = (v & 0xFFFF).to_bytes(2, "little")
    sys.path.remove(str(work))
    module = (work / "build/gen/TP.EXE.s").read_text()
    rng = random.Random(11)
    bad, cases = [], 0
    extra = []
    for name, site, ret in GUEST_CALLS:
        text = module
        if plant:   # the entry's pushed return IP, one more
            at = text.index(f"gc_{name}:")
            push = f"\tmove.w #${ret:x},-1(a2,d4.w)\n\tjsr"
            k = text.index(push, at)
            text = text[:k] + push.replace(f"#${ret:x}", f"#${ret + 1:x}") + text[k + len(push):]
        image = None
        for _ in range(8):      # undefined runtime symbols become stops
            src = [support.equates()]
            src += [f"{n}\tequ\t${a:x}" for n, a in STUB_AT.items()]
            src += [f"\torg\t${CODE:x}", f"\tjmp gc_{name}", text, support.HELPERS]
            s = work / "tmp-gc.s"
            s.write_text("\n".join(src) + "\n")
            r = subprocess.run([vasm(), "-quiet", "-m68020", "-Fbin", "-nowarn=62", "-o",
                                str(work / "tmp-gc.bin"), str(s)], capture_output=True, text=True)
            if not r.returncode:
                image = (work / "tmp-gc.bin").read_bytes()
                break
            missing = sorted(set(re.findall(r'undefined symbol <([A-Za-z_][A-Za-z0-9_]*)>',
                                            r.stdout + r.stderr)) - set(STUB_AT))
            if not missing:
                bad.append(f"guest call {name}: vasm: {(r.stdout + r.stderr)[-500:]}")
                break
            for n in missing:
                STUB_AT[n] = STUB + 4 * len(STUB_AT)
                extra.append(n)
        if image is None:
            if not bad:
                bad.append(f"guest call {name}: vasm kept finding undefined symbols")
            continue
        cs = loadseg + u.cs[site]
        call = bytes(data[site:ret])
        for _ in range(4):
            cases += 1
            regs, flags = state(rng, loadseg)
            bg = bytearray(rng.randrange(256) for _ in range(0x1000)) * (RAM // 0x1000)
            bg[loadseg * 16:loadseg * 16 + len(data)] = data       # guest RAM holds the image
            bg = bytes(bg)
            xerr, xout, _, xmem = run_x86(bg, cs * 16 + u.ip_of(site), call, cs, u.ip_of(site),
                                          regs, flags)
            merr, stop, mout, _, mmem = run_68k(bg, image, regs, flags)
            if plant:
                if stop != ["rt_ret_mismatch"]:
                    bad.append(f"plant: guest call {name} with another return IP stopped at {stop}")
                break
            why = []
            if xerr or merr or stop != ["T_RET"]:
                why.append(f"errors x86 {xerr} 68k {merr} stop {stop}")
            why += [f"{r} {xout[r]:04x} vs {mout[r]:04x}" for r in xout if xout[r] != mout[r]]
            if xmem != mmem:
                d = [a for a in range(RAM) if xmem[a] != mmem[a]]
                why.append(f"{len(d)} guest bytes differ, first {d[0]:05X}")
            if why:
                bad.append(f"guest call {name}: " + "; ".join(why))
                break
    for n in extra:
        del STUB_AT[n]
    return bad, cases


def cache_checks(base: Path) -> list[str]:
    """The footprint proof's cache (translator/irqcache.py): a planted entry (an extra
    footprint row) is used while nothing the proof reads changed, which shows the
    cache is consulted, and refused once an input changed (an annotation the irq module
    reads on import, irq-ports.csv); an entry records the tables its run read: an edit
    of one (irq-bounds.csv) is a miss, an edit of a table only the proof around the
    runs reads (entries.csv) a hit; a run that raises stores nothing; a load is a copy
    a consumer's change does not reach; the key covers lower's values (LOADSEG) and the driver segments the proof names classes by
    (emit.DRIVER_SEG, from modules.csv, which the code digest does not read); the program
    part of the key covers the program's data (a changed edge changes it), and the proof
    cannot read a program attribute the key leaves out."""
    import pickle
    bad = []
    w = export(base, "cache")
    cache = w / "build/irq-cache"
    footprint = w / "build/gen/irq-footprint.csv"
    r = gen(w)
    if r.returncode or not list(cache.glob("*.pickle")):
        return [f"cache: the first generation stored no entry (rc {r.returncode})"]
    first = footprint.read_bytes()
    r = gen(w)
    if r.returncode or "irq cache: 0 of" in r.stdout or footprint.read_bytes() != first:
        bad.append("cache: an unchanged project's second generation did not reuse every run "
                   "or changed the footprint")
    for f in cache.glob("*.pickle"):
        k, reads, data = pickle.loads(f.read_bytes())
        if "irq-bounds.csv" not in reads or "entries.csv" in reads:
            bad.append(f"cache: {f.name} records the reads {reads}: irq-bounds.csv, not entries.csv")
    for name, hit in (("entries.csv", True), ("irq-bounds.csv", False)):
        t = w / "annotations" / name     # a blank line: the same rows, other bytes
        t.write_text(t.read_text() + "\n")
        r = gen(w)
        reused = "irq cache: 2 of 2 handler runs reused" in r.stdout
        if r.returncode or reused != hit or footprint.read_bytes() != first:
            bad.append(f"cache: an edit of {name} {'missed' if hit else 'hit'} (rc {r.returncode})")
    for f in cache.glob("*.pickle"):    # the plant: a row no handler access gives
        k, reads, data = pickle.loads(f.read_bytes())
        data["mem"][("STALE", 0, 1, "w")] = {"PLANT+00000"}
        f.write_bytes(pickle.dumps((k, reads, data)))
    r = gen(w)
    if r.returncode or "STALE" not in footprint.read_text():
        bad.append("cache: the planted entry was not used while nothing changed")
    ports = w / "annotations/irq-ports.csv"
    ports.write_text(ports.read_text() + "61,plant,,,a port no handler touches\n")
    r = gen(w)
    if r.returncode or "STALE" in footprint.read_text() or " reused" not in r.stdout \
            or not any(f"irq cache: 0 of" in x for x in r.stdout.splitlines()):
        bad.append("cache: a stale entry was used after irq-ports.csv changed")
    for m in [m for m in sys.modules if m == "translator" or m.startswith("translator.")]:
        del sys.modules[m]      # another work tree's translator (blocks)
    sys.path.insert(0, str(w))
    cwd = os.getcwd()
    try:
        os.chdir(w)
        from translator import cfg, emit, irq, irqcache
        extra = irq.cache_extra()
        saved, irq.LOADSEG = irq.LOADSEG, irq.LOADSEG + 0x10
        try:
            if irq.cache_extra() == extra:
                bad.append("cache: a changed load segment (lower's LOADSEG) left the key unchanged")
        finally:
            irq.LOADSEG = saved
        saved, emit.DRIVER_SEG = emit.DRIVER_SEG, {**emit.DRIVER_SEG, "PLANT.DRV": 0x8040}
        try:
            if irq.cache_extra() == extra:
                bad.append("cache: a changed driver segment (modules.csv driver_seg) left the key unchanged")
        finally:
            emit.DRIVER_SEG = saved
        prog = emit.Program(cfg.build(), sync={})
        before = irqcache.program_digest(irqcache.View(prog))
        n = next(iter(prog.succ))
        prog.succ[n] = list(prog.succ[n]) + [("PLANT", 0)]
        if irqcache.program_digest(irqcache.View(prog)) == before:
            bad.append("cache: a changed program edge left the program digest unchanged")
        try:
            irqcache.View(prog).compute_rows
            bad.append("cache: the proof's program view exposes an attribute the key leaves out")
        except AttributeError:
            pass
        code = irqcache.code_digest(irq)
        digest = irqcache.program_digest(irqcache.View(prog))
        e = sorted(irq.handler_entries())[0]
        irqcache.store(e, code, digest, extra, ["irq-bounds.csv"], {"mem": {("A", 0, 1, "r"): {"S"}}})
        got = irqcache.load(e, code, digest, extra)
        got["mem"][("PLANT", 0, 1, "w")] = {"PLANT+00000"}     # a consumer's change
        if irqcache.load(e, code, digest, extra) != {"mem": {("A", 0, 1, "r"): {"S"}}}:
            bad.append("cache: a consumer's change to a loaded entry reached the next load")
        for f in cache.glob("*.pickle"):
            f.unlink()

        def fails(*_):
            raise RuntimeError("plant: the handler run fails")
        saved_run, irq.Handler.run = irq.Handler.run, fails
        jobs_env = os.environ.get("AMIGA_JOBS")
        os.environ["AMIGA_JOBS"] = "1"          # the runs here, where the plant is
        try:
            irq.footprints(prog, [e], True)
            bad.append("cache: a failing handler run did not fail the proof")
        except RuntimeError:
            pass
        finally:
            irq.Handler.run = saved_run
            if jobs_env is None:
                os.environ.pop("AMIGA_JOBS")
            else:
                os.environ["AMIGA_JOBS"] = jobs_env
        if list(cache.glob("*.pickle")):
            bad.append("cache: a failing handler run stored an entry")
    finally:
        os.chdir(cwd)
        sys.path.remove(str(w))
        for m in [m for m in sys.modules if m == "translator" or m.startswith("translator.")]:
            del sys.modules[m]
    return bad


CALLEE_SHARED = r"""
from types import SimpleNamespace as NS
from translator import compute
M = "M"
n = (M, 0x00)
# the row: 00 calls A (10), 01 calls B (20), 02 returns; A and B each loop on their entry;
# 80, outside the row, calls B too
succ = {(M, 0x00): [(M, 0x10)], (M, 0x01): [(M, 0x20)], (M, 0x02): ["ret"],
        (M, 0x10): [(M, 0x11)], (M, 0x11): [(M, 0x10), (M, 0x12)], (M, 0x12): ["ret"],
        (M, 0x20): [(M, 0x21)], (M, 0x21): [(M, 0x20), (M, 0x22)], (M, 0x22): ["ret"],
        (M, 0x80): [(M, 0x20)], (M, 0x81): ["ret"]}
call_site = {(M, 0x00): (M, 0x01), (M, 0x01): (M, 0x02), (M, 0x80): (M, 0x81)}
body = {(M, o) for o in (0x00, 0x01, 0x10, 0x11, 0x12, 0x20, 0x21, 0x22)}
fake = NS(succ=succ, call_site=call_site, compute_entries={})
print(sorted(o for _, o in compute.callee_shared(fake, n, body, compute.predecessors(fake))))
"""


def callee_shared_check(work: Path) -> list[str]:
    """compute.callee_shared (both lineages: compute-dropped.csv's `shared` column) finds a
    compute row's callee nodes that code outside the row also calls: a row calling a private
    loop (A) and a shared one (B) shares only B's nodes."""
    r = subprocess.run([sys.executable, "-c", CALLEE_SHARED], cwd=work, capture_output=True, text=True,
                       env={**os.environ, "X86TR_PORT": str(work)})
    want = "[32, 33, 34]"
    if r.returncode or r.stdout.strip() != want:
        return [f"callee_shared: {r.stdout.strip() or r.stderr.strip()[-300:]}, want {want}"]
    print("compute callees: a callee also called from outside the row is marked shared")
    return []


UNIT_PADS = r"""
import os, struct, subprocess, sys, tempfile
from collections import Counter
from pathlib import Path
from translator import emit, gen    # lineage_b's, by the port's VARIANTS
emit.UNITS = True
A = emit.ALIGN
# two module files with aligned labels, a third without: each file's pads land its labels on
# their residues in its own section, and only its own pads move them. a1 (offset 2, wants 0)
# needs a pad, which moves a2 off its residue (a second); b1 (offset 4, wants 0) needs none,
# but taken after a1 with one shift across files it would get one; b2 (offset 6) needs one.
# B, assembled after A, imports a2: its undefined entry must not stand for a2's offset
texts = {
    "A.s": ["\tnop", A + "0 a1", "a1:\tnop", "\tnop", A + "2 a2", "a2:\tnop", "\trts"],
    "B.s": ["\tnop", "\tnop", A + "0 b1", "b1:\tnop", A + "0 b2", "b2:\tnop", "\trts", "\tdc.l\ta2"],
    "C.s": ["c0:\tnop", "\trts"],
    "support.s": ["\trts"],
    "program.s": ["\tsection\t.text,code", "\trts"],
}
files = ["A.s", "B.s", "C.s", "support.s"]
gen.unit_heads(texts, files, {})
gen.pad(texts, Counter())
if os.environ.get("PLANT"):
    for f in files:
        texts[f] = [x for x in texts[f] if x != "\tcnop\t0,4"]
want = {"A.s": {"a1": 0, "a2": 2}, "B.s": {"b1": 0, "b2": 0}}
out = []
with tempfile.TemporaryDirectory() as tmp:
    for f in ("A.s", "B.s", "C.s"):
        (Path(tmp) / f).write_text("\n".join(texts[f]) + "\n")
        subprocess.run([gen.VASM, "-quiet", "-m68020", "-Felf", "-x", "-nowarn=62", "-o", "u.o", f],
                       cwd=tmp, check=True)
        e = (Path(tmp) / "u.o").read_bytes()
        shoff, = struct.unpack(">I", e[32:36])
        sz, n, stri = struct.unpack(">HHH", e[46:52])
        secs = [struct.unpack(">10I", e[shoff + k * sz:shoff + k * sz + 40]) for k in range(n)]
        st = secs[stri][4]
        align = [s[8] for s in secs if e[st + s[0]:e.index(b"\0", st + s[0])].startswith(b".text")]
        sym = gen.symbols(e)
        bad = {l: sym[l] % 4 for l, r in want.get(f, {}).items() if sym[l] % 4 != r}
        pads = sum(int(x.split("\t")[2]) for x in texts[f] if x.startswith("\tds.b\t"))
        out.append(f"{f} align {align} pads {pads} {'off ' + repr(bad) if bad else 'ok'}")
print("; ".join(out))
"""


def unit_pads_check(work: Path, plant: bool = False) -> list[str]:
    """assembly_units (lineage_b gen.pad, unit_heads): with each file its own unit, the
    alignment pads are sized file by file from offsets in the file's own section, and a file
    with aligned labels gets a 4-aligned section (vasm's code sections are 2-aligned), so the
    link keeps every residue. Two files with aligned labels and one without; planted, the
    section alignment is dropped and the check must see it."""
    lb = work.parent / f"{work.name}-lineage-b"     # the lineage's modules, nothing generated
    if not lb.exists():
        shutil.copytree(work, lb, ignore=shutil.ignore_patterns("__pycache__", "build"))
        with open(lb / "port/__init__.py", "a") as f:
            f.write('\nVARIANTS = {"lineage_b": ("cfg", "emit", "gen", "lower", "smc")}\n')
    r = subprocess.run([sys.executable, "-c", UNIT_PADS], cwd=lb, capture_output=True, text=True,
                       env={**os.environ, "X86TR_PORT": str(lb), **({"PLANT": "1"} if plant else {})})
    want = "A.s align [4] pads 4 ok; B.s align [4] pads 2 ok; C.s align [2] pads 0 ok"
    got = r.stdout.strip() or r.stderr.strip()[-400:]
    if plant:
        if r.returncode == 0 and got == want:
            return ["plant: unit pads with the section alignment dropped passed"]
        return []
    if r.returncode or got != want:
        return [f"unit pads: {got}, want {want}"]
    print("unit pads: aligned labels on their residues file by file, their sections 4-aligned")
    return []


def main(argv: list[str]) -> int:
    keep = "--keep" in argv
    (ROOT / "tmp").mkdir(exist_ok=True)
    base = Path(tempfile.mkdtemp(prefix="x86-testport-", dir=ROOT / "tmp"))
    bad = []
    try:
        work = export(base, "tp")
        r = gen(work)
        if r.returncode:
            print(r.stdout[-3000:], r.stderr[-3000:])
            bad.append("make gen of the test port failed")
        else:
            bad += check_outputs(work)
            bad += assemble(work)
            diffs, cases = blocks(work)
            bad += diffs
            print(f"blocks: {len(SEEDS)} blocks, {cases} cases on Unicorn x86-16 and 68020")
            planted, _ = blocks(work, plant_drop=True)
            if not planted:
                bad.append("plant: a 68k block with its last store dropped passed the differential")
            diffs, cases = guest_calls(work)
            bad += diffs
            print(f"guest calls: {len(GUEST_CALLS)} entries, {cases} cases on Unicorn x86-16 and 68020")
            planted, _ = guest_calls(work, plant=True)
            bad += planted
            bad += freshness(work)
            bad += callee_shared_check(work)
            bad += bp_const_check(work)
            bad += bp_const_check(work, plant=True)
            bad += unit_pads_check(work)
            bad += unit_pads_check(work, plant=True)
        # the other side of every transitional variant, with the es-guard EMS model
        w = export(base, "other")
        (w / "annotations/guest-calls.csv").unlink()     # refused under es-guard (plant below)
        with open(w / "port/__init__.py", "a") as f:
            f.write(f"\nOPTIONS = dict(OPTIONS, ems=\"es-guard\")\nVARIANTS = {other_variants()!r}\n")
        r = gen(w)
        if r.returncode:
            print(r.stdout[-3000:], r.stderr[-3000:])
            bad.append("make gen of the test port with the other variants failed")
        else:
            bad += [f"other variants: {x}" for x in check_outputs(w, exact=False) + assemble(w)]
            diffs, cases = blocks(w)
            bad += [f"other variants: {x}" for x in diffs]
            print(f"other variants: {len(SEEDS)} blocks, {cases} cases")
        bad += cache_checks(base)
        # plants of the proof's precision: each must fail the footprint check of its rows
        # (the narrowing on the wrong edge of JS/JNS; an option off; the word table or the load bound
        # gone; widening without the index steps; no memory-fact narrowing; unknown bytes
        # joined as a pair, not X; `dec R; jne` loops with calls or over DX not unrolled)
        for plant, rows in (("narrowjs", ("0x0020,0x0024", "0x0028,0x002c")),
                            ("nocallfacts", ("0x006a,0x006a", "0x0073,0x0073")),
                            ("nofactpaths", ("0x01a0,0x01a0",)),
                            ("nosignedbytes", ("0x0084,0x0184",)),
                            ("nowordtable", ("0x0050,0x0053",)),
                            ("noloadbound", ("0x01d0,0x01d5",)),
                            ("noindexends", ("0x0400,0x05ff",)),
                            ("nofactnarrow", ("0x0210,0x0218",)),
                            ("joinx", ("0x0700,0x072f",)),
                            ("nodeccalls", ("0x0800,0x0801",)),
                            ("noentrybound", ("0x0900,0x090a", "cuts a path", "entry bound cuts")),
                            ("nogap", ("0x0a80,0x0a9f",))):
            w = export(base, f"plant-{plant}", plant)
            r = gen(w, plant)
            failed = [x for x in check_outputs(w) if any(k in x for k in rows)]
            if len(failed) != len(rows):
                bad.append(f"plant {plant}: the footprint check did not fail on its rows "
                           f"(rc {r.returncode}, {failed})")
        # plants that must stop generation
        for name, plant, want in (("push186", "push186", "80186 form under the 8086 CPU option"),
                                  ("noversion", "noversion", "port.VERSION"),
                                  ("badvariant", "badvariant", "unknown variant"),
                                  ("badlineage", "badlineage", "no lineage_b module"),
                                  ("thunks", "thunks", "implemented by lineage_b"),
                                  ("plink", "plink", "implemented by lineage_b"),
                                  ("noreturn", "noreturn", "start inside"),
                                  ("nohook", "nohook", "indirect call"),
                                  ("hookport", "hookport", "not in PORTS"),
                                  ("nodead", "nodead", "(interrupted state) to 0020"),
                                  ("deadreader", "deadreader", "not a listed reader"),
                                  ("deadspan", "deadspan", "outside its irq-dead-stores.csv span"),
                                  ("deadbound", "deadbound", "meets the dead-store span"),
                                  ("loadsite", "loadsite", "TP.EXE+000F8 is no handler load"),
                                  ("entrymid", "entrymid", "TP.EXE+00154 is no decoded instruction start"),
                                  ("noexcept", "noexcept", "into bounded 0020:01F0"),
                                  ("badexcept", "badexcept", "except 0x04: not a 8-bit value outside 0..8"),
                                  ("gcnotcall", "", "TP.EXE+0x00047: mov is not a direct call"),
                                  ("gcname", "", "name 'fill_near' is not a unique identifier"),
                                  ("gcems", "", "guest calls under ems=\"es-guard\""),
                                  ("noannotation", "", "a required annotation file is missing"),
                                  ("nowriters", "", "no column 'writers' (its columns: module, first, last, kind, form)")):
            w = export(base, f"plant-{name}", plant)
            calls = w / "annotations/guest-calls.csv"
            if name == "gcnotcall":     # a guest call at an instruction that is no call
                calls.write_text(calls.read_text() + "plain,TP.EXE,0x00047,the plant\n")
            if name == "gcname":        # two entries of one name
                calls.write_text(calls.read_text() + "fill_near,TP.EXE,0x00033,the plant\n")
            if name == "gcems":
                with open(w / "port/__init__.py", "a") as f:
                    f.write('\nOPTIONS = dict(OPTIONS, ems="es-guard")\n')
            if name == "noannotation":
                (w / "annotations/modules.csv").unlink()
            if name == "nowriters":     # a data byte listed, without the writers column
                (w / "annotations/self-modifying.csv").write_text(
                    "module,first,last,kind,form\nTP.EXE,0x00200,0x00200,list,\n")
            r = gen(w, plant)
            if r.returncode == 0 or want not in r.stdout + r.stderr:
                bad.append(f"plant {name}: generation did not stop with '{want}' (rc {r.returncode})")
    finally:
        if not keep:
            shutil.rmtree(base, ignore_errors=True)
    for b in bad:
        print(b)
    print(f"x86 translator test port: {'FAIL' if bad else 'ok'} ({len(bad)} problems)"
          + (f"; kept {base}" if keep else ""))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
