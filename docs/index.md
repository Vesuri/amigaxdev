# Find guidance for your task

Read the project's own instructions and current task first. Choose a row below, then
read the relevant headings rather than loading every linked document. These are lookup
references, not a mandatory reading list. Search headings with `rg -n '^##' FILE` and
search for the affected option, helper or symptom before reading surrounding text.

## Workflows

| Task | Start here |
|---|---|
| Install or update the shared environment | AmigaXDev's `README.md`; [environment variables and project integration](environment.md) |
| Start a standalone WHDLoad improvement | [WHDLoad playbook](playbooks/new-game-playbook.md) |
| Work in a JOTD or StingRay fork | [JOTD](playbooks/new-game-playbook-jotd.md) or [StingRay](playbooks/new-game-playbook-stingray.md); choose one |
| Port a game from another platform | [Porting playbook](playbooks/new-port-playbook.md); choose the matching original CPU/runtime approach |
| Write or repair a project's `AGENTS.md` | [A project's agent instructions](environment.md#a-projects-agent-instructions) |
| Work on AmigaXDev's pending improvements | [Open work](open-work.md); proposals there are not installed capabilities |

## Symptoms and decisions

| Need | Read |
|---|---|
| Find a slave's source, or rebuild a shipped slave that does not come out byte-identical | [Identify the slave](playbooks/new-game-playbook.md#2-unpack-and-identify-the-game): sources, reconstruction, assembler and KickEmu differences |
| Machine preset, CPU, RAM, ROM or MMU settings | [Named setups](reference/headless-fsuae.md#named-machine-setups) |
| A data-cache option speeds up Chip RAM code on an MMU preset | [Chip RAM and the data cache](reference/headless-fsuae.md#chip-ram-and-the-data-cache-under-mmu-emulation) |
| Emulator choice, debugger input, bounded field advancement | [Builds](reference/headless-fsuae.md#which-fs-uae), [harness commands](reference/headless-fsuae.md#harness-commands-native-builds) |
| A gdb `set var` or fixture setting has no effect, or reads back unchanged | [The gdb stub](reference/headless-fsuae.md#the-gdb-stub): writes are dropped; `set may-write-memory off` makes them fail |
| Window placement, sound or screenshots | [Window options](reference/headless-fsuae.md#sound-window-screenshots) |
| Music loses notes or wobbles in tempo on a fast CPU; FS-UAE sounds right but hardware does not | [CPU-timed audio DMA waits](playbooks/new-game-playbook.md#8-baseline-profile), [Paula audio](reference/amiga-hardware.md#paula-audio), [FS-UAE's audio workaround](reference/headless-fsuae.md#sound-window-screenshots) |
| Debugger RAM differs from CPU reads; stale flags | [Cache observer](reference/cache-observer.md), [register observer](reference/register-observer.md) |
| A game misbehaves on a 68020+, with caches or Fast RAM: garbled blits, half-drawn frames, tearing, hangs, stale self-modified code, runs too fast | [Fixing an original for fast CPUs](playbooks/whdload-fast-cpus.md) |
| Run a game's code, data or stack from ExpMem or Fast RAM; relocate a raw image; slow loading | [Moving a game into fast memory](playbooks/whdload-fast-memory.md) |
| `CACR`, `resload_SetCPU`, `CACHE` or `DCACHE` in the icon, `ChipNoCache`, real 68060 Chip penalties | [Caches on fast CPUs](playbooks/new-game-playbook.md#8-baseline-profile) |
| Carry a patch set to another version of the game or a sibling game | [Port a patch set](playbooks/new-game-playbook.md#port-a-patch-set-to-another-version-or-a-sibling-game) |
| Hardware-only crash, black screen, executable cache publication | [WHDLoad hardware debugging](playbooks/new-game-playbook-hardware.md); [native port regressions](native-port-validation.md) for relocated or [self-modifying](native-port-validation.md#self-modifying-original-code) original code |
| WHDLoad MMU faults, vector ownership, or memory protection to find missed references | [MMU diagnosis](playbooks/whdload-mmu.md) |
| WHDLoad exited with an exception, or a crash in a user's run left a CoreDump | `python3 -m amigaxdev.whdldump DIR` ([shared tools](environment.md#shared-tools)); [read the matching dump first](playbooks/new-game-playbook-hardware.md#read-the-matching-dump-first) |
| Profile, compare performance or diagnose loading stalls | [Measurement method](reference/measurement-method.md), especially instruments, clock resolution and A/B discipline |
| Instruction/call profiles or native service costs | [Profile reader](reference/measurement-method.md#shared-instruction-profile-reader), [native-service scopes](reference/measurement-method.md#explicit-native-service-scopes) |
| Prove equivalence, construct fixtures or validate gameplay | [Validation harness](reference/validation-harness.md); choose routine, whole-program or user-route checks |
| Which checks a change needs; scoping long test suites by dependency | [Gate a change by what it can affect](reference/validation-harness.md#gate-a-change-by-what-it-can-affect) |
| Change simulation speed, timestep, input sampling or replay | [Fixed-time simulation](playbooks/fixed-time-simulation.md) |
| Smooth rendering without advancing gameplay; projection or animation | [Simulation and presentation](playbooks/simulation-and-presentation.md) |
| Interpolated frames between fixed ticks: alpha, snapshots, sound state, pacing, checks | [Draw interpolated frames between fixed ticks](playbooks/simulation-and-presentation.md#draw-interpolated-frames-between-fixed-ticks) |
| An NTSC-paced game (music tempo, vsync waits) on PAL | [5/6 speed on PAL](playbooks/fixed-time-simulation.md#a-game-paced-for-ntsc-runs-at-56-speed-on-pal) |
| Polygons near the camera fill the whole view, sky included | [Word overflow in native clippers](playbooks/simulation-and-presentation.md#new-camera-poses-expose-word-overflow-in-native-clippers) |
| A cleared or faded-out area flashes in another pen for one field | [Plane-by-plane clears](reference/amiga-hardware.md#blitter) |
| CPU instruction costs, C/assembly optimisation or copies | [m68k optimisation](reference/m68k-optimisation.md) |
| Chip bus, copper, blitter, Paula (including re-hosting PSG and OPL/AdLib sound), DMA, interrupts, mouse, joystick and keyboard, or OS handback | [Amiga hardware](reference/amiga-hardware.md) |
| Macintosh pointer truncation above 16 MB | [Logical and native addresses](native-port-validation.md#macintosh-logical-addresses-and-native-high-pointers) |
| Run a DOS original as the reference: the shared scripted DOSBox-X, its settings, game-specific patches, installer scripts, input, determinism, milestones | [The DOS reference](reference/dos-reference.md) |
| A port of the shared x86 translator: its `port/` package, options, image model and annotation files; the synthetic test port | [The translator's port interface](../share/x86-translator/ANNOTATIONS.md) |
| A port of the shared DOS runtime: its `src/port/` (`port_config.h` options, constants and tuning, `port_data.c` tables, `port_entry.i`), the platform hooks; the example port | [The DOS runtime's port interface](../share/dos-runtime/PORT.md) |
| x86 real-mode semantics, the CPU-mode census, 386 code and DOS extenders, MZ executables, Unicorn oracle quirks | [x86 real mode](reference/x86-real-mode.md) |
| Run a Macintosh original as the reference: its media (UDIF, NDIF, partition maps, StuffIt, forks), the MAME machine and System, input, trap logs, captures | [The Macintosh reference](reference/mac-reference.md) |
| Native Mac 68k code: loading CODE and the A5 world, low-memory shadows, trap dispatch and its cost, the Memory, Resource and File Managers, events, timing, QuickDraw and sound drivers; Mac-native pricing | [The runtime under native Macintosh code](reference/mac-runtime.md) |
| DOS services, EMS and XMS, overlay managers, loaded drivers, interrupt delivery and poll points, the VGA, gameport and Sound Blaster models under translated code | [The runtime under translated DOS code](reference/dos-runtime.md) |
| Estimate a port's frame rate before choosing the target CPU | [Price the target](playbooks/new-port-playbook.md#price-the-target) |
| Start a port from a sibling port's translator and runtime | [Starting from a sibling port](playbooks/new-port-playbook.md#starting-from-a-sibling-port) |
| Compiler flags, linking, HUNK conversion or release builds | [Port toolchain](reference/port-toolchain.md) |
| A large executable fails to load ("file is not executable") or never returns from LoadSeg under WHDLoad | [Linking and elf2hunk](reference/port-toolchain.md#linking-and-elf2hunk) |
| Installer, icons, archives or release validation | [Native port release checks](native-port-validation.md); the selected WHDLoad playbook's §13 for slave releases |

## Reuse before implementing

| Component | Entry point |
|---|---|
| Shell launchers and Python tools (`amigaxdev`) | [Shared tools](environment.md#shared-tools); source in `share/fsuae_common.sh` and `share/pylib/amigaxdev/` |
| Macintosh memory, QuickDraw, resources, clocks and audio | [Runtime helper index](../share/mac-runtime/README.md) |
| Display/hardware framework and deliberate vendor updates | [Framework](../share/framework/README.md) |
| Rectangle chunky-to-planar conversion | [Kalms adapter](../share/kalms-c2p/README.md) |
| Native StuffIt extraction and installation | [Install-data helpers](../share/install-data/README.md) |
| The scripted DOSBox-X: patch series, builder, tree check | [The emulator build](reference/dos-reference.md#the-emulator-build); source in `share/dosbox-x/` and `share/pylib/amigaxdev/dos/dosbox_x.py` |

For implementation changes, inspect the selected source and its `scripts/test_*`
checks; a helper's presence does not prove that a consumer uses it or that an installed
emulator includes a patch. Verify the selected build and capabilities before relying on them.

## Keeping this guide useful

Keep always-read project instructions to rules, current constraints and a pointer to
this index. Store detailed contracts once, next to their topic, with descriptive headings.
Link from workflows rather than repeating the contract. Preserve useful evidence and
limits, but put run diaries, current checkpoints and project-specific plans in the project.
