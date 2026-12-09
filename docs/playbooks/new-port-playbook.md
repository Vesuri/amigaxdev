# Playbook: porting a game from another platform to the Amiga

For an existing project, read only the section needed for the current task. Use the
[task index](../index.md) for focused references and shared helpers. Read §0 when
starting a new project; follow the complete workflow only when setting one up.

> `$ORIGINALS` below is the directory with the original game files the user supplies. It is
> never written into a repo.

> **For an agent starting a new port from an empty directory and the user's original files.**
> Follow the phases in order. Each ends with a gate; do not commit work of the next phase until
> it passes. Reuse the shared tools, runtime sources and framework (the [task index](../index.md)
> lists them) before writing your own.

The display/hardware layer of every port comes from the shared framework (§6). For an Amiga
original rebuilt from its disassembly, use the [WHDLoad playbook](new-game-playbook.md), not
this one.

Getting to a release means, in order:
1. an executable reference: the original running unattended under an emulator (§4);
2. a complete static map of the original's code and external surface (§5);
3. a port whose correctness is settled by tests against that reference, never by agreement
   with itself (§7–§11);
4. an end-to-end build on the target, profiled before anything is optimised (§10, §12);
5. a WHDLoad installation that takes the user's own data, and an audited archive (§13).

---

## 0. Rules (put these in the new repo's AGENTS.md before anything else)

`AGENTS.md` holds the agent instructions, for Claude Code too; add no `CLAUDE.md`. Keep AGENTS.md
to rules and pointers (every agent rereads it on every turn); hard-won detail goes in `docs/`,
with a row in AGENTS.md's doc table saying when to read it. Its contents, including the path to the
installed shared index, are in [a project's agent instructions](../environment.md#a-projects-agent-instructions).

- **Never commit original or byte-derived material**: binaries, disc and ROM images, resource
  forks, unpacked data, generated disassembly and listings, generated code that embeds original
  tables, screenshots, audio captures, traces, emulator state, saves. Keep them in ignored
  `tmp/`, `ref/`, `data/`, `rom/`, `disasm/` (except `symbols.csv`), `build/`, `extracted/`.
  Inputs without an extension (EPROM dumps) need name rules too; check
  `git status --ignored` before any `git add` of new files. Hashes and names may be committed.
- **The original is the ground truth**, running under its reference emulator. The host build
  and the Amiga build are never compared only with each other or with themselves.
- **Preserve the original's decisions.** Implement the services it calls; do not replace game
  logic with screen-specific guesses. Unknown calls, control flow, code writes, ports, device
  accesses and interrupts are named loud stops until deliberately supported. A fallback or no-op
  is not evidence that a path is safe.
- **Tests settle correctness, not confidence.** A timeout or an unreached probe is never a pass;
  every check needs a positive completion signal, and a negative observation needs a positive
  control proving the path ran. A smoke check of an image that keeps playing needs a
  positive pass condition (a probe at a named state), not only the absence of a stop.
- **Bound runs by CPU time or emulated time.** A wall-clock limit only catches a stuck run:
  under load from other projects it fails good checks. Count the CPU time of the run's
  process group, emulators included. An in-process emulator's own time limit or stall
  watchdog counts the process's CPU time too (Python's `time.process_time()`). An
  emulated-instruction count isn't free there: Unicorn's count hooks every instruction, and
  a whole-game lockstep run took 2.5 times the CPU time with it (measured). Nor is a run
  cut into wall-clock slices that resume at the saved pc the same run: Unicorn keeps state
  across a stop that one start does not, and a sliced lockstep run diverged where the
  unsliced one matched (measured). Run it with no timeout, and stop it from a watcher
  thread that polls `time.process_time()` and calls `uc_emu_stop` once the limit passes
  (Unicorn's ctypes call releases the GIL while it emulates, so the thread runs).
- **No performance claim without a measurement** from the right instrument on matched
  workloads ([measurement method](../reference/measurement-method.md)).
- **Never `pkill fs-uae` or `pkill gdb`** (nor MAME, DOSBox, jsbeeb): projects share the host.
  The shared `fsuae_common.sh` kills only this directory's recorded pid; reference-emulator
  scripts must record and kill their own pid the same way.
- **Parallelise tests and validations, but never take the whole machine.** Run independent
  checks concurrently, within `$AMIGA_JOBS` jobs (the shared `env.sh` sets it to half the
  logical CPUs): `make -j"$AMIGA_JOBS"`, worker pools of that size, never a bare `-j` or one
  job per core. Every compiler, emulator and pool worker this session starts, in the
  background too, counts against it. A pool inside a make job shares that job's budget: size it from
  `$AMIGA_JOBS` less the jobs beside it (or run it as its own step), never `os.cpu_count()`.
  A cache that parallel jobs write goes through a per-process temporary name and `os.replace`,
  so no job reads another's half-written file. Start them at low priority so the user's foreground
  work stays smooth: `amiga_run CMD` (nice 10) for every test, validation and build.
  Never the macOS background class (`taskpolicy -b`): under load it starves the work. Parallel emulator runs from one checkout each need their
  own run directory and debugger port ([headless FS-UAE](../reference/headless-fsuae.md)).
- **Never use or stop the user's emulator.** The `default` instance belongs to the user's
  `make run`; checks, harnesses and agents run in their own `INSTANCE` and stop only what they
  started ([sharing the machine](../reference/headless-fsuae.md#sharing-the-machine)).
- **No local paths in the repo** (no home directories, usernames, `/tmp`, paths into other
  projects). Shared files come from the variables of the shared `env.sh` (§1); scratch output
  goes to ignored `tmp/`.
- `docs/open-work.md` is the **only** work queue: open items with acceptance checks, removed in
  the commit that completes them. Measured dead ends stay there so nobody repeats them without a
  changed premise. **History belongs in git**; docs describe the current state.
- Names have one source of truth (`disasm/symbols.csv`), and addresses in docs use the
  original's own numbering (file offset, (segment, offset) for Mac CODE, guest address for 8-bit
  machines), never an Amiga load address. Mark evidence MEASURED, DERIVED or INFERRED.
- Owner decisions (target machine, scope, intentional departures from the original) are listed
  in one table (in `docs/design.md`) and changed only by the owner. Ask at
  genuine decision points; proceed on documented defaults otherwise.
- Commits: the author, signing, hook and trailer conventions the user gives. In these repos:
  `Vesa Halttunen <vesuri@jormas.com>`, unsigned, `core.hooksPath=/dev/null`, no Co-Authored-By
  or other trailers, commit directly to `main`, one verified coherent change per commit. Keep
  remote and authentication overrides repository-local; never change global git settings.
  On creation or a fresh clone, set `git config --local commit.gpgsign false` and
  `git config --local tag.gpgsign false`, then verify both effective values. Tag signing
  is independent of commit signing and may otherwise inherit work defaults.
- Do not edit a shell launcher while it runs (bash resumes reading at a stale offset).

## 1. Host prerequisites (installed by AmigaXDev)

`make setup` in AmigaXDev installs the toolchain, FS-UAE builds, Kickstarts, WHDLoad, the
Developer CD and the Python environment (README and [environment](../environment.md)); the
port-specific tools come from `Brewfile.extras`. `make check` verifies them.

| What | For |
|---|---|
| m68k-amiga-elf gcc/g++/gdb/objdump, vasm, `elf2hunk` | the Amiga build ([port toolchain](../reference/port-toolchain.md)) |
| FS-UAE x86_64 with the gdb stub, arm64 (`FSUAE_ARM`), arm64 aprof (`FSUAE_APROF`) | running, debugging and profiling ([headless FS-UAE](../reference/headless-fsuae.md)) |
| Kickstarts (`KICKSTART`, `KICKSTART_A1200`, `KICK13` + `RTB`), `SETPATCH`, `WORKBENCH_ADF` | boot and the KickEmu slave |
| WHDLoad (`WHDLOAD`; 20.1 in `WHDLoad/`), `INSTALLER43`, `LHA` | slave, installer test, release archive |
| `ADCD`, `AGA_GUIDE` | Hardware Reference Manual, RKMs, autodocs, AGA registers |
| Ghidra (`~/.local/share/ghidra`), openjdk@21 | headless static analysis (§5) |
| MAME, DOSBox-X, DOSBox Staging, atari800, volta (jsbeeb) | reference emulators (§4) |
| Unicorn (`AMIGA_UNICORN`, patched: arm64, indexed code hooks), capstone | host-side x86/68k oracles and decoders |
| hfsutils, unar/lsar, lhasa, 7zz, ffmpeg, amitools (`xdftool`) | extracting originals, decoding captures (§3) |
| Python 3.12 + Pillow, numpy, capstone, amitools | the tools; first on `PATH` after the shared `env.sh` |
| SDL2 (`sdl2-compat`, `sdl2_image`), libsndfile | the host build (§8) |

The project's `amiga/env.sh` sources the shared file and sets only what differs:

```sh
#!/usr/bin/env bash
# project values that differ from the shared defaults go before the source line
. "${AMIGA_ENV:-$HOME/.local/share/amiga/env.sh}"
```

Source it in the same shell command as the build or run (`cd amiga && . ./env.sh && make`).
Python tools read the same variables with the same defaults; Makefiles use `?=`. Never fall back
to copies elsewhere on the machine. A tool the shared environment lacks (a game-engine
extractor, for one) is pinned by version and sha256 in the project's own bootstrap script and
installed under ignored `tools/vendor/`.

Gate: `make check` in AmigaXDev passes; `m68k-amiga-elf-gcc --version` works after `. amiga/env.sh`.

## 2. Identify the original and choose the approach

Record before writing code (in `docs/source-inventory.md` and the README's checksums):

- exact files, sizes and SHA-256 of what the user supplied, and which version or release it is
  (variants differ: a console cartridge and a computer release of the same game are different
  programs; adopt the other version's fixes, not its behaviour). The version may appear on
  no screen: read it from the files' strings and dates, and record it as INFERRED when
  nothing names it;
- the original CPU, machine and OS/firmware services the program uses;
- the packer or loader between the file and the running program (a DOS executable packer, a
  self-relocating loader with a second unpack, a Mac far-model CODE 0/CODE 1 loader);
- the reference emulator that runs it and its configuration (§4).

Then choose, with the owner, the **target** (A500 68000 with uniformly slow memory, or A1200
68020/AGA; [price it first](#price-the-target)) and the **approach**. The original's CPU decides the approach:

| Original | Approach | Shared starting points |
|---|---|---|
| 68000-family (Mac, 68k arcade/board, ST) | run the original instructions natively: relocate, hook OS traps and device accesses, implement the services | Mac: `share/mac-runtime/`, `amigaxdev.mac`, the `Mac*.java` Ghidra scripts, [the Macintosh reference](../reference/mac-reference.md) and [the runtime under native Macintosh code](../reference/mac-runtime.md); a board: a Musashi host model of its devices |
| 6502 (Atari 8-bit, BBC, C64) | Ghidra listing → transliterated C with a 6502 memory image → native C twins validated against the transliteration → 68000 asm twins | `ExportListing.java`, `DumpZeroPage.java` |
| x86 DOS | offline translation to 68020 assembly, or routine-by-routine recovery into native code, both oracle-tested against x86 | `amigaxdev.dos`, `ExportAuditListing.java`, Unicorn (`AMIGA_UNICORN`) |
| bytecode / engine data (GameMaker and similar) | lossless extraction → auditable IR → portable deterministic core → Amiga backend | — |

For an x86 original, census the instruction set first ([the CPU mode decides the
contract](../reference/x86-real-mode.md#the-cpu-mode-decides-the-contract)). A 16-bit
real-mode translator (8086 with 80186 forms) does not stretch to 386 forms, 32-bit registers
or a DOS extender: they change the approach, not only the decoder.

Write the faithfulness-seam rule (which code is a validated faithful twin and which is
Amiga-only and lossy) as the first architecture doc (`docs/faithfulness-seam.md`), before the
first twin.

Gate: `make inspect` (or equivalent) reproduces the recorded hashes and headers from the local
originals; target and approach are in the owner-decision table.

### Price the target

Before the owner chooses the target, estimate the frame rate on it. On the reference at
fixed cycles, split the heaviest early scene's frame into the frame limiter's wait and the
work (probe the limiter's entry and exit), and repeat at double the cycles: an unchanged
interval means the limiter sets it, a halved one that the work does. Then apply measured
ratios of earlier ports of the same kind, labelled DERIVED, and confirm them at the first
vertical slice with a profile on the target model split into runtime, generated code, c2p
and interrupts (profile a 68030 with `--uae_mmu_model=0`: the instruction profile records
nothing on the MMU core; [measurement method](../reference/measurement-method.md)).

Measured on translated x86 ports, per scene and not transferable without that check:

| Quantity | Measured |
|---|---|
| Translated 68020 frame against a 12,000-cycle DOSBox-X reference | 4–8× slower |
| A 50 MHz 68030 model against the 68020 model | about 3× faster |
| All-in 68030 cycles per x86 instruction outside the frame wait | about 50 (runtime and platform 51%, generated code 41%, c2p 6%, interrupt transitions 2%) |
| 68k instructions per x86 instruction, all in | about 9.9; price a 68040 from that at 1.3–1.5 cycles per instruction (INFERRED, cached integer code), since FS-UAE's 040 timing counts instructions and its profiler records nothing there |
| Generated 68020 code of one whole DOS program (root and overlays) | about 1.36 MB, beside 1.06 MiB of guest RAM and a 560 KiB EMS store in Fast RAM |
| A 3D flight simulator on a 68020 | 290–300 ms a frame against 240 ms on a 14 MHz 286: about a quarter too slow |

A texture-mapped or voxel renderer had not been measured when these were taken; it needs its
own estimate. The worst-case sound effect is priced the same way (§9). Ports that run Mac 68k
code natively measured their own ratios ([pricing the target](../reference/mac-runtime.md#pricing-the-target)).

## 3. Extract the original data

Keep the user's files untouched (`data/` or `ref/`, read-only); work on copies in `tmp/`. Every
generated manifest records the extraction tool's version and the input hashes.

| Container | Tool | Notes |
|---|---|---|
| classic Mac HFS volume, bare or in an Apple partition map | `python3 -m amigaxdev.mac.hfs_extract`; `hmount`/`hcopy -m`/`humount` (hfsutils) | keep both forks (MacBinary: `amigaxdev.mac.macbin`; `amigaxdev.mac.resource_fork`) |
| UDIF `.dmg`, NDIF, StuffIt | `7zz -tdmg` or `hdiutil convert`; `python3 -m amigaxdev.mac.ndif2raw`; `lsar`/`unar` | both forks again; every layer in [the original's media](../reference/mac-reference.md#the-originals-media) |
| PC archives (7-Zip, ZIP) | `7zz`, `unar` | |
| `.lha`, `.lzx` | `lha` (lhasa), `unar` | |
| ADF | `xdftool` (amitools) | |
| BBC DFS `.ssd` | a project tool that composes the load image | the composed image is a reconstruction until the reference dump agrees (§4) |
| Atari `.xex` | a project tool that reads the segment table | |
| EPROM set | a project tool (`make roms SRC=…`) | verify each chip's hash, then unpack |
| GameMaker `data.win` | UndertaleModTool CLI, pinned in a bootstrap script | VM assembly and resource metadata outrank decompiled GML; formats below |

**GameMaker `data.win` on the target** (an installer-run converter cannot use UndertaleModTool):
- `TXTR` texture pages need not be PNG. One game's pages are `2zoq` blobs: bzip2 (`BZh9`)
  around GameMaker's early-draft QOI (magic `fioq`), whose DIFF fields are two's complement.
  A decoder with those rules reproduced UndertaleModTool's exported PNGs on every pixel. So the
  converter needs bzip2, not zlib, on a small machine with a small-memory inverse BWT (20-bit
  entries, about 2.5 bytes per block byte).
- An Ogg sound's length is the last page's granule position (equal to ffprobe's
  `duration_ts` for every effect checked).
- Decode Vorbis on a 68020 with Tremor and libogg (integer): 11 effects in 3.9 minutes and
  171 KB of work memory on a cycle-exact A1200, every output equal to the host's.
  stb_vorbis with soft float took 83 minutes and its output differed.

A packed executable is not trusted until its post-unpack image and entry state have been captured
from the reference and reproduced independently from the file and the unpacker's semantics
(for DOS: a DOSBox Staging dump at the decoder's far `JMP`, normalised and `cmp`'d against a
Unicorn unpack).

**Installer archives** (a DOS installer's multi-floppy volumes):
- **Don't assume one codec per archive or per publisher.** One catalog format (for example a
  `05 '[PVM]'` header followed by fixed-size records) carries different record layouts and
  codecs from title to title: PKWARE DCL streams with a CRC-32 in one, and in another a
  per-record method byte that selects stored, tree-coded LZ or LZW with 90h run-length coding,
  with no CRC.
- **Read the method per record.** Check whether offsets count from the start of the stream or
  from the disk the record names. Data can end where the catalog begins and run on into the
  next volume.
- **Find the decoder by profiling the installer, not by reading it.** Run the installer in a
  minimal Unicorn DOS (file, disk and keyboard services only) and stop when it reads one
  file's stream. Then record the instruction addresses it runs, and diff them against a
  profile taken on a file that uses another method. The new addresses are that method's
  decoder.
- **A self-unpacking installer holds its tables only in memory.** Its code and tables appear
  past the image's end after start-up and never in the file. Take them from a memory dump.
  If a table is needed as data, the owner decides whether it may be committed as
  interoperability data.
- **The oracle is the tree the original installer wrote** under the reference emulator,
  pinned by SHA-256. Decode every record in a compiled helper: a Python prototype is fine for
  one file but too slow for the whole archive.

Gate: extraction is a make target; rerunning it reproduces identical hashes.

## 4. Build the reference loop first

The reference-capture loop and the target measurement loop diagnose timing and render bugs
precisely where static reasoning keeps failing. Built reactively, they arrive late; build both
before the port needs them.

| Platform | Reference |
|---|---|
| Macintosh | MAME with an `mdc48` card: `maciici` and System 7.5.5 for a System 7 game, `mac2fdhd` and System 6.0.8 for a System 6 one; Lua autoboot and input scripts ([the Macintosh reference](../reference/mac-reference.md)) |
| DOS | the shared scripted DOSBox-X (`$AMIGA_DOSBOX_X`): 386 normal core at fixed cycles, installer and input scripted on emulated time and guest visits ([the DOS reference](../reference/dos-reference.md)); a 286 personality or DOSBox Staging only as a second CPU personality |
| BBC Micro | jsbeeb, headless under Node |
| Atari 8-bit | atari800 in FIFO mode, RAM extracted from its state files |
| arcade board | a Musashi host harness with device models |
| Windows | the original build plus its VM bytecode |

What the loop must do:

- run headless and unattended from a **disposable copy** of the originals, with fixed input and
  RNG, a time limit and explicit config/NVRAM directories (MAME needs `SDL_VIDEODRIVER=dummy`,
  `-window`, `-cfg_directory`, `-nvram_directory`; `-video none` alone still opens a window);
- stop with a distinct reason (success, limit, unsupported event, guest failure) and report
  success only from guest state at a named milestone;
- dump memory, registers and frames at named milestones, and trace executed addresses, edges,
  interrupts, port and device I/O, writes to code, and file operations, normalised to the load
  base, armed by a proven guest event;
- drive input deterministically: on the Nth visit of a guest poll site, or from a script on
  emulated time and screen state (MAME Lua, jsbeeb key scripts, a DOSBox-X script patch).
  Never on host wall time: DOSBox-X's `autotype` sleeps in it and loses keys;
- pin every clock the guest can read (BIOS ticks, DOS date, host file times, RTC/NVRAM), and
  record the emulator build by commit with a tree check before each run.

First job: dump RAM at the program's entry and diff it against your extracted image. Until that
diff is clean, every address derived from the image is provisional. Gate on stable crops and
state, not full frames, once the simulation runs: AI and timers drift between runs. More in
[validation harness](../reference/validation-harness.md).

Gate: one command boots the original, reaches a named state and writes a reproducible capture.

## 5. Map the original statically and live

Ghidra runs headless from make targets (`make ghidra`, `make map`), started from the project root
with `-scriptPath "ghidra_scripts;$AMIGA_GHIDRA_SCRIPTS"`. AmigaXDev ships the scripts that are
the same for every port: `ExportListing.java` (writes the listing the generators read;
`ExportAuditListing.java` is the variant for audited x86 listings), `DumpCallGraph.java`,
`DumpZeroPage.java`, and for 68000 Mac originals `MacMarkEntries.java` (seeds
`ghidra_scripts/entrypoints.csv`), `MacApplyNames.java` and `MacDumpTraps.java`. The project's
`ghidra_scripts/` keeps what is tied to its original CPU or machine: a `MarkEntries.java` that
seeds `entrypoints.csv`, an `ApplyNames.java` that applies `disasm/symbols.csv`, and a surface dump
such as `DumpHwAccesses.java` for memory-mapped hardware. `tools/ghidra` links the shared install.

- **Seed every entry point before generating anything** (the highest-leverage step of the
  map): every computed jump, jump table and RTS-dispatch idiom, all hardware and OS vectors
  and shadow vectors, interrupt, callback and trap targets, plus the targets the live trace
  observed. Add a newly found indirect target to `entrypoints.csv` the moment it is identified;
  Ghidra cannot reach it by flow (keep the sweep method in `docs/entrypoint-sweep.md`).
- Spend one concentrated pass giving rough behavioural names before deep work; record names that
  turn out wrong in `docs/rename.md` with an address and how to settle it, and rename in
  `symbols.csv`, never in generated files.
- Inventory the **external surface**: every OS/firmware call, trap, port, device register,
  display memory access, executable write, overlay and self-modifying site
  (`docs/external-surface.md`). This is the list of services the port must implement.
- Classify every byte as code, data, padding or unresolved; an executed byte must never be
  unclassified.
- **Disassemble the image that executes, not the file.** Prove the runtime image with two
  independent captures (§3); packers and self-relocating loaders make the file image wrong
  where it matters.
- **One address convention, never mixed**: Mac `(segment, offset)`; DOS `(module, offset)`,
  where the module is the root (its load image, normalised to load segment 0 with the
  relocations reversed) or the overlay or driver file whose bytes the DOS read put there.
- **Never classify mixed code and data by linear sweep.** A linear sweep of an overlay invents
  hundreds of plausible instructions from ASCII.
- **Static analysis is an upper bound, the trace a lower bound**: combine them, and check every
  live surface site against the static map. A body no scenario drives is unproven, not dead.
- **The map is done when no referenced address is undecoded** and the residue is counted and
  reported explicitly. A coverage number that improves because the tool got looser is worse
  than none: a widened pointer lookback that fabricates targets gets reverted.
- **Code at an address can be different code at another time**: overlays, runtime-built pages.
  Key translated code by resident image, not by address alone.
- **Report every orphan run and nested call;** never infer function membership from
  fall-through, which drops code that ends in a terminator and turns a call into a goto.
- **Classify every code write mechanically** (operand, opcode, branch, call, extent) and prove
  the absence of writes to executed bytes by a byte-level trace check per path. A patched call
  or jump target set is explicit and checked at generation time.
- **Model any overlay manager and runtime-loaded module from its code**, then replay the model
  over every trace with sabotage rules that must fail it. Map drivers by their ports and
  callers, never by file name or strings. DOS managers and drivers:
  [overlays and loaded modules](../reference/dos-runtime.md#overlays-and-loaded-modules).
- For DOS, Ghidra runs downstream of the project's own recursive-descent sweep: import each
  unit raw (`x86:LE:16:Real Mode`) at its link address, one program per overlay segment when
  segments share link addresses, and seed it from the sweep and the trace. The sweep and the
  translator's control flow are the authority.

Gate: static and live evidence agree on the executable surface (a check target such as
`make static-map-check`); generation does not silently treat unknown targets as data.

## 6. Scaffold the repo

Layout, as the ports converged on it:

```text
AGENTS.md  README.md  VERSION  Makefile                host build, generation, tests, dist
docs/                 open-work.md, design/architecture (with owner decisions), toolchain,
                      reference loop, static map, faithfulness seam, testing, performance, release
src/                  game core, generated code (src/gen/, regenerated, never hand-edited)
src/platform/host|sdl/  host backend
src/platform/amiga/   Amiga backend; framework/ (vendored framework subset + UPSTREAM.md)
amiga/                Makefile, env.sh, run.sh, debug.sh, diag_run.sh, *.gdb probes
ghidra_scripts/       the CPU-specific scripts above + entrypoints.csv
disasm/symbols.csv    names (the rest of disasm/ is ignored)
tools/                reference drivers, extraction, generators, oracles, packaging; _amigaxdev.py
whdload/              slave source and Makefile; smoke_name.i for the shared smoke slave
release/              Install, ReadMe, icons as base64 text
tmp/ ref/ data/ build/  ignored
```

Write `.gitignore` first (the originals' names and extensions, and the ignored directories of
§0), then `Makefile` and `amiga/Makefile`, `amiga/env.sh` (§1) and the launchers `run.sh`,
`debug.sh` and `diag_run.sh` on the shared `fsuae_common.sh` (§10). Take the framework from
AmigaXDev's canonical tree (`$AMIGA_FRAMEWORK`) into `src/platform/amiga/framework/`, and the
shared Python tools (release, Mac and DOS helpers, disassembly) from the `amigaxdev` package
([shared tools](../environment.md#shared-tools)).

**The framework.** `AmigaHardware` (takeover, interrupts, blitter queue), `Bitmap`,
`CopperList`, `Palette`/`Palette24Bit`, `Sprite`, `Util`, with `SASCCompat.h` and
`compat-include/` for the `-nostdlib` GCC build. Each `.cpp` has a portable C++ body and an
`ASSEMBLER` variant backed by `*Assembler.s` (`NO_ASSEMBLER=1` selects the portable bodies).
Ports vendor only the subset they use and drive it from a plain `main()` + VBI server loop.
The canonical tree uses the neutral `DAJ_`/`daj_` prefixes, carries the full asm set and the
AGA `Palette24Bit` variant, with the measured AGA FMODE 3 fetch values. Record the AmigaXDev
commit, the classes taken and every local change in `UPSTREAM.md`.
`python3 -m amigaxdev.framework diff PROJECT` shows what differs from the canonical tree, and
`sync` copies canonical files in under the port's prefixes; a fix made in a port goes back to
AmigaXDev `share/framework/`.

Gate: `make` builds an empty host program and `cd amiga && . ./env.sh && make` an empty Amiga
executable that `./run.sh` boots and quits cleanly.

### Starting from a sibling port

When an earlier port of the same original CPU has the translator, runtime and harnesses,
copy them rather than rewrite; a port that did so reached whole-game lockstep in about two
and a half weeks:

- Copy as-is at one commit, pinned in `manifest/references.tsv` (`project`, `commit`, `role`),
  with a one-line provenance header in each copied file. Then make one mechanical rename
  commit (the donor's prefix to the port's), empty the annotation tables to their headers,
  and drop the donor's game-specific modules.
- Banner each copied doc "the rules apply; the facts are the donor's until re-derived", and
  mark each donor decision kept or changed in the port's translator design.
- Log every later change to an imported file in `docs/upstream.md`, tagged as a donor fix, a
  port change or a rename, so that fixes flow back.
- Before building any surface, check the sibling ports' newer commits for it; bugs and fixes
  crossed between ports that way. Make the donor's late lessons (its contract changes,
  interrupt delivery, EMS cost, cost meter) the port's day-one choices, in a table in the
  port plan.
- The copied platform code may not build against the canonical framework at once; vendor the
  donor's copy, record that in `UPSTREAM.md`, and converge later with `amigaxdev.framework`.

## 7. The port core, by approach

### Rules for any generator or translator (transpiled 6502, translated x86)

A planned translator can quietly turn into hand-porting: rules that ban only the emulation
failure mode (generated C, a CPU struct, a dispatcher), a translated-skeleton gate that can be
ticked from hand-written code, and hand work that gives visible pixels per hour while the
translator gives none for days. Every hand routine passes its oracle, so every step looks
right. The guardrails against that:

| Guardrail | Enforced by |
|---|---|
| Guest routines exist only as generator output, with a generator/annotation hash header, never edited | a build check of the headers; regeneration is byte-identical |
| Hand-written code is the runtime only (OS/BIOS services including the OS's own code loading, device models, interrupt delivery, display, audio, input), named by surface item, never by guest address; a game's own overlay manager is guest code | a lint: no guest-address-named symbol outside generated code |
| Native replacements of guest routines are an explicit table (guest range, reason, oracle), empty by default; callers of a replaced leaf stay generated | `make gen` prints the table and its count |
| A wrong result is fixed in the IR semantics, lowering or annotations, then regenerated | the hash check |
| Phases are hard gates: instruction differential green before block lowering, block lowering green before game code links on the target; no target milestone counts unless its pixels come from generated code | phase exit criteria name generated-code coverage, not pictures |
| Generation reports coverage against the reference trace: executed guest instructions translated, interpreted, replaced or untranslated | the report fails on executed-but-unclassified bytes |
| The first visible output comes early **from the translator**: a small, self-contained traced subgraph on the target in the first days | the first vertical slice is planned around generator output |
| No captured frames, invented behaviour or speculative names in shipped code; names carry an evidence class | review; an evidence column in `symbols.csv` |

- **Standing rules name both failure modes you expect**: emulation and hand-porting.
- **Make the generator's output good before mass generation**; one generator fix upgrades the
  whole corpus.
- **Generation fails rather than emitting a plausible stub** for an unknown OS call, an
  annotation that is not an instruction start or an unresolvable target.
- **Loops spanning a mid-function entry stay branches.** Splitting at entries turns loops into
  mutual recursion and stack growth in generated C. A guest jump is a branch and a guest call a
  call; never conflate them.
- **Replace device-bound routines, not device ports one by one**: a DOS game can do millions of
  port operations and VGA writes from a handful of sites, which per-port emulation cannot
  translate ahead of time. Every such seam has an explicit register, flag and memory contract in
  both directions.
- **The original's timer interrupt is asynchronous state, not a call** (a DOS INT 08h handler
  runs from game code and during DOS services). On the target, run the guest's handler from the Amiga
  timer interrupt whenever the guest has interrupts enabled and no handler is active, on a
  private guest stack. Justify it with a generation-time proof that the handler's memory, port
  and interrupt-flag footprint is disjoint from the code it interrupts, plus a host-run monitor.
  Sync points (interrupts taken only at chosen guest boundaries) belong in the test harness,
  where the reference takes interrupts at the same points. Polling for interrupts at every
  loop head on the target costs several percent of all cycles and keeps native routines behind
  exact-poll scopes; asynchronous delivery removes both. DOS timers and handlers:
  [interrupt delivery](../reference/dos-runtime.md#interrupt-delivery).
- **Spin-waits:** a wait on an I/O port is a device-model gap; a wait on RAM is a hook candidate.
  Report the candidates and hook only waits that own a frame (typically few of them).

### Original 68k instructions run natively (Mac, 68k boards)

- Load and relocate the original yourself; check sizes, fingerprints and the original bytes
  before every patch. Never map the original's low memory (Mac Page 0, a board's vectors) over
  Amiga vectors or Exec state: redirect those operands to a private shadow.
- Replace each device access or OS trap with a hook (Line-A for Mac traps; checked Line-A hooks
  and relocation descriptors for board I/O) that preserves every live register and condition code
  the callers read. Tables come from runtime coverage audits, not from Ghidra alone.
- Run the original in user mode on a private stack; never call original code from an Amiga
  interrupt. The VBI updates time, input and Paula; the game's handlers and callbacks run at safe
  user-mode boundaries. OS file operations open a bounded system window and retake the machine.
- Measure the system stack your trap helpers leave (several KiB under FS-UAE is plausible;
  a 32-byte margin can corrupt Exec during VBI while the output still looks correct).
- Crash diagnosis and hook-coverage regressions: [native port validation](../native-port-validation.md).
- Loader, low-memory, trap, Toolbox, timing and sound-driver contracts, and Mac-native
  costs: [the runtime under native Macintosh code](../reference/mac-runtime.md).

### 6502 transliterated to C

- The transpiler reads the Ghidra listing and `symbols.csv` and emits C over a byte-exact
  little-endian `mem[]`. Make it emit clean C (liveness-gated flag elision, named memory from
  `symbols.csv`, folded load/store idioms) **before** mass-generating; every regen pays for it.
- A native twin keeps the transliteration as its oracle (`VALIDATE_FUNCS`: the transliteration
  is emitted under a suffix and the plain name links the native version). Typed computation in
  the core, ABI state reconstructed at the seam; a shim reproduces every register and flag its
  callers read.
- Self-modifying code becomes runtime dispatch; patch bytes are evaluated per context (per
  level, track or mode), never as a union of legal bytes.
- `mem[]` is little-endian and the Amiga big-endian: no wide-pointer aliasing; enforce it with a
  lint (`make endian-lint`).
- Keep the transpiler's contract in `docs/transpiler.md` and how native twins are maintained in
  `docs/native-maintenance.md`.

### x86 translated or recovered

- Pass the phase gates in order (`docs/phases.md`): reference loop and proved runtime image →
  static/live map → x86 semantics
  differential-tested against Unicorn → 68020 backend tested on a host 68k core → an end-to-end
  vertical slice on the A1200 model **before** completing or optimising.
- No generated-C CPU emulation: guest registers stay in native registers, flags virtual, direct
  guest edges become direct native branches, full x86 state only at demonstrated boundaries.
- Guest code reaches the Amiga only as translator output; fix the translator or its annotations
  and regenerate, never the output. A native replacement of a guest routine is an HLE table entry
  with a reason and an oracle.
- **A native routine is native 68k code.** One that replicates 8086-isms is a transliteration,
  not a native routine. Signs: working values squeezed through a few 16-bit registers or spilled
  to memory temporaries for lack of registers, register-pair arithmetic, segment:offset
  arithmetic, working data kept in the guest's byte order, flags computed for no reader, string-
  instruction loops copied step by step. Use the 68k's registers: hold the working set in
  data and address registers at its natural width and native byte order, use address
  registers and addressing modes for pointers, and convert at the guest-RAM boundary only. The
  same applies to a routine recovered by hand into C or 68020 assembly.
- **"It did not get faster, and we do not know why" is not an acceptable result.** Profile the
  native routine against the code it replaces on the same workload
  ([measurement method](../reference/measurement-method.md)) and name where the cycles go.
  Then fix it, or record the measured cause.
- **Settle the memory and register contract before mass generation**:
  - byte-reversed guest RAM with biased segment bases;
  - SP/BP mirrored for address arithmetic;
  - upper register words undefined, zero-extended only where consumed;
  - virtual flags ([m68k optimisation §9](../reference/m68k-optimisation.md#9-code-generators-and-translators)).

  Little-endian RAM, zero-extended registers and flags in memory look simpler, but block-local
  speed steps under that contract recover little; changing the contract later means
  re-plumbing the harness and its sabotage plants. The contract presumes 16-bit code: census
  the CPU mode first ([x86 real mode](../reference/x86-real-mode.md#the-cpu-mode-decides-the-contract)).
- **The runtime models DOS as the reference does**: services, return-site checks, EMS and
  XMS, overlay managers and loaded drivers, interrupt delivery, and the stack bytes that
  legitimately differ. Its contracts: [the runtime under translated DOS
  code](../reference/dos-runtime.md). Design EMS for speed before the first profile: a copying
  EMS map can take a quarter of a scene's cycles.
- Host-lockstep memory hooks belong in C from the start, stopping at the first difference and
  guarded by a watchdog; per-access Python hooks were too slow for whole-game runs.
- Review every indirect site the traces never ran with a generated report: each keeps a guard
  that falls to a named stop or to a lookup that stops on an unknown target.
- **Self-modifying regions**: lower them as a run-time cell walk, then cache matched cells with
  exact invalidation on code stores, segment loads that reach the region, and runtime writes.
  Range-check every indirect transfer that can land in such a region: an unresolved `call dx`
  into the walk crashes. Cheaper forms where they are proved: a written operand only
  (an immediate, a displacement, a jump offset) is read live from guest RAM at its use,
  its live bytes proved by re-decoding the image with probe bytes in them; a region with a
  few known forms is decoded behind an entry guard comparing guest RAM with the form, the
  other forms run out of line, and anything else stops. A code generator that emits a
  fixed set of instructions into a buffer becomes an exact cell walk over that set.
- When a full translator is out of scope, recover each routine into native C/C++ or
  hand-written 68020 assembly, each one checked against the original x86 code under an
  independent oracle.

### Behaviour-first reimplementation (bytecode engines)

- Lossless view (bytecode, resource order and IDs, event bindings) beside a readable view
  (decompiled source or AST), every node traceable to the lossless one. Neither generated code
  nor decompiled source becomes the only truth.
- Game logic in `src/core` with no platform dependencies; deterministic fixed ticks, seeded RNG,
  recorded input edges and compact state digests.

## 8. The host build

The host build is a proof and differential platform, never the fidelity or performance ground
truth. What it is depends on the approach: a playable SDL backend, a deliberately headless
engine for differentials and algebra proofs, or a Unicorn 68020 run of the generated program
(translated x86). Ports that run original 68k code natively have host unit tests only.

- Keep platform code behind a small interface (`platform.h`); host conveniences must not leak into
  game state or simulation semantics.
- Run each differential big-endian as well as on the little-endian host, or lint every wide alias
  of guest memory, so endianness cannot hide behind a green host run.
- Host proofs of Amiga-only code (`make hostproof`) hold a verbatim snapshot
  of the routine: green means the transformation is sound, not that the shipping source still
  matches.

## 9. The Amiga platform layer

Read [Amiga hardware](../reference/amiga-hardware.md) first. The rules every port converged on:

- One owner of the display registers (a single screen class): publish complete copper lists
  and bitplane/sprite pointers **first** in the VBI, before input or audio, never mid-frame.
- Present completed frames, not individual drawing calls; pace them globally. Keep explicit
  dirty rectangles; no shadow-framebuffer or tile-diff machinery.
  A guest drawing straight into video memory has no "frame done" call, and one driver call is
  not a frame: an erase and its redraw in separate calls flicker when a VBI falls between them.
  Present at the guest's own last per-frame call (for example its mouse poll, after all
  drawing), with the per-call rule as fallback when that call stops coming.
- On AGA, design the screen for 64-bit bitplane fetch (`FMODE` = 3) from the start: 8-byte aligned
  bitplanes, a width that is a multiple of 64 pixels, and an FMODE 0 path for OCS/ECS. It frees
  three quarters of the display's Chip-bus slots; see [the Chip bus](../reference/amiga-hardware.md#the-chip-bus).
- Translate the original sound chip to Paula (POKEY, AY-3-8912, Mac sound drivers, AdLib FM)
  as sound events with their own contract (`docs/sfx-events.md`).
- Price the worst-case sound effect before choosing live synthesis: one synthesised FM effect
  can cost tens of millions of cycles, a large share of a 50 MHz 68030. The alternative is to
  prerender effects at start-up: run the original driver per effect id, capture its chip writes,
  synthesise the samples into Chip RAM and cache them on disk. Weigh the samples' Chip RAM
  (hundreds of KB) against the CPU.
- Load the user's original data through DOS before taking over the machine, validate it, and fail
  with DOS error 20 before takeover if it is wrong; restore everything on a normal quit. Data too
  large to preload is validated at installation and streamed through bounded OS windows
  ([resources and files](../reference/mac-runtime.md#resources-and-files)).
- A software mouse pointer becomes a sprite without touching guest code: at each present, if
  the guest's pointer is complete in its framebuffer, mask it with the guest's own save buffer
  and describe it for the sprite; change visibility only on a state held for a field (the
  guest's hide-move-show must not flicker); lead the position at the VBI by the guest's own
  motion rule, checked at every tracker exit; validate shown planes + decoded sprite words
  against the reference frame, and the emulator's real video too: decoded words can pass while
  the fetch window has taken the sprites' DMA slots.
- **An allocation moved to `MEMF_PUBLIC` lands in Fast RAM when there is some: check what
  tested its placement.** A routine that declined any mask outside Chip (to blit it) before
  it looked for its Chip copy silently fell back to a scalar CPU path once the masks'
  catalogue moved to Fast, about 74 ms at one update on an A1200 with Fast RAM. Find every
  `TypeOfMem`/address-range test and every DMA consumer of the moved data, and run the
  Chip-only and the Fast machine ([what may move](../reference/amiga-hardware.md#memory);
  the [WHDLoad-side audit](new-game-playbook.md#10-building-and-gating-patches)).
- A `__chip` static initialiser is silently discarded (`.MEMF_CHIP` is a BSS hunk): fill chip
  data at runtime.
- Simulation timing that must survive a faster renderer: [fixed-time simulation](fixed-time-simulation.md)
  and [simulation and presentation](simulation-and-presentation.md).

## 10. First Amiga boot under FS-UAE

```sh
cd amiga && . ./env.sh && make
./run.sh            # windowed, with sound; left mouse button or the game's quit
./debug.sh          # gdb stub + m68k-amiga-elf-gdb, source level
./diag_run.sh 60    # headless: run, then the read-only prints of a .gdb script
```

The launchers build their options with the shared `fsuae_options` and start through
`fsuae_launch`/`fsuae_exec`; debug and warp runs are silent and behind the other windows
(`SOUND`, `WINDOW=front|back|none`, `EXTRA_ARGS` override). Details, the probe pattern and the
pitfalls: [headless FS-UAE](../reference/headless-fsuae.md); flags, audits and link layout:
[port toolchain](../reference/port-toolchain.md). The traps every port hit:

- `make clean` after changing build flags, `PROBES`, or a widely included header: the Makefiles
  do not track them, and a partial rebuild links a working-but-wrong binary.
- Every global a `.gdb` script reads must be kept by the linker (`PROBE_SYMS`); a collected symbol
  resolves into instruction bytes. A `.gdb` script aborts at the first unknown symbol.
- The gdb stub serves reads and drops writes: inject test input from C (a `-D` flag and a VBI
  window), and keep `.gdb` scripts read-only. Put `set may-write-memory off` after `target
  remote` in `debug.sh`'s preamble and run scripts with `-batch`, so a stray `set var` stops
  the run with an error instead of reading back unchanged
  ([the gdb stub](../reference/headless-fsuae.md#the-gdb-stub)).
- Check that `.run/gdb-out.log` belongs to the current run and build before reading numbers.
- No spaces anywhere on the build path (the LTO link spawns a path-encoded wrapper).

Gate: the port reaches a named game state on the target model headlessly, proven by a probe, and
`run.sh` shows it.

## 11. Faithfulness and validation

[Validation harness](../reference/validation-harness.md) holds the method. The rules to put in
the repo from the first twin:

- **Fixture or fail**: a validated function with no fixture fails; a zero-count check is a
  failure. Randomise inputs including the gating bytes.
- Make exit registers and flags consumed by callers part of the contract, not an "incidental"
  difference.
- Measure target-only code with an **in-process differential** against its C oracle (same run,
  same inputs), never a cross-run picture: a faster renderer changes the trajectory.
- Before trusting a new gate, plant a few deliberate defects, confirm it fails, then remove them
  (a make target such as `make test-sabotage`). Pair every check with its sabotage twin
  (`t-NAME`, `t-sab-NAME`), each writing its log to `tmp/test/NAME.log` and printing `ok` or
  `FAIL` with the log's tail.
- **Validate in proportion to the change and scope by dependency**, and put the scoping rule in
  `AGENTS.md`: whole-game gates take hours once a port is large
  ([gate a change by what it can affect](../reference/validation-harness.md#gate-a-change-by-what-it-can-affect)).
- A change to the transpiler, CPU model or memory representation changes the oracle too: record
  determinism baselines first, never re-record one to make a failure pass.
- Know what each check answers: installation, execution and the resulting picture are separate
  questions, each with its own check.

## 12. Profiling and optimisation

- **Profile an end-to-end skeleton on the target before choosing what to optimise** or promising
  a frame rate. An "algorithmic floor" declared from compiled C can be disproved by hand
  assembly: the ceiling may be the compiler.
- Quote milliseconds per frame from matched, deterministic workloads (fixed RNG, fixed input),
  keeping gameplay, front-end and transition windows apart; displayed PAL FPS is quantised to
  `50/N`. Rebuild and remeasure the baseline in the same session and quote the A/B, not absolutes
  from old notes.
- Name the work a change removes and estimate the saving from the profile before writing it;
  afterwards measure the same workload, including its worst frame. Correctness tests and new
  infrastructure are not performance wins.
- Fail experiments cheaply: quick smoke and benchmark against the parent first; full fidelity
  gates only for the promising ones.
- Clean up the C before writing assembly; keep the portable C as the oracle of every asm twin,
  behind a switch (`make <NAME>_C=1`).
- On a 68000 target: reduce memory accesses (there is no cheaper memory on an A500), never emit a
  32-bit software multiply or divide (link audit), align even-sized globals to 4 for the 68020
  (ELF audit). [68000 optimisation](../reference/m68k-optimisation.md),
  [measurement method](../reference/measurement-method.md).
- ISR work has its own budget and hides inside whatever phase it interrupted.

## 13. WHDLoad slave and release

A port needs the OS, so its slave is a KickEmu slave (`kick13.s` for a Kickstart 1.3 target,
`kick31.s` + `kickfs.s` for 3.1) that mounts `data` and `LoadSeg`s the executable: the port
uses OS services (DOS, libraries, its own takeover and handback) that a plain loader slave does
not provide. The slave builds
on the Mac with vasm against `$WHDLOAD`; a smoke slave (AmigaXDev `whdload/SmokeSlave.s`,
assembled with `-I.` and the project's `whdload/smoke_name.i`) tests the harness without a game.

- Size chip/expansion memory and the stack from measurements, not guesses; set
  `WHDLF_EmulLineA` when the original uses Line-A (Mac ports). Measure every mode that
  allocates differently: once ExpMem is full, `MEMF_ANY` allocations come from Chip and a
  later Chip allocation fails without a trace (one port's EGA mode: 256 KiB of model planes
  pushed its FM effect samples out of Chip until ExpMem grew by `$40000`).
- One executable for several chipsets: drop `WHDLF_ReqAGA`, let the executable choose from
  `GfxBase` (kickemu boots on the host's chipset; `INITAGA` is harmless on ECS) and give a
  Custom option that forces the lesser path on AGA. A 512 KB Chip machine needs its own slave
  (BaseMem `$80000` works: WHDLoad backs all of Chip up in Fast), sized on that machine. Test
  each chipset on its own machine model and ROM (presets `a500-020`, `a500+-020`, `a3000`).
- PreLoad competes for the host's Fast RAM with ExpMem and WHDLoad's backup of all of BaseMem,
  so every byte of either reservation costs cache; preload stops at the first file that does
  not fit. Install only files the program opens, and keep files read once at start (the
  executable) out with `ws_DontCache` (kick31.s hard-codes it 0: build from a copy whose field
  points at a slave label). Each read of an uncached file is an OS switch, so read those files
  in few large reads. Check what stays cached with host access times on the installed files.
  The converse holds too: a file read in small pieces (an EXEC model's 4-byte relocation
  reads) or read again during play (an overlay manager's own executable) must stay cached,
  even if it is also read at start.
- An A1200's 68EC020 addresses 24 bits, so its Fast RAM is at most 8 MB of Zorro II. ExpMem
  (game plus the 512 KiB Kickstart image), WHDLoad's backup of all of BaseMem and the PreLoad
  cache must all fit in it, so a slave whose ExpMem approaches 7 MB cannot boot on such a
  machine at all. A larger port needs a 32-bit CPU with Zorro III RAM: state that as the
  requirement, and test it on such a setup (FS-UAE: `--zorro_iii_memory=` with
  `--uae_cpu_24bit_addressing=false` when the CPU is not a preset's).
- The user supplies the original data; the installer copies and validates it (exact size and
  SHA-256 per file, or a bundled helper extracting an allowlist from the user's archive) into a
  staging drawer, and replaces `data/` only on success. On failure it shows the helper's own
  message (its output captured in an `ENV:` variable) and changes nothing. Reuse/replace and
  save preservation:
  [native port validation](../native-port-validation.md).
- **Keep data derived from the user's files out of the executable**: the converter writes one
  installed file, and the program reads it whole at startup and binds each table by tag. A
  layout that works: a magic, a directory of `{tag, offset, bytes}`, 4-byte-aligned big-endian
  sections in the target compiler's struct layout (checked with `static_assert`), and
  pointers stored as offsets and relocated once at bind. A generator can turn each generated
  header into a section plus an Amiga-only header in which each table is an inline pointer of
  the same name, so consumer code does not change (only `sizeof` and range-for need a count).
  One port's `.rodata` went from 321 KB to 48 KB, and the release block scan became easy to
  pass: an executable that links derived tables can hold a block of the original.
- A configuration file the original installer writes may be one of the data files under
  another name (an options file equal byte for byte to an installed preset). Find its
  source and copy it from the user's installed data, rather than embedding its bytes in the
  helper. Settings that are plain keywords can be written from the documented choice.
- `make dist` does a clean release build (no probes, profiling, self-tests or diagnostic markers;
  `elf2hunk -s`), the slave, the helper, then a packager with an explicit file allowlist that
  refuses any member matching an original's hash (and can scan for any 256-byte block of the
  original, forwards and byte-reversed when the port keeps guest RAM reversed), then an
  independent checker. Version and date come from `VERSION` and must
  match in the executable, slave, installer and ReadMe.
- Archive with `amigaxdev.release` (the shared `LHA`, LH5, members in the given order, a fixed
  DOS stamp, the installer and drawer icons, refusal of originals and of an existing archive);
  the project's `package_release.py` keeps only its file map. Verify each member with Lhasa.
  macOS filenames are case-insensitive: an archive renamed only in case collides with the
  old one and trips the existing-archive refusal; move the old one aside first.
- Publish: commit the release record (archive size, SHA-256 of archive, executable, slave and
  helper), put a lightweight tag `X.YY` on that commit, push it, then `gh release create X.YY
  <archive> --title X.YY --notes "- initial release"`. The repo README is for players
  (description, requirements, installation, controls, building, credits); a `docs/README.md`
  index serves readers of the design docs. Package layout, icons, ReadMe sections, Installer 43
  script rules and the Installer test traps: [native port validation](../native-port-validation.md);
  the WHDLoad playbook [§13](new-game-playbook.md#13-release-archives) for archive mechanics.
- Hardware-only failures: [hardware debugging](new-game-playbook-hardware.md) and
  [MMU compatibility](whdload-mmu.md).

The release files a port writes: `release/Install`, `release/ReadMe`, `release/icons/`,
`tools/package_release.py` (on `amigaxdev.release`), `tools/check_release.py`,
`tools/test_release_installer.py`, `tools/test_whdload.py`, `whdload/Makefile` and
`whdload/smoke_name.i`. A bundled extraction helper starts from `share/install-data/`.

## 14. Definition of done

**Ready to port** (end of §6):
- [ ] AGENTS.md rules, doc table and shared index path (no CLAUDE.md), `.gitignore` guarding every original name and extension.
- [ ] Owner-decision table: target machine, approach, scope.
- [ ] Originals hashed; extraction reproducible.
- [ ] Reference loop reaches a named state headlessly with a positive completion signal; the entry
      dump agrees with the extracted image.
- [ ] Entry points seeded exhaustively; external surface inventoried; static/live check passes.
- [ ] Faithfulness-seam rule written.
- [ ] Empty host and Amiga builds; `run.sh` boots and quits.

**First light** (end of §10):
- [ ] An end-to-end path runs on the target model from the port's own code and reaches a
      reference milestone, checked by a probe.
- [ ] Validation harness fails on a missing fixture and on planted defects.
- [ ] A skeleton profile on the target says where the frame time goes.

**Release** (end of §13):
- [ ] Every open-work item closed or explicitly deferred by the owner.
- [ ] Fidelity gates green on the release build; performance quoted from matched workloads.
- [ ] Two clean builds produce identical stripped executables.
- [ ] Installer tested with real Installer 43 (fresh, reuse, replace, incomplete data, saves).
- [ ] WHDLoad and standalone runs on the stock target, PRELOAD on and off.
- [ ] Archive audited independently; size and SHA-256 recorded; publishing reported separately
      from building.
- [ ] Player-facing README and docs index; tag and GitHub release as in §13.
- [ ] Everything the build and the licence notices depend on (AmigaXDev, its installer helpers'
      LGPL source) is public, or the README says what is needed.
