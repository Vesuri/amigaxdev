#!/usr/bin/env python3
"""Kalms c2p adapters on a 68030 (Musashi, manifest/git.tsv): KalmsC2PRectReversed's output is
KalmsC2PRect's bit for bit on the same pixels held reversed (pixel i at view[-1 - i]), for
every 32-pixel width at the left and right edges and several heights, the memory around
each rectangle untouched; c2p1x1_8_c5_030_2_rev.s is make_reversed.py's output. Plants: the
reversed kernel without one of its exchanges, and with the 16-bit stage unchanged, must fail.

    test_kalms_c2p.py           needs vasmm68k_mot (~/.local or PATH), m68k-amiga-elf-gcc, cc
"""
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
KALMS = REPO / "share/kalms-c2p"
TMP = REPO / "tmp"
HOME = Path.home()
GCC = os.environ.get("M68K_CC", str(HOME / ".local/opt/bin/m68k-amiga-elf-gcc"))
VASM = shutil.which("vasmm68k_mot") or str(HOME / ".local/vasmm68k_mot")
NDK = Path(os.environ.get("AMIGA_SHARE", HOME / ".local/share/amiga")) / "ndk/Include_I"
sys.path.insert(0, str(KALMS))
import make_reversed  # noqa: E402

RUNNER = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "m68k.h"
#define MEM (16u << 20)
static uint8_t mem[MEM];
static int done, fails;
unsigned int m68k_read_memory_8(unsigned int a) { return mem[a & (MEM - 1)]; }
unsigned int m68k_read_memory_16(unsigned int a) { a &= MEM - 1; return mem[a] << 8 | mem[a + 1]; }
unsigned int m68k_read_memory_32(unsigned int a) { return m68k_read_memory_16(a) << 16 | m68k_read_memory_16(a + 2); }
void m68k_write_memory_8(unsigned int a, unsigned int v) { mem[a & (MEM - 1)] = (uint8_t)v; }
void m68k_write_memory_16(unsigned int a, unsigned int v) { a &= MEM - 1; mem[a] = (uint8_t)(v >> 8); mem[a + 1] = (uint8_t)v; }
void m68k_write_memory_32(unsigned int a, unsigned int v) {
    if (a == 0xfff004) { done = 1; return; }
    if (a == 0xfff008) { printf("%08x\n", v); return; }
    m68k_write_memory_16(a, v >> 16); m68k_write_memory_16(a + 2, v & 0xffff);
}
unsigned int m68k_read_disassembler_8(unsigned int a) { return m68k_read_memory_8(a); }
unsigned int m68k_read_disassembler_16(unsigned int a) { return m68k_read_memory_16(a); }
unsigned int m68k_read_disassembler_32(unsigned int a) { return m68k_read_memory_32(a); }
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
int main(int argc, char **argv)
{
    FILE *f = fopen(argv[1], "rb"); long n; uint8_t *e; uint32_t ph, entry; int i, phn;
    unsigned long long steps = 0;
    if (!f) { perror(argv[1]); return 2; }
    fseek(f, 0, SEEK_END); n = ftell(f); rewind(f); e = malloc(n); fread(e, 1, n, f); fclose(f);
    entry = be32(e + 24); ph = be32(e + 28); phn = be16(e + 44);
    for (i = 0; i < phn; ++i) {
        const uint8_t *p = e + ph + 32 * i;
        if (be32(p) == 1) memcpy(mem + be32(p + 8), e + be32(p + 4), be32(p + 16));
    }
    mem[1] = 0xf0;
    mem[4] = entry >> 24; mem[5] = entry >> 16; mem[6] = entry >> 8; mem[7] = entry;
    m68k_init();
    m68k_set_cpu_type(M68K_CPU_TYPE_68030);
    m68k_pulse_reset();
    while (!done && steps++ < 4000000000ull) m68k_execute(100000);
    return done ? 0 : 3;
}
"""

DRIVER = r"""
#include <stdint.h>
void amigaxdevKalmsC2PRect(const uint8_t *s, uint8_t *d, uint32_t w, uint32_t rows);
void amigaxdevKalmsC2PRectReversed(const uint8_t *s, uint8_t *d, uint32_t w, uint32_t rows);
static uint8_t frame[64000 + 64], vbuf[64 + 64000 + 64];
static uint8_t out1[320 * 200 + 64], out2[320 * 200 + 64];
static void put(uint32_t v) { *(volatile uint32_t *)0xfff008 = v; }
static uint32_t rnd = 12345;
static uint32_t next(void) { rnd = rnd * 1103515245u + 12345u; return rnd >> 8; }
void _start(void)
{
    uint8_t *view = vbuf + 64 + 64000;              /* pixel i at view[-1 - i] */
    static const uint8_t ys[][2] = {{0, 200}, {5, 7}, {199, 1}, {100, 3}};
    uint32_t i, cases = 0, bad = 0;
    for (i = 0; i < 64000; ++i) { frame[i] = (uint8_t)next(); view[-1 - (int32_t)i] = frame[i]; }
    for (uint32_t i = 0; i < 64; ++i) { vbuf[i] = 0xa5; vbuf[64 + 64000 + i] = 0xa5; }
    for (uint16_t w = 32; w <= 320; w += 32)
        for (int edge = 0; edge < 2; ++edge)
            for (int k = 0; k < 4; ++k) {
                uint16_t x0 = edge ? 320 - w : 0, y0 = ys[k][0], h = ys[k][1];
                if (w != 320 && w != 32 && w != 160 && k == 0) continue;     /* full height: a few widths */
                for (i = 0; i < sizeof out1; ++i) out1[i] = out2[i] = (uint8_t)(i * 7);
                amigaxdevKalmsC2PRect(frame + y0 * 320 + x0, out1 + y0 * 320 + x0 / 8, w, h);
                amigaxdevKalmsC2PRectReversed(view - (y0 * 320 + x0), out2 + y0 * 320 + x0 / 8, w, h);
                for (i = 0; i < sizeof out1; ++i)
                    if (out1[i] != out2[i]) { ++bad; break; }
                ++cases;
            }
    for (i = 0; i < 64000; ++i)
        if (view[-1 - (int32_t)i] != frame[i]) { ++bad; break; }
    put(cases);
    put(bad);
    *(volatile uint32_t *)0xfff004 = 0;
    for (;;) ;
}
"""

DEFS = "C2P_SOURCE_STRIDE equ 320\nC2P_OUTPUT_STRIDE equ 320\nC2P_PLANE_STRIDE equ 40\nC2P_MAX_WIDTH equ 320\n"


def run(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, **kw)


def musashi(work: Path) -> Path:
    """The pinned Musashi checkout in tmp/, and a runner built from it."""
    row = next(l.split("\t") for l in (REPO / "manifest/git.tsv").read_text().splitlines()
               if l.startswith("musashi\t"))
    commit, url = row[1], row[2].strip()
    src = TMP / "musashi"
    if not (src / ".git").is_dir():
        if run(["git", "clone", "-q", "--filter=blob:none", url, str(src)]).returncode:
            sys.exit("test_kalms_c2p: cannot clone Musashi")
    if run(["git", "-C", str(src), "rev-parse", "HEAD"]).stdout.strip() != commit:
        run(["git", "-C", str(src), "fetch", "-q", "origin", commit])
        if run(["git", "-C", str(src), "checkout", "-q", "--detach", commit]).returncode:
            sys.exit(f"test_kalms_c2p: Musashi not at {commit}")
    build = work / "musashi"
    shutil.copytree(src, build, ignore=shutil.ignore_patterns(".git"))
    for cmd in (["cc", "-O2", "-o", "m68kmake", "m68kmake.c"], ["./m68kmake", ".", "m68k_in.c"]):
        r = run(cmd, cwd=build)
        if r.returncode:
            sys.exit(f"test_kalms_c2p: {' '.join(cmd)}: {r.stderr.strip()}")
    (build / "runner.c").write_text(RUNNER)
    r = run(["cc", "-O2", "-w", "-I.", "-o", "runner", "runner.c", "m68kcpu.c", "m68kops.c", "m68kdasm.c",
             "softfloat/softfloat.c", "-lm"], cwd=build)
    if r.returncode:
        sys.exit(f"test_kalms_c2p: runner: {r.stderr.strip()[:400]}")
    return build / "runner"


def build_and_run(work: Path, runner: Path, kernel: str, name: str) -> tuple[int, int] | str:
    d = work / name
    d.mkdir()
    (d / "c2p1x1_8_c5_030_2_rev.s").write_text(kernel)
    shutil.copy(KALMS / "c2p1x1_8_c5_030_2.s", d)
    objs = []
    for adapter in ("KalmsC2PRect.s", "KalmsC2PRectReversed.s"):
        full = d / ("full-" + adapter)
        full.write_text(DEFS + (KALMS / adapter).read_text())
        o = d / (adapter + ".o")
        r = run([VASM, "-quiet", "-Felf", "-m68030", f"-I{NDK}", f"-I{d}", "-o", str(o), str(full)])
        if r.returncode:
            return f"{adapter} does not assemble: {r.stdout.strip()[:300]} {r.stderr.strip()[:300]}"
        objs.append(str(o))
    (d / "drv.c").write_text(DRIVER)
    elf = d / "t.elf"
    r = run([GCC, "-m68020", "-O2", "-nostdlib", "-ffreestanding", "-w", "-Wl,-Ttext=0x10000",
             "-Wl,-e,_start", str(d / "drv.c"), *objs, "-o", str(elf)])
    if r.returncode:
        return f"driver does not link: {r.stderr.strip()[:300]}"
    r = run([str(runner), str(elf)], timeout=600)
    if r.returncode:
        return f"the run did not finish ({r.returncode})"
    vals = [int(v, 16) for v in r.stdout.split()]
    return vals[0], vals[1]


def main() -> int:
    for tool in (GCC, VASM):
        if not Path(tool).is_file():
            print(f"test_kalms_c2p: {tool} not found", file=sys.stderr)
            return 2
    fails = []
    want = make_reversed.reversed_kernel((KALMS / "c2p1x1_8_c5_030_2.s").read_text())
    if (KALMS / "c2p1x1_8_c5_030_2_rev.s").read_text() != want:
        fails.append("c2p1x1_8_c5_030_2_rev.s is not make_reversed.py's output")
    with tempfile.TemporaryDirectory(prefix="kalms-", dir=TMP if TMP.is_dir() else None) as w:
        work = Path(w)
        runner = musashi(work)
        res = build_and_run(work, runner, want, "real")
        if isinstance(res, str) or res[1] or res[0] < 40:
            fails.append(f"reversed output: {res if isinstance(res, str) else f'{res[1]} of {res[0]} cases differ'}")
        else:
            print(f"kalms c2p: reversed equals normal in {res[0]} rectangles")
        plants = [("an 8-bit stage's exchange left out", want.replace("\texg\td2,d3\n", "\n", 1)),
                  ("the 16-bit stage unchanged",
                   want.replace("\n".join(make_reversed.SWAP16_EXCHANGED[:5]).replace(
                       "c2p1x1_8_c5_030_2", "c2p1x1_8_c5_030_2_rev"),
                       "\n".join(make_reversed.SWAP16[:5]), 1))]
        for k, (what, text) in enumerate(plants):
            if text == want:
                fails.append(f"plant {k} ({what}): the text to replace is gone")
                continue
            res = build_and_run(work, runner, text, f"plant{k}")
            if not isinstance(res, str) and not res[1]:
                fails.append(f"plant {k} ({what}): not caught")
        print(f"plants: {len(plants)} tried")
    for f in fails:
        print("FAIL:", f)
    print("Kalms c2p tests:", "FAILED" if fails else "passed")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
