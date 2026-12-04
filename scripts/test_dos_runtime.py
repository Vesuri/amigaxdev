#!/usr/bin/env python3
"""Host unit tests of the canonical DOS runtime (share/dos-runtime):

    python3 scripts/test_dos_runtime.py [--sabotage] [--keep]

The tree's C modules, audio/fm_paula.c and scripts/test_dos_runtime.c (a host platform, the generated
program's symbols stubbed, one function per test) are built with the host cc against the
example port's profile (share/dos-runtime/example-port: no EMS, chained mode 13h, no
pointer, no DSP, the AdLib at 388h, PIT latches on any channel, the gameport counted with
IF set). Each test runs in its own process in an empty game directory:

- exec: the MZ's EXEC, relocation, registers, PSP and MCB chain;
- pit: channel 0 reprogrammed, the counter latch of channels 0 and 2 read low then high;
- irq0: the game's IRQ0 handler, the tick ring counted through a long service, the BIOS tick
  advanced only by the handler's chain (INT 1Ah reads it), the BIOS's own vector;
- kbc: IRQ 1's byte for the game's INT 09h, the 61h acknowledge, the LED command;
- gameport: the read counts with IF clear; with IF set the reads numbered and a tick
  delivered at a given read, which drops the sample;
- opl: the OPL2 status and timers at 388h/389h;
- dac: 3C8h/3C9h writes, 3C7h/3C9h reads, an unchanged rewrite no change;
- chained: chained mode 13h presents only the changed 32-pixel groups, pixels in order;
- frame: the capped mouse poll with nothing drawn since the last returns at once;
- files: INT 21h open, read (stored four bytes at a time), seek, close, 43h, 44h IOCTL 00h,
  47h and 19h on a temp dir; "." and ".." components, the time stamp's SS:SP, the device
  handles' reference counts;
- memory: INT 21h 4Ah, 48h, 49h over the MCB chain, errors 8 and 9;
- int20: INT 20h terminates;
- fmfx: audio/fm_paula.c's effect render of nine additive channels at full level, each
  channel's output shifted so that the 16-bit mix holds them.

The profile also compiles (-Werror) in variants: the example as a sync build, with the
planar VGA and the pointer, with EMS, the DSP and the other options, and a missing option
name must fail. --sabotage plants faults in a copy of the tree, each of which must make
its test fail. Builds and plants run within $AMIGA_JOBS at nice 10.
"""

from __future__ import annotations

import os
import re
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TREE = ROOT / "share/dos-runtime"
HARNESS = ROOT / "scripts/test_dos_runtime.c"
CC = os.environ.get("CC", "cc")
CFLAGS = ["-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror"]
JOBS = max(1, int(os.environ.get("AMIGA_JOBS") or (os.cpu_count() or 2) // 2))
TESTS = ("exec", "pit", "irq0", "kbc", "gameport", "opl", "dac", "chained", "frame", "files",
         "memory", "int20", "fmfx")

# (file in the tree, old, new, the test that must fail)
PLANTS = [
    ("machine.c", "        wr16(a, rd16(a) + load);\n", "        wr16(a, rd16(a));\n", "exec"),
    ("ports.c", "#if !RT_PIT_LATCH_ANY\n", "#if 1\n", "pit"),
    ("ports.c", "(access == 3 && pit_latch_left[ch] == 1)", "(access == 3 && pit_latch_left[ch] == 2)",
     "pit"),
    ("machine.c", "        if (vector == 8 && guest_vector(vector)) {\n            irq_settle();",
     "        if (vector == 8 && guest_vector(vector)) {\n            bios_tick();\n            irq_settle();",
     "irq0"),
    ("machine.c", "        --rt_irq_more[slot];\n", "        rt_irq_more[slot] = 0;\n", "irq0"),
    ("ports.c", "        kbc_led = 0;\n    } else if (v == 0xed)", "        kbc_led = 1;\n    } else if (v == 0xed)",
     "kbc"),
    ("ports.c", "return (uint8_t)((port61 & 0x0f) | 0x20);", "return (uint8_t)(port61 & 0x0f);", "kbc"),
    ("ports.c", "if (++rt_joystick_reads == rt_joystick_tick_read)",
     "if (rt_joystick_reads++ == rt_joystick_tick_read)", "gameport"),
    ("ports.c", "(joystick_reads <= joystick_latch[0])", "(joystick_reads < joystick_latch[0])", "gameport"),
    ("ports.c", "v |= (uint8_t)(0x80 | 0x40 >> k);", "v |= (uint8_t)(0x40 >> k);", "opl"),
    ("port.h", "#define RT_OPL_BASE (RT_OPL_ADLIB ? 0x388 : 0x228)",
     "#define RT_OPL_BASE (RT_OPL_ADLIB ? 0x228 : 0x388)", "opl"),
    ("video.c", "    if (*e != (v & 0x3f)) {", "    if (1) {", "dac"),
    ("video.c", "dac_component];\n    if (++dac_component == 3) {", "dac_component];\n    if (++dac_component == 2) {",
     "dac"),
    ("video.c", "            differ |= *h ^ v;\n", "            differ |= 0;\n", "chained"),
    ("video.c", "uint32_t v = __builtin_bswap32(*s++);", "uint32_t v = *s++;", "chained"),
    ("dos.c", "(int32_t)((uint32_t)rt_r.cx << 16 | rt_r.dx), AL(rt_r.ax));",
     "(int32_t)((uint32_t)rt_r.cx << 16 | rt_r.dx), 0);", "files"),
    ("dos.c", "*(rt_u32 *)end = __builtin_bswap32(*(const rt_u32 *)s);", "*(rt_u32 *)end = *(const rt_u32 *)s;",
     "files"),
    ("dos.c", "            a += up + (end != 0);\n", "            a += up;\n", "files"),
    ("dos.c", "(uint16_t)(rt_r.sp - 6 - 6 - 18));", "(uint16_t)(rt_r.sp - 6 - 18));", "files"),
    ("dos.c", "SET_AL(rt_r.ax, device_refs[sft]--);", "SET_AL(rt_r.ax, device_refs[sft]);", "files"),
    ("machine.c", "RT_PUT32(rt_guest - a - 3, (uint32_t)cs << 16 | ip);",
     "RT_PUT32(rt_guest - a - 3, (uint32_t)ip << 16 | cs);", "irq0"),
    ("video.c", "    uint8_t ends = drawn;\n", "    uint8_t ends = 1;\n", "frame"),
    ("audio/fm_paula.c", "    osh = (uint8_t)FX_SHIFT(channels);\n", "    osh = 0;\n", "fmfx"),
    ("dos.c", "rd8(DOS_SDA + 0x16)); break;", "rd8(DOS_SDA + 0x17)); break;", "files"),
    ("dos.c", "    wr16(lin(seg - 1, 1), 0);\n    set_cf(0);", "    wr16(lin(seg - 1, 1), 1);\n    set_cf(0);",
     "memory"),
    ("dos.c", "wr16(m + 3, rd16(m + 3) + rd16(next + 3) + 1);", "wr16(m + 3, rd16(m + 3) + rd16(next + 3));",
     "memory"),
    ("machine.c", "        plat_exit(0);\n#endif\n#if RT_INT02_IRET", "        plat_exit(1);\n#endif\n#if RT_INT02_IRET",
     "int20"),
]

# Profile variants: (name, extra cc flags, {option: value} over the example's port_config.h,
# lines appended, whether it must compile)
POINTER = ["#define RT_POINTER_TRANSPARENT 0xfd", "#define RT_POINTER_FILL 0xfe",
           "#define RT_POINTER_X_LIMIT 0x7f", "#define RT_POINTER_Y_LIMIT 0x7f"]
VARIANTS = [
    ("example", [], {}, [], True),
    ("example sync", ["-DPORT_SYNC"], {}, [], True),
    ("planar, pointer, mouse poll, CRTC start", [],
     {"RT_VIDEO_PLANAR": "1", "RT_POINTER_SPRITE": "1", "RT_FRAME_MOUSE_POLL": "1",
      "RT_FRAME_CRTC_START": "1"}, POINTER, True),
    ("EMS, DSP and the other options", [],
     {"RT_EMS": "1", "RT_DOS_EMM_DEVICE": "1", "RT_DEV_DSP": "1", "RT_OPL_ADLIB": "0",
      "RT_DEV_SLAVE_PIC": "1", "RT_DOS_DISK_FREE": "1", "RT_DOS_MAKE_DIR": "1",
      "RT_DOS_WRITE_STRING": "1", "RT_INT02_IRET": "1", "RT_PIT_LATCH_ANY": "0",
      "RT_GAMEPORT_TICKED": "0", "RT_INT20_EXIT": "0", "RT_DOS_GET_DRIVE": "0",
      "RT_DOS_FREE_MEM": "0"},
     ["#define RT_EMS_PAGES 0x0040u", "#define RT_EMS_DRIVER_SEG 0xc400", "#define RT_PIC_MASK2 0x2c",
      "#define RT_DRIVE_FREE_CLUSTERS 0xf000"], True),
    ("the EMS model with guards and the fast INT 67h, the window present", [],
     {"RT_EMS": "1", "RT_DOS_EMM_DEVICE": "1", "RT_INT67_FAST": "1", "RT_EMS_GUARDS": "1",
      "RT_EMS_V4_CALLS": "1", "RT_KEY_WAITS": "1", "RT_OPL_CAPTURE": "1", "RT_DEV_DSP": "1",
      "RT_PRESENT_WINDOW": "1", "RT_POINTER_SPRITE": "1", "RT_FRAME_MOUSE_POLL": "1"},
     ["#define RT_EMS_PAGES 0x0040u", "#define RT_EMS_DRIVER_SEG 0xc400",
      "#define RT_EMS_STORE_PAGES 16"] + POINTER, True),
    ("the improvements off", [],
     {"RT_DEV_VGA": "0", "RT_FRAME_DRAWN": "0", "RT_VIDEO_IO_FLUSH": "0", "RT_VIDEO_QUERIES": "0",
      "RT_IRQ_COUNTED": "0", "RT_DSP_OWED": "0", "RT_KEY_DRAIN_GUARD": "0", "RT_PUSH_FRAME_SPAN": "0",
      "RT_DOS_DEVICE_REFS": "0", "RT_DOS_STAMP_SP": "0", "RT_DOS_DOT_PATHS": "0",
      "RT_DOS_READ_WORDS": "0", "RT_DOS_FIND_DIRS": "0", "FM_EFFECT_FIXES": "0",
      "FM_STATICS_ALIGNED": "0"}, [], True),
    ("no devices", [],
     {"RT_DEV_KBC": "0", "RT_IRQ1_GUEST": "0", "RT_DEV_PORT61": "0", "RT_DEV_GAMEPORT": "0",
      "RT_GAMEPORT_TICKED": "0", "RT_DEV_OPL_TIMERS": "0"}, [], True),
    ("a missing option name", [], {"RT_GAMEPORT_TICKED": None}, [], False),
    ("an option without its constant", [], {"RT_EMS": "1"}, [], False),
]


def run(cmd: list[str], **kw) -> subprocess.CompletedProcess:
    return subprocess.run(["nice", "-n", "10"] + cmd, capture_output=True, text=True, **kw)


def port_config(overrides: dict, extra: list[str]) -> str:
    text = (TREE / "example-port/port_config.h").read_text()
    for name, value in overrides.items():
        pat = re.compile(rf"^#define {name} \S+.*$", re.M)
        assert len(pat.findall(text)) == 1, name
        text = pat.sub("" if value is None else f"#define {name} {value}", text)
    if extra:
        text = text.replace("\n#endif\n", "\n" + "\n".join(extra) + "\n#endif\n")
    return text


def compile_variant(work: Path, variant) -> str | None:
    name, flags, overrides, extra, ok = variant
    port = work / ("variant-" + re.sub(r"\W+", "-", name))
    shutil.copytree(TREE / "example-port", port)
    (port / "port_config.h").write_text(port_config(overrides, extra))
    errors = []
    for c in sorted(TREE.glob("*.c")) + [TREE / "audio/fm_paula.c"]:
        r = run([CC] + CFLAGS + flags + ["-fsyntax-only", f"-I{port}", f"-I{TREE}", f"-I{TREE / 'audio'}",
                 str(c)])
        if r.returncode:
            errors.append(f"{c.name}: {r.stderr.strip().splitlines()[0] if r.stderr.strip() else 'failed'}")
    if ok and errors:
        return f"profile {name}: does not compile: {errors[0]}"
    if not ok and not errors:
        return f"profile {name}: compiled, but must fail"
    return None


def build(tree: Path, out: Path) -> str | None:
    r = run([CC] + CFLAGS + [f"-I{tree / 'example-port'}", f"-I{tree}", f"-I{tree / 'audio'}"] +
            [str(c) for c in sorted(tree.glob("*.c"))] + [str(tree / "audio/fm_paula.c"), str(HARNESS), "-o",
                                                          str(out)])
    return None if r.returncode == 0 else r.stderr


def run_test(binary: Path, name: str, work: Path) -> subprocess.CompletedProcess:
    game = Path(tempfile.mkdtemp(prefix=f"game-{name}-", dir=work))
    return run([str(binary), name], cwd=game, timeout=60)


def plant(work: Path, k: int, p) -> str | None:
    file, old, new, test = p
    tree = work / f"plant{k}"
    shutil.copytree(TREE, tree)
    src = (tree / file).read_text()
    if src.count(old) != 1:
        return f"plant {k} ({file}): the text to replace occurs {src.count(old)} times"
    (tree / file).write_text(src.replace(old, new))
    binary = tree / "t"
    err = build(tree, binary)
    if err:
        return f"plant {k} ({file}, {test}): does not build: {err.strip().splitlines()[0]}"
    r = run_test(binary, test, work)
    if r.returncode == 0:
        return f"plant {k} ({file}, {test}): not caught"
    return None


def main(argv: list[str]) -> int:
    sabotage, keep = "--sabotage" in argv, "--keep" in argv
    work = Path(tempfile.mkdtemp(prefix="dos-runtime-test-"))
    failed = []
    try:
        binary = work / "t"
        err = build(TREE, binary)
        if err:
            print(err)
            return 1
        listed = run([str(binary)]).stdout.split()
        if tuple(listed) != TESTS:
            failed.append(f"the harness lists {listed}, the script {list(TESTS)}")
        with ThreadPoolExecutor(JOBS) as pool:
            results = list(pool.map(lambda n: (n, run_test(binary, n, work)), TESTS))
            for name, r in results:
                if r.returncode:
                    failed.append(f"{name}: {(r.stdout + r.stderr).strip()}")
                else:
                    print(r.stdout.strip())
            for msg in pool.map(lambda v: compile_variant(work, v), VARIANTS):
                if msg:
                    failed.append(msg)
            print(f"profiles: {len(VARIANTS)} variants compiled or refused as they must")
            if sabotage:
                caught = list(pool.map(lambda kp: plant(work, *kp), enumerate(PLANTS)))
                failed += [m for m in caught if m]
                print(f"plants: {sum(m is None for m in caught)} of {len(PLANTS)} caught")
    finally:
        if keep:
            print(f"kept {work}")
        else:
            shutil.rmtree(work, ignore_errors=True)
    for f in failed:
        print("FAIL", f)
    print(f"DOS runtime tests: {'FAILED' if failed else 'passed'}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
