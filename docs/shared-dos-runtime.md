# Plan: one shared DOS-port runtime

In progress, in two phases, alongside [the shared translator](shared-x86-translator.md):

- **Now:** [steps 1–3](#steps) and the device modules a new real-mode port's census needs,
  built and checked in AmigaXDev against exports of the existing ports, which are never
  written. A new real-mode port that has no runtime of its own yet takes the canonical tree as
  its first user ([a new port as the first user](#a-new-port-as-the-first-user)).
- **When the owner says so**, after every existing DOS port has finished its current work and
  has a clean tree: their migrations ([step 5](#5-migrate-the-existing-ports)), then steps 6–8.
  Until then each existing port keeps its own runtime.

## Goal

One canonical runtime in AmigaXDev for the machine under translated real-mode DOS code: the DOS
and BIOS services, EMS, interrupt delivery, the PIT, PIC, keyboard and gameport, VGA and EGA,
AdLib (OPL2) and Sound Blaster, and the platform layer between them and the Amiga. A fix or a
speed-up is written once and reaches every port. Each port keeps its game's facts, its
policies, its game shell and its byte-identical builds, and takes a new runtime version when it
chooses, through its own gates.

Out of scope:

- the Amiga framework (hardware, bitmaps, copper lists, palettes), [already shared](../share/framework/README.md);
- a game's high-level replacements (its native routines, driver skips, effect capture), which
  stay in the port behind [hooks](#the-games-facts-and-policies-live-in-the-port);
- the 386 runtime's code ([step 7](#7-the-386-runtime) shares its device semantics only).

The contracts this runtime implements stay in [the runtime under translated DOS
code](reference/dos-runtime.md); this plan is about one copy of the code.

## Where the runtimes stand

Each real-mode port copied an earlier port's runtime and changed its copy since, so every copy
of every runtime file now differs:

- **The generated-code contract is the same in all of them**: guest RAM byte-reversed below
  `a6` with a state block after it, the register map, the accessors, and the `rt_` entry points
  ([x86 translated or recovered](playbooks/new-port-playbook.md#x86-translated-or-recovered)).
  The entry list differs by the devices and options each port uses.
- **The platform interface (`plat_*`) is a common core** (files, calendar, timer rate, present,
  palette, service, log, exit) plus optional parts: PIT count, VGA status, the DSP block and
  its IRQ, extra file services. The host build's `plat_*` stubs differ only by which parts
  exist.
- **The machine, DOS, keyboard and port code are mostly generic**; the game facts in them are
  data: the executable name and launch path, the environment, the IVT and BDA snapshots of the
  reference, the initial registers, the EMS page counts, the directory name.
- **Fixes sit in one or two copies.** Examples, without the ports' names:
  - a counted IRQ0 tick ring;
  - IRQ 7 counting the DSP block ends it owes;
  - the DSP busy bit alternating on status reads;
  - DAC writes that only mark a frame when they change an entry;
  - I/O windows that flush the DAC and dirty rows;
  - no timer or IRQ 7 while the vertical blank runs;
  - a Sound Blaster block queued behind the playing one, so tails aren't cut;
  - a hashed FM loop-cache index;
  - two FM effect-render fixes;
  - per-field FM vibrato and tremolo;
  - the FM checker's vibrato-free pitch oracle and low-pass.
- **EMS has three memory models**, each chosen by measurement for its game: map by copy;
  copy-free with lazy frame pages and per-access guards in generated code; copy-free with the
  frame checked at segment loads.
- **The frame boundary is game behaviour**: a graphics driver's return plus the mouse poll,
  listed stores into the display segment, or the CRTC start and a copy's return.
- **The audio pieces were copied the same way**: the FM re-hoster, its effect renderer and
  checker, the Sound Blaster player and cache, the Paula backend. Effect capture runs each
  game's own driver and is a game fact.

## Design

### A vendored, unedited copy in each port

The same scheme as the translator ([its design](shared-x86-translator.md#a-vendored-unedited-copy-in-each-port)):

- **Canonical tree: `share/dos-runtime/`**, installed to `$AMIGA_SHARE/dos-runtime`
  (`AMIGA_DOS_RUNTIME`). A port holds `src/runtime/` byte-identical to it at one AmigaXDev
  commit, recorded in `src/runtime/VENDOR` with each file's sha256.
- **`python3 -m amigaxdev.dosrt`** has `verify`, `diff`, `sync`, `baseline` and `fleet`, as
  `amigaxdev.x86tr` does. `fleet` builds each port's Amiga and host executables in an export with
  a candidate tree and reports which change.
- **A runtime fix is made in AmigaXDev**, with a test that fails without it, checked with
  `fleet`, then synced. A port's build runs `verify`.

### The game's facts and policies live in the port

The canonical tree holds no game fact. A port gives them in `src/port/`:

- **`port_config.h`**: the options below, the sizes (EMS pages, store pages, guest bytes) and
  the names (executable, launch path, directory).
- **`port_data.c`**: the reference's snapshots as tables: environment, IVT, BDA, the EMS
  answers, the BIOS ROM bytes a game reads, the initial registers.
- **Hooks**, each with a default in the tree that stops loudly:
  - the frame and present policy (which event ends a frame);
  - the INT 21h functions enabled beyond the common set;
  - a device register whitelist (any other write stops);
  - the game's high-level entries and their `rt_` names;
  - the audio source chain (which effect, sample and FM sources feed Paula, in which order).
- **The game shell** (the Amiga `main`, `plat_present`, `plat_palette`, the options and
  arguments), as now.

`src/runtime/port.h` declares the interface, and the build fails on a missing name. The
interface grows only through the contract doc.

### Options

Where ports chose differently, the tree implements each choice once, selected at compile time
in `port_config.h`, so an unselected choice compiles to nothing and a migrated port's
executables stay byte-identical. The starting list:

- **Interrupt delivery**: poll points, or asynchronous IRQ0 behind the translator's footprint
  proof; IRQ1 to the BIOS or to the game's own INT 09h; IRQ 7 from the DSP block clock.
- **EMS**: none; map by copy; lazy frame with guards; lazy frame checked at segment loads.
- **Video memory**: chained mode 13h; planar VGA; planar EGA. A changed-block present.
- **Devices**: the gameport, the keyboard controller, the OPL timers and status, the DSP and
  its 8237 channel, the PIT count. The gameport's read count either runs with IF clear, or
  with IF set and a tick check, where validation delivers IRQ0 at the read the reference
  took it in ([the gameport](reference/dos-runtime.md)).
- **Frame pacing**: none, or a pass limiter over the exact IRQ0, its rate taken from
  measurement; later a seam where a port runs its simulation at a fixed step and renders
  separately, interpolating between world steps. The interrupt timing the game sees stays exact
  either way. The limiter waits inside the game's own tick-wait loop, at a site the port names,
  so that:
  - the ticks that elapse in a pass stay the game's input (a game may scale its controls by
    them), and match the reference pass for pass in validation runs;
  - work the wait loop does on every iteration still happens, e.g. a random-number generator
    stirred while waiting, whose step count then depends on host speed. In free play any count
    is the original's own behaviour; a validation run replays the reference's count per wait
    from a file, or compares from a captured generator state.
- **Pointer**: none, or the hardware-sprite pointer.
- **FM**: the effect tick rate, the level shift, per-field vibrato and tremolo, the effect-render
  fixes. A version key for cached renders covers them.

An option no port uses is deleted.

### Modules

- **The ABI** (`rt_abi.h`, `rt_entry.s`): layout, state block, accessors, dispatch, faults,
  interrupt and I/O entry points. Its version is the translator's [generated-code
  ABI](shared-x86-translator.md#the-generated-code-abi): one AmigaXDev commit pins both, and
  generation and the link fail on a mismatch.
- **Machine** (`machine.c`, `irq.c`): EXEC, PSP and MCBs from the port's tables; the IVT; the
  counted tick ring, poll points, asynchronous IRQ0, the IRQ1 and IRQ 7 gates, the PIC mask; the
  BIOS tick; the bench.
- **Services**: `dos.c` (the union of the INT 21h functions the ports implement), `bios.c`
  (INT 10h, 15h, 16h, 1Ah), `ems.c` (EMS 4.0).
- **Devices**, one file each: `pit.c`, `pic.c`, `kbc.c`, `gameport.c`, `opl.c` (the register
  file, key-on edges, timers and status), `sb_dsp.c` (DSP, 8237 channel 1, the IRQ 7 clock).
- **Video**: `vga_dac.c` (DAC, dirty rows, the present scheduler), `vga_planar.c`,
  `ega_planar.c`, `pointer.c`.
- **Audio** (this absorbs [open-work item 2](open-work.md)): `fm_paula.c` and its 68020 inner
  loop, the prerendered effect player over a normalised driver-state struct, the Sound Blaster
  player and block cache, the voice allocator that lends Paula voices to samples, and the Paula
  backend's staging and source chain.
- **Platform**: `amiga_platform.c` (files in the takeover's I/O windows, the CIA timer, the DSP
  block timer, the beam status, the key script, the vertical-blank interlock), the Amiga input
  translation, and a `host.s` generated from `platform.h` and the selected options.

### Tests

- **Host unit tests** in AmigaXDev's checks, per module, on the host 68020 core and in host C:
  the services against recorded reference service logs (`svc`/`svc_ret`,
  [the DOS reference](reference/dos-reference.md)), the device state machines against scripted
  port sequences, EMS against the reference's answers.
- **The synthetic test port** of [the translator plan](shared-x86-translator.md#tests) links
  with the runtime and runs on the host core: EXEC, a timer handler, an EMS map, a keyboard and
  gameport read, a DAC fade, a DSP block. Each option builds and runs.
- **The audio oracle**: the FM checker, the effect checker and the Nuked OPL renderer, built
  against a vendored, pinned Nuked OPL with its licence. Tolerances: level within 3 dB, pitch
  within 10 cents, with each check's thresholds; the planted defects (pitch, level, end, fade)
  must fail.
- **A lint**: the tree names no game, no guest address and no executable outside `testport/`.

### Fast iteration

The runtime uses the translator plan's [fast iteration](shared-x86-translator.md#fast-iteration)
tools: the ledger, the tiers and selection by tool. For a runtime change, `affected` selects:

- the changed module's unit tests and the synthetic port's options that compile it;
- the whole-program runs whose reference traces reach the changed code: the services, ports and
  interrupts the traces' service logs and port aggregates record (a DSP change runs only the
  milestones that touch the DSP);
- everything, for a change to the ABI, `port.h` or the platform interface.

Only changed objects are rebuilt, and a port's host and Amiga links reuse the rest.

## A new port as the first user

A new real-mode port that has not copied a runtime takes the canonical tree:

- **Modules arrive as its census needs them**, in the order of its gates: the machine and DOS
  services for its first host run, then the timer, keyboard, video and sound devices it uses.
  Each arrives with tests in AmigaXDev and is checked in the port against its reference.
- **Its game facts go to `src/port/` from the start.** Its session reports the device facts
  its census measures (ports, registers, modes, rates, the driver's interface) and asks for
  what it needs. This session builds the shared parts and does not edit the port.

## Before starting

The first phase needs only the owner's go, which it has. The migrations need what [the
translator's](shared-x86-translator.md#before-starting) need: the owner's go, a clean tree, a
baseline, and no runtime change in the port between its baseline and its migration commit.

## Steps

Steps 1–5 leave every existing port's executables byte-identical; behaviour changes wait for
step 6.

### 1. Baseline and inventory

- **Record each port** in AmigaXDev's `tmp/`, with the translator's baseline: the sha256 of its
  Amiga and host executables and of each runtime object, and its runtime tests' results.
- **Classify every differing function** as for the translator: identical, a generic
  improvement, an option, a game fact, or dead code. The evidence is each port's
  `docs/upstream.md` and the function's git log.
- **Gate:** every port has a baseline, and every differing function has a class.

### 2. The canonical tree from one port

- **Base**: the real-mode port whose runtime has the most generic improvements in step 1.
  Copy its runtime, move its facts to its `src/port/`, add `port.h` and the options it uses.
- **Check it in an export**: `fleet` builds the base port with the canonical tree and its
  `src/port/` (kept in AmigaXDev's `tmp/` until the migration) into byte-identical executables.
- **Gate:** the host executable and objects are byte-identical, the Amiga executable's loaded
  hunks are identical, and every Amiga object is identical in every section but `-g`'s
  `.debug*` (moving a fact out of a source shifts its line tables; `fleet` reports those as
  debug-only); AmigaXDev's tests pass and fail on their plants.

### 3. The other ports' improvements and options

One port at a time, least divergent first, in an export only:

- add its options and its generic fixes as named options, off where the base lacks them;
- move its facts to a `src/port/` kept in `tmp/`;
- **gate:** `fleet` builds every port handled so far byte-identically.

The audio modules go through the same steps.

### 4. The new port

Runs alongside steps 2 and 3, from the new port's first host run
([above](#a-new-port-as-the-first-user)). The options it selects are the generic improvements,
not the older variants.

### 5. Migrate the existing ports

With the owner's go and a clean tree, one port at a time: `sync`, its `src/port/` from
`tmp/`, its build targets with `verify`. **Gate:** its executables equal its baseline and its
gates pass as at baseline.

### 6. Converge

One change per AmigaXDev commit: a generic improvement turned on for the ports that lack it, or
a variant retired. Each port takes it with `sync` when its owner says, with its full gates and a
matched A/B on its benchmark scene ([measurement method](reference/measurement-method.md)). An
EMS model or video model chosen by measurement stays an option.

### 7. The 386 runtime

Its guest memory is little-endian and flat, so its code stays separate. Share what is semantic:
the reference constants, the INT 21h file-service logic over an accessor interface, the
gameport, keyboard-controller and DSP state machines, and the planar VGA core, each with one
test suite run against both memory contracts.

### 8. Docs and workflow

- **`docs/reference/dos-runtime.md`** gains the module list, the options, the port interface
  and how to fix the runtime and upgrade a port.
- **The porting playbook**: a DOS port starts from `sync` and a new `src/port/`; the sibling
  section keeps copying the game shell and the port's own tests.
- **`docs/environment.md`**: `AMIGA_DOS_RUNTIME` and `amigaxdev.dosrt`.
- **Remove this plan** and its open-work entry.

## Risks

- **The ABI drifting from the translator.** One AmigaXDev commit pins both; generation and the
  link check the version.
- **Options multiplying.** Every option has a test, an unused one is deleted, and step 6 retires
  variants.
- **A new port's needs shaping the tree around one game.** Each module is written from the
  reference's behaviour and checked on the synthetic port, and the port's specifics go through
  hooks and data.
- **Speed.** Compile-time options keep unselected code out; a change that slows a port's
  benchmark goes back to AmigaXDev as a finding.
- **Byte-exact reference data.** The snapshots are per game and per reference configuration;
  they are data in the port, never defaults in the tree.
