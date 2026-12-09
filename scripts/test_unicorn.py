"""Check a Unicorn library for the shared patches:

    python3 -I scripts/test_unicorn.py LIBUNICORN

The arm64 constant subtract-with-borrow fix: X and the source of SUBX are constants here,
so Unicorn's TCG folds the subtraction to sub2 with a constant low part.  Unpatched 2.1.4
encodes that as an invalid arm64 instruction and this process dies with SIGILL
(patches/unicorn-aarch64-addsub2.patch).

The code hooks' index (patches/unicorn-code-hook-index.patch): the hooks of one
instruction are called in the order they were added, ranges and single addresses mixed,
a hook a callback deletes is skipped at once, and hooks added or deleted between runs
take part; idle single-address hooks elsewhere cost a hooked instruction next to nothing
(2.1.4 walked every code hook at every hooked instruction, about 1.3 ns a hook).
"""

import ctypes as C
import sys
import time

ARCH_M68K, MODE_BIG_ENDIAN, CPU_M68K_M68020 = 7, 1 << 30, 2
CTL_WRITE_CPU_MODEL = 7 | (1 << 26) | (1 << 30)  # UC_CTL_WRITE(UC_CTL_CPU_MODEL, 1)
REG_D2 = 11
BASE = 0x10000
# sub.w #0,d0 (X = 0); moveq #76,d6; subx.w d6,d2; nop
CODE = bytes.fromhex("907c0000" "7c4c" "9546" "4e71")

uc = C.CDLL(sys.argv[1])
uc.uc_open.argtypes = [C.c_int, C.c_int, C.POINTER(C.c_void_p)]
uc.uc_ctl.argtypes = [C.c_void_p, C.c_int]
uc.uc_mem_map.argtypes = [C.c_void_p, C.c_uint64, C.c_size_t, C.c_uint32]
uc.uc_mem_write.argtypes = [C.c_void_p, C.c_uint64, C.c_char_p, C.c_size_t]
uc.uc_reg_write.argtypes = [C.c_void_p, C.c_int, C.c_void_p]
uc.uc_reg_read.argtypes = [C.c_void_p, C.c_int, C.c_void_p]
uc.uc_emu_start.argtypes = [C.c_void_p, C.c_uint64, C.c_uint64, C.c_uint64, C.c_size_t]
uc.uc_close.argtypes = [C.c_void_p]
# begin and end are fixed parameters; only instruction hooks pass more (the ...)
uc.uc_hook_add.argtypes = [C.c_void_p, C.POINTER(C.c_size_t), C.c_int, C.c_void_p, C.c_void_p,
                           C.c_uint64, C.c_uint64]
uc.uc_hook_del.argtypes = [C.c_void_p, C.c_size_t]
HOOK_CODE = 1 << 2
HOOKCODE = C.CFUNCTYPE(None, C.c_void_p, C.c_uint64, C.c_uint32, C.c_void_p)


def ok(err: int, what: str) -> None:
    if err:
        sys.exit(f"{what}: error {err}")


def engine(code: bytes) -> C.c_void_p:
    h = C.c_void_p()
    ok(uc.uc_open(ARCH_M68K, MODE_BIG_ENDIAN, C.byref(h)), "uc_open")
    ok(uc.uc_ctl(h, CTL_WRITE_CPU_MODEL, C.c_int(CPU_M68K_M68020)), "uc_ctl")
    ok(uc.uc_mem_map(h, BASE, 0x1000, 7), "uc_mem_map")
    ok(uc.uc_mem_write(h, BASE, code, len(code)), "uc_mem_write")
    return h


def hook(h: C.c_void_p, callback, tag: int, begin: int, end: int) -> int:
    hh = C.c_size_t()
    ok(uc.uc_hook_add(h, C.byref(hh), HOOK_CODE, C.cast(callback, C.c_void_p), C.c_void_p(tag),
                      begin, end), "uc_hook_add")
    return hh.value


h = engine(CODE)
d2 = C.c_uint32(0x1000)
ok(uc.uc_reg_write(h, REG_D2, C.byref(d2)), "uc_reg_write")
ok(uc.uc_emu_start(h, BASE, BASE + len(CODE) - 2, 0, 0), "uc_emu_start")
ok(uc.uc_reg_read(h, REG_D2, C.byref(d2)), "uc_reg_read")
if d2.value != 0x1000 - 76:
    sys.exit(f"subx.w: d2 = {d2.value:#x}, want {0x1000 - 76:#x}")

uc.uc_close(h)

# Hook order.  Four nops; every hook below covers the second one (AT) unless it says
# otherwise.  Tags: G everywhere (begin > end), R ranges, E single addresses, X elsewhere.
NOPS = bytes.fromhex("4e71" * 4)
AT = BASE + 2
calls: list = []
handles: dict = {}
delete_on: dict = {}  # a tag's callback deletes these hooks


@HOOKCODE
def record(_uc, address, _size, user):
    if address == AT:
        calls.append(NAMES[user])
        for name in delete_on.get(NAMES[user], ()):
            ok(uc.uc_hook_del(h, handles[name]), "uc_hook_del")


NAMES = [None, "G", "X1", "R1", "E1", "X2", "R2", "RX", "E2", "E3"]  # user_data 0 arrives as None
SPANS = {"G": (1, 0), "X1": (AT + 2, AT + 2), "R1": (BASE, BASE + 6), "E1": (AT, AT),
         "X2": (BASE, BASE), "R2": (AT, AT + 2), "RX": (AT + 2, BASE + 6), "E2": (AT, AT),
         "E3": (AT, AT)}


def order(names, delete=None, between=None):
    global h
    h = engine(NOPS)
    calls.clear(); handles.clear(); delete_on.clear(); delete_on.update(delete or {})
    for name in names:
        handles[name] = hook(h, record, NAMES.index(name), *SPANS[name])
    ok(uc.uc_emu_start(h, BASE, BASE + len(NOPS), 0, 0), "uc_emu_start")
    runs = [list(calls)]
    if between:
        calls.clear()
        between()
        ok(uc.uc_emu_start(h, BASE, BASE + len(NOPS), 0, 0), "uc_emu_start")
        runs.append(list(calls))
    uc.uc_close(h)
    return runs


def want(what, got, expected):
    if got != expected:
        sys.exit(f"code hooks, {what}: called {got}, want {expected}")


base = ["G", "X1", "R1", "E1", "X2", "R2", "RX", "E2"]
want("order", order(base)[0], ["G", "R1", "E1", "R2", "E2"])
want("a callback deletes a later hook", order(base, {"E1": ["E2"]})[0], ["G", "R1", "E1", "R2"])
want("a callback deletes a later range", order(base, {"E1": ["R2", "G"]})[0], ["G", "R1", "E1", "E2"])


def between_runs():
    ok(uc.uc_hook_del(h, handles["E1"]), "uc_hook_del")
    handles["E3"] = hook(h, record, NAMES.index("E3"), *SPANS["E3"])


want("hooks deleted and added between runs", order(base, between=between_runs),
     [["G", "R1", "E1", "R2", "E2"], ["G", "R1", "R2", "E2", "E3"]])

# Walk cost.  A loop of N iterations whose subq.l has a hook that calls a C function
# (libc's abs: a ctypes callback would cost more than the walk), beside IDLE
# single-address hooks on addresses the loop never runs.
#   move.l #N,d0; loop: subq.l #1,d0; bne.s loop; nop
N = 1_000_000
LOOP = bytes.fromhex("203c") + N.to_bytes(4, "big") + bytes.fromhex("5380" "66fc" "4e71")
LIBC_ABS = C.cast(C.CDLL(None).abs, C.c_void_p).value


def per_iteration(idle: int) -> float:
    best = float("inf")
    for _ in range(3):
        h = engine(LOOP)
        hook(h, LIBC_ABS, 1, BASE + 6, BASE + 6)
        for i in range(idle):
            hook(h, LIBC_ABS, 1, 0x100000 + 2 * i, 0x100000 + 2 * i)
        t = time.process_time()
        ok(uc.uc_emu_start(h, BASE, BASE + len(LOOP) - 2, 0, 0), "uc_emu_start")
        best = min(best, time.process_time() - t)
        uc.uc_close(h)
    return best / N


few, many = per_iteration(100), per_iteration(1700)
if many > 3 * few:
    sys.exit(f"code hooks: an iteration took {many * 1e9:.0f} ns beside 1,700 idle hooks, "
             f"{few * 1e9:.0f} ns beside 100: more than 3x, the hooks are walked")
