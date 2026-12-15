# Plan: one shared x86 translator

In progress, in two phases ([before starting](#before-starting)):

- **Now:** [steps 1](#1-baseline-and-inventory) and [2](#2-the-canonical-tree-from-one-port)
  and the real-mode part of [step 4](#4-the-shared-harnesses), built and checked in AmigaXDev
  against exports of the existing ports, which are never written. A new real-mode port that has
  no translator of its own yet takes the canonical tree as its first user
  ([a new port as the first user](#a-new-port-as-the-first-user)).
- **When the owner says so**, after every existing x86 port has finished its current work and
  has a clean tree: their migrations (the migration parts of steps 2 and 3), then steps 5–7.
  Until then each existing port keeps its own translator.

The runtime under the generated code has its own plan, [one shared DOS-port
runtime](shared-dos-runtime.md); the two share the [generated-code ABI](#the-generated-code-abi).

## Goal

One canonical x86 → 68020 translator in AmigaXDev that every x86 port generates its code with,
so that a fix or a speed-up is written once and reaches every port. Each port keeps its game's
facts, its contract choices, its runtime and its byte-identical builds, and takes a new
translator version when it chooses, through its own gates.

Out of scope:

- the runtime under the generated code ([its own plan](shared-dos-runtime.md); its interface
  is the shared [generated-code ABI](#the-generated-code-abi));
- the Amiga platform layer ([the framework](../share/framework/README.md));
- translators for other CPUs.

## Where the translators stand

Each x86 port copied an earlier port's translator ([starting from a sibling
port](playbooks/new-port-playbook.md#starting-from-a-sibling-port)) and changed its copy since:

- **The front end and the small passes change least between copies**: the decoder, IR,
  semantics and reference interpreter, and the flag liveness, compaction, reuse and BP-region
  passes.
- **The lowering is mostly shared.** Its differences are improvements made in one port (string
  fast paths, shifts, multiply and divide, segment loads, dispatch) and contract choices.
- **The program builder (`emit.Program`), the CFG descent and the interrupt-handler proof
  (`irq.py`) differ most.** They hold the game's program structure: the overlay scheme, loaded
  drivers, EMS and display stores. The proof also holds game facts as Python constants: driver
  data slots, segment classes, handler tables and port sets.
- **A 386 translator** for code under a DOS extender extends the same front end with 32-bit
  forms and has its own back end (`lower386`, `prog386`, `support386`).
- **The game reaches the translator in two ways.** One is a model module
  (`tools/<game>_model.py`, imported by `translator/image.py`); the other is `annotations/*.csv`.
  The ports' tests and tools import translator modules by name (`translator.cfg`, `image.M`,
  `emit.Program`, ...).
- **The test harnesses were copied the same way** and differ in every port: the Unicorn binding,
  the x86 and 68k differentials, and the block, walk and sabotage tests.

## Design

### A vendored, unedited copy in each port

- **Canonical tree: `share/x86-translator/`.** `make share` installs it to
  `$AMIGA_SHARE/x86-translator` (`AMIGA_X86_TRANSLATOR`). Its Python package is `translator/`,
  the name the ports already use, so their tests and tools keep their imports.
- **A port holds `translator/` byte-identical to the canonical tree at one AmigaXDev commit.**
  `translator/VENDOR` records that commit and each file's sha256.
- **Not an import of the installed copy.** With an import, a `make share` would change every
  port's generator at once and invalidate every port's generated-file headers (G1). It could
  also change generated code under a port in the middle of a validation. Each port upgrades
  through its own gates, as with the framework.
- **`python3 -m amigaxdev.x86tr`:**
  - `verify PROJECT`: the copy matches `VENDOR`, with no local edits. The port's `gen-check`
    runs it.
  - `diff PROJECT`: the AmigaXDev commits and files since the port's pin.
  - `sync PROJECT [COMMIT]`: replaces the copy and `VENDOR`. It refuses a dirty port tree and
    never touches `port/`, `annotations/` or the model. It also refuses a destination that holds
    files but no `VENDOR` (the port's own code, or a copy made by hand) unless `--replace` is
    given, and always refuses one whose `VENDOR` names another tree.
  - `baseline PROJECT DIR`: runs `make gen` in an export of the port's HEAD and records the
    digests of [step 1](#1-baseline-and-inventory).
  - `fleet TREE PROJECT...`: regenerates each port with a candidate tree in an export and
    reports which generated bodies change. `--gates` also runs the ports' host-only translator
    gates there: the differentials and the block, walk and sabotage tests.

  An export is `git archive HEAD` of the port, unpacked in AmigaXDev's `tmp/`, with the ignored
  inputs `make gen` reads linked read-only (`port.GEN_INPUTS`). The port's own tree is never
  written. An input its session keeps adding to (a trace-runs tree the model globs by name
  pattern) is not fixed: link an APFS clone of it (`cp -cR`, shared blocks, made read-only)
  taken before the builds, so every build of a comparison reads the same inputs.
- **A translator fix is made in AmigaXDev**, with a test that fails without it. Check it with
  `fleet`, commit it, then sync it into the port that needed it. A port never commits an edited
  copy; `verify` fails on one.

### The game's facts live in the port

The canonical tree holds no game fact: no module file names, guest addresses or game segment
values. A port gives them in three places:

- **`annotations/*.csv`, as now.** The tabular facts now written as Python constants move to new
  annotation files:
  - module tags and driver load segments;
  - the interrupt proof's handler table, data slots, segment classes, gates, private stacks and
    port sets.
- **Its image model** (`tools/<game>_model.py`), unchanged; the port's tools use it too.
- **`port/`**, a Python package at the repo root and the port's only translator code:
  - `MODEL`: the model module.
  - `OPTIONS`: the [contract options](#contract-options).
  - The facts that are not tables.
  - The build variants now read from the environment, such as which loaded driver a build
    translates, and test plants.
  - `GEN_INPUTS`: the ignored files `make gen` reads.
  - `VERSION`: the generator name in the G1 header.
  - Hooks: functions the shared code calls at named points, each with a default in
    `translator/port.py`. They are for the rare game rule that is code, not data.

`translator/port.py` loads `port/` and checks that every name the selected options need is
present; generation fails otherwise. The interface starts as the union of what the translators
read from their models today:

- `ROOT`, `SCOPE`, `X86_SCOPE`, `OUT_OF_SCOPE` and `REF`;
- `Module`, `load_modules`, `module_path`, `image_file` and `mz`;
- `entry`, `executed`, `runs`, `residency`, `segments` and `code_ranges`;
- each overlay scheme's names: `MANAGER`, `thunks` and `OVL_TABLE` for a game's own manager;
  `STUBS`, `overlays` and `root_code_segs` for stubs;
- `driver_table`.

The interface grows only through the contract doc. The G1 inputs digest covers the generator
modules, `port/`, the model, the annotations and the module image.

Keep the module and attribute names the ports' tests and tools import (`image.M`,
`emit.Program`, `cfg.build`, ...), or change those imports in the port's migration commit.
`python3 -m translator.gen` selects the back end from the CPU option.

### Contract options

Where ports chose differently, the shared translator implements each choice once, selected by
`port.OPTIONS`; there are no per-port forks. The starting list comes from the contract decisions
the ports recorded in their translator designs:

- **CPU forms**: 8086; 8086 with the 80186 forms; 386, 16- and 32-bit code.
- **Overlays**:
  - none;
  - the game's own manager, reached through thunks;
  - a stub-based manager: Borland VROOMM's stubs and its INT 3Fh trap.
- **Interrupt delivery**: poll points, or asynchronous behind the handler footprint proof
  ([the rules](playbooks/new-port-playbook.md#rules-for-any-generator-or-translator-transpiled-6502-translated-x86)).
- **Display**: stores into A000h marked for the display model, or not.
- **EMS**: page-frame segments held across a run; mappings restored when an interrupt handler
  leaves.
- **Loaded drivers**: translated as modules at their measured segments.
- **Self-modified code**:
  - the cell walk and its cache;
  - entry-guarded forms;
  - operands read live;
  - the form syntax: `ww`, `bb`, `@OFFSET+LEN`.

[Step 1](#1-baseline-and-inventory) settles the final list. Each option is tested in AmigaXDev
on synthetic input ([tests](#tests)). An option or variant that no port uses is deleted.

### Two back ends on one front end

- The decoder, IR, semantics and interpreter take the CPU level (8086, 80186, 386) and the code
  size (16 or 32) as parameters. A form beyond the port's CPU level raises `DecodeError`, as now.
- The real-mode back end (`lower`, `emit`, `irq`, `region`, `reuse`, `compact`, `smc`) and the
  386 protected-mode back end are siblings. Factor out pieces they share, such as the G1 headers
  and checks or the flag helpers, only when both back ends' tests pass unchanged.

### The generated-code ABI

What the generated code requires of the runtime is a shared contract, owned by this tree and
met by [the shared runtime](shared-dos-runtime.md) and, until they migrate, by each existing
port's own runtime:

- the register map and guest memory layout
  ([x86 translated or recovered](playbooks/new-port-playbook.md#x86-translated-or-recovered));
- the state block's equates (`support.py`);
- every `rt_` entry point with its registers, listed with the option that needs it.

The generator emits its `xref`s from that list. A port's link fails on a missing entry point,
as now. The runtime's own contracts stay in
[the runtime under translated DOS code](reference/dos-runtime.md).

### Tests

- **`translator/harness/`**: the shared harnesses, vendored with the translator:
  - the Unicorn x86-16 binding ([its quirks](reference/x86-real-mode.md#unicorn-x86-16-as-an-oracle));
  - the x86 and 68k differentials;
  - the block and walk tests;
  - the sabotage plants;
  - the decoder's Capstone cross-check.

  They keep today's seeds, so the case lists don't change.
- **The synthetic corpora (`space`, `boundary`) run in AmigaXDev's own checks**
  (`scripts/test_x86_translator.py`, within `$AMIGA_JOBS`). The game corpora (`forms`, `blocks`,
  cell walks) run in each port, over its images, through the port interface.
- **`share/x86-translator/testport/`, a synthetic port for AmigaXDev's tests.** It is an MZ
  program built from instructions encoded in Python, with no third-party bytes. It contains an
  overlay of each scheme, a timer handler, an EMS map, a self-modified region and a loaded
  driver. Each option generates, assembles with vasm and runs on the host 68020 core.
- **A lint**: the canonical tree names no module file and no guest address outside `testport/`.

### Fast iteration

A small change must go from edit to verified in minutes, not hours. The shared tools are
built for that from the start, and the new port uses them from its first generated routine:

- **Results stand until their inputs change, mechanically.** A shared result ledger
  (`amigaxdev.ledger`) keys every check by the digest of its declared inputs (files, tool
  versions, its command line) and skips a check whose key has a recorded pass. It records each
  pass's CPU time and bounds a run by CPU time, never wall-clock time, so load from other work
  can't fail a check. `affected` lists the checks a rerun would run. An in-process
  emulator's limit is a watcher thread on `time.process_time()` that stops the one run,
  never a run resumed in slices ([the port playbook](playbooks/new-port-playbook.md)).
  - A declaration is checked against what the run reads: with `--watch PATH`, every Python
    process the check starts logs the files under PATH it reads, and a read no `--input`
    covers fails the run. Watch the inputs checks choose among (`annotations/`, `build/gen`),
    so each check can name the annotation tables it reads instead of all of them, and an
    edit to one table stales only its readers.
  - A check that reads generated code declares `build/gen` and runs with
    `--tool "python3 -m translator.gen --fresh"`: that exits 1 unless every module's
    `; inputs` line is the generator's digest of the current inputs, so a stale `build/gen`
    stops the check instead of letting it pass on old code.
- **Generation is incremental and parallel.**
  - Each function's generated body is cached under a key of the translator tree, the options,
    the function's bytes and the annotations it reads; an unchanged function is not lowered
    again.
  - Modules and functions are generated in parallel within `$AMIGA_JOBS`.
  - The build checks G1 headers and never regenerates a second time to check itself: a
    regeneration check runs once per input change and is recorded in the ledger.
- **Checks are selected from the change, by tool, not by hand**
  ([gate a change by what it can affect](reference/validation-harness.md#gate-a-change-by-what-it-can-affect)):
  - `amigaxdev.x86tr affected [--since COMMIT]` compares generated bodies function by function
    and lists the checks that cover the changed ones, and why;
  - the differentials and block tests run on the changed functions' cases only;
  - a whole-program run (host lockstep, an emulator milestone) runs only if its reference trace
    executed a changed function, which the traces' executed bitmaps say;
  - a change to a contract (the ABI, an option's semantics, the decoder or the IR) widens the
    selection to everything that consumes it;
  - a side table in the generated directory that none of a port's checks read (a report the
    generator writes for a host lockstep the port does not run, such as
    `compute-dropped.csv`) is named with `--ignore FILE` on `affected` and `affected plan`,
    so that adding or changing it is no contract change for that port; a port whose check
    reads the table does not ignore it;
  - this holds only for a check that reaches the translator through generated code it reads.
    A run that uses a second image (a diagnostic build of the same modules) reads it as a
    build product, generated before the run into its own directory and named with a second
    `--gen` on `affected record` and `plan`. A run that calls the generator itself declares
    the translator, the port package and the annotations as inputs (`--rest`, and the
    ledger's `--input` with `--watch`): `--watch annotations/` shows such a run.

  The selection keeps every selected check's oracle and tolerance; it never drops a check
  because it passes.
- **The cheapest discriminating check runs first**, and the selection stops at its first
  failure: lint and unit tests, then the synthetic port, then the changed functions'
  differentials, then host lockstep, and an emulator run only for what the host can't see.
- **The tools themselves are profiled and made fast once**, in the shared tree, so every port
  gains: the generator, the Unicorn harnesses (recorded x86 sides reused across 68k runs),
  shards balanced by their recorded cost.
- **Three tiers**:
  - *change*: the selection above, run before each commit; minutes;
  - *full*: every host gate, run in the background (`amiga_run`) after a translator-wide
    change, its results landing in the ledger;
  - *release*: the full emulator gates, before a release only.

## A new port as the first user

A new real-mode port that has not copied a translator takes the canonical tree as soon as
[step 2](#2-the-canonical-tree-from-one-port) has built it, instead of a sibling's copy:

- it starts with `sync` and a new `port/`, and never holds an edited copy;
- its game facts go to `port/` and annotations from the first generated routine;
- a translator change it needs is made in AmigaXDev, with a synthetic test and `fleet` over the
  existing ports' exports, then synced; the port's session asks for it rather than editing.

It uses the translator only from its static and live map onwards, so until then the synthetic
port and `fleet` are the tree's checks. Its own gates then add a real game's corpora.

## Before starting

The first phase (steps 1, 2 and the real-mode part of 4, built against exports) needs only
the owner's go, which it has. The migrations need:

- The owner says to start them.
- Every x86 port's tree is clean, and its translator gates pass at HEAD. Record any failure; it
  must fail the same way after the migration.
- From its baseline to its migration commit, a port changes nothing in `translator/`,
  `annotations/`, its model or its harnesses. A port that does gets a new baseline.
- Each migration is a commit in the port's own repo, with its conventions, made with the
  owner's go.

## Steps

Steps 1–5 leave every port's generated bodies byte-identical; behaviour changes wait for step 6.

### 1. Baseline and inventory

- **Record each port in AmigaXDev's `tmp/`** (never committed):
  - its HEAD;
  - the sha256 of the body of every file `make gen` writes (the G1 body digest, and the side
    outputs);
  - the sha256 of the linked Amiga and host executables;
  - the translator gates' results and case counts, recorded when the port migrates: its
    tree is clean then and the gates run anyway, so the baseline itself runs only generation
    and the builds.
- **Classify the variants.** For each translator module, function and method, group the ports'
  copies by source hash and classify each variant as one of:
  - identical;
  - a generic improvement that every port should get;
  - a contract option;
  - a game fact;
  - copied code the port never runs.

  The evidence is the port's `docs/upstream.md`, the function's git log and the port's
  translator-design decisions.
- **Gate:** every port has a baseline, and every differing function has a class.

### 2. The canonical tree from one port

- **Choose the base.** Use the real-mode port with the most generic improvements in step 1's
  classification. Copy its translator to `share/x86-translator/translator/`.
- **Move its game facts** into its `port/`, its annotations and the new annotation files; add
  `translator/port.py`.
- **Clean the canonical tree.** Comments and docstrings cite the contract doc, not a port's
  docs, decision numbers or commits. Drop the provenance lines; git holds the history.
- **Build** the test port, AmigaXDev's tests, `amigaxdev.x86tr`, the ledger, the generation
  cache and `affected` ([fast iteration](#fast-iteration)), before the first port uses the tree.
- **Check the base port in an export**: `fleet` with the canonical tree and the base port's
  `port/` (kept in AmigaXDev's `tmp/` until the migration) regenerates byte-identical bodies.
- **Migrate the base port**, in the second phase: `sync`, `port/`, and its `gen` and `gen-check`
  targets, with `verify` added to `gen-check`.
- **Gate:**
  - the base port's bodies and executables equal its baseline, in the export now and in the
    port at its migration;
  - its translator gates pass as at baseline;
  - AmigaXDev's tests pass, and fail on the sabotage plants.

### 3. The other real-mode ports, one at a time

Start with the least divergent. For each port:

- Add its options and variants to the canonical tree. A variant of a shared function stays a
  separate, named variant until step 6.
- Move its game facts to its `port/` and annotations.
- Run `fleet`: every port already migrated still generates identical bodies.
- Migrate the port as in step 2.
- **Gate:** all migrated ports are byte-identical to their baselines, at one AmigaXDev commit.

### 4. The shared harnesses

- **Move the generic tests into `translator/harness/`**, with the Unicorn binding (this does
  open-work item 5). Each port keeps its game-specific tests, which import the harnesses.
- **Gate:** each port has the same pass/fail results and case counts as its baseline, and the
  same plants are caught.

### 5. The 386 translator

- **Merge its front end into the parameterised one.**
  - Gate: every real-mode port's `.ir` listings and bodies are unchanged.
  - Gate: the 386 port's decoder cross-check (every decoded start and the opcode space) and its
    differential pass as at baseline.
- **Add its back end** as the sibling back end, move its facts to its `port/` and migrate it.
  - Gate: its bodies and executables equal its baseline.

### 6. Converge

One change per AmigaXDev commit: either a generic improvement extended to the ports that lack
it, or a variant retired in favour of another.

- **Before the commit:** `fleet --gates` shows which ports' bodies change, and each changed
  port's host gates pass in the export.
- **Each port takes the change with `sync` when its owner says**, with:
  - its full gates
    ([gate a change by what it can affect](reference/validation-harness.md#gate-a-change-by-what-it-can-affect):
    a change to generated code affects everything);
  - an A/B on its benchmark scene ([measurement method](reference/measurement-method.md)).

  A slower result goes back to AmigaXDev as a finding, not as a local edit.
- **Delete each variant no port uses.**
- **Gate:** no transitional variants are left, and every port is on a current AmigaXDev commit.

### 7. Docs and workflow

- **`docs/reference/x86-translator.md`**: the contract, with an index row. It covers:
  - the register map and memory, flags and the ABI;
  - the options and the port interface;
  - G1;
  - how to fix the translator and how to upgrade a port.
- **The porting playbook**: an x86 port starts from `sync` and a new `port/` instead of a
  sibling's translator. The sibling section keeps copying the runtime and the port's own tests.
- **`docs/environment.md`**: `AMIGA_X86_TRANSLATOR` and `amigaxdev.x86tr`.
- **Remove this plan** and its open-work entry.

## Risks

- **Several port sessions editing the canonical tree at once.** One session edits
  `share/x86-translator/` at a time. Check `git status` there first, and commit each change with
  its test.
- **The copies drifting apart again.** Every port's `gen-check` runs `verify`.
- **Options multiplying.** Every option has a synthetic test, an unused one is deleted, and
  step 6 retires the variants.
- **A shared change breaking a port that hasn't taken it yet.** Run `fleet` before each commit;
  ports take new versions through their own gates.
- **The G1 headers change at the migration**, because the inputs digest covers different files.
  Compare bodies and executables, never headers.
