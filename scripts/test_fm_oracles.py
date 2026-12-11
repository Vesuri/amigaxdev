#!/usr/bin/env python3
"""The shared FM re-hoster (share/dos-runtime/audio/fm_paula.c) against independent oracles, on
synthetic patches, each compiled from the canonical source with the example port's options:

- render: every loop sample from the OPL ROMs' closed forms (operators, waveforms, feedback,
  additive levels), the operator over the whole attenuation range, the output's bounds;
- phase: loops keep the synthesis phase across level changes, wrap endpoints included;
- envelope: four voices' commanded timbre within 0.375 dB of the injected attenuation;
- allocation: spare capacity used, continuing notes never moved or restarted, key-ons restart
  only their voice, sample-owned channels and reserved voices never taken, silence;
- cache: loop_for's placement (first free run on the page grid, LRU eviction of earlier fields,
  first empty slot) against a model, on random traffic;
- quality: low notes at 8363 Hz or more, loop selection without overflow, loop joins in phase,
  NTSC pitch and envelope speed equal to PAL.

With --sabotage each also runs its plants (the source damaged by string replacement), each of
which must fail it. Level and pitch against Nuked OPL on real traces: tools/fm-check.
"""
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os

HERE = Path(__file__).resolve().parent / "fm_oracles"
TESTS = ("render", "phase", "envelope", "allocation", "cache", "quality")


def run(name: str, sabotage: bool) -> tuple[str, int, str]:
    cmd = ["nice", "-n", "10", sys.executable, f"test_fm_{name}.py"] + (["--sabotage"] if sabotage else [])
    r = subprocess.run(cmd, cwd=HERE, capture_output=True, text=True)
    return name, r.returncode, (r.stdout + r.stderr).strip()


def main(argv: list[str]) -> int:
    sabotage = "--sabotage" in argv
    jobs = int(os.environ.get("AMIGA_JOBS", "4"))
    failed = 0
    modes = [False, True] if sabotage else [False]
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        for name, code, out in pool.map(lambda a: run(*a), [(t, m) for m in modes for t in TESTS]):
            lines = out.splitlines()
            if code:
                failed += 1
                print(f"FAIL {name}:\n  " + "\n  ".join(lines[-6:]))
            elif any(l.startswith("caught") for l in lines):
                print(f"{name}: {sum(l.startswith('caught') for l in lines)} plants caught")
            else:
                print(lines[-1] if lines else name)
    print("FM oracles: " + ("FAILED" if failed else "passed"))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
