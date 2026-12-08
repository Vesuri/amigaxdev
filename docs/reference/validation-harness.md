# Validation harness

How a port proves that it does what the original does. The rules were learned on ports
from several original platforms. Related docs:

- [Native port validation](../native-port-validation.md): crash dumps turned into
  regressions, installer updates and release archives.
- [Measurement method](measurement-method.md): performance numbers. Most of its rules on
  verifying an instrument apply to oracles too.
- [Fixed-time simulation](../playbooks/fixed-time-simulation.md): timing departures.

1. [Ground truth](#1-ground-truth)
2. [Levels of evidence](#2-levels-of-evidence), including [which checks a change needs](#gate-a-change-by-what-it-can-affect)
3. [Routine differentials](#3-routine-differentials)
4. [Fixtures: what to randomise](#4-fixtures-what-to-randomise)
5. [Results, not implementation details](#5-results-not-implementation-details)
6. [Sabotage every gate](#6-sabotage-every-gate)
7. [What a differential cannot see](#7-what-a-differential-cannot-see)
8. [Whole-program determinism](#8-whole-program-determinism)
9. [Behaviour against the reference](#9-behaviour-against-the-reference)
10. [On-target checks](#10-on-target-checks), including [the user’s route](#exercise-the-users-route-as-well-as-isolated-fixtures)
11. [Pictures](#11-pictures)
12. [The faithfulness seam and deviations](#12-the-faithfulness-seam-and-deviations)
13. [Coverage](#13-coverage)

## 1. Ground truth

**Tests, not confidence, settle correctness.** Ground truth is the original program under a
reference emulator. Never compare the port with itself or with a host approximation. A layer
cannot prove itself by agreeing with another layer derived from the same source.

| Original | Reference |
|---|---|
| BBC Micro 6502 | jsbeeb, scripted; cycle counts read from the CPU |
| Atari 8-bit 6502 | atari800 in FIFO mode, RAM dumps |
| DOS x86 | the shared scripted DOSBox-X (`$AMIGA_DOSBOX_X`), plus the game's own patches where it needs them; Unicorn x86-16 as the instruction oracle |
| Classic Macintosh 68k | MAME with an `mdc48` card and the System the game needs: `maciici` with 7.5.5, `mac2fdhd` with 6.0.8 ([the Macintosh reference](mac-reference.md)) |
| 68008 arcade board | MAME footage and board evidence; a host Musashi model as the executable reference |
| GameMaker (Windows) | The Windows build and its VM bytecode; decompiled GML is only a readable hypothesis |

Rules for reference runs:

- **Run the reference headless.**
  - MAME: `SDL_VIDEODRIVER=dummy`, `-window`, and explicit `-cfg_directory` and
    `-nvram_directory`, so no state leaks into the repo. `-video none` alone still opens a
    fullscreen window.
  - Bound every run with a timeout and stop only your own process.
- **Keep the reference instrumentation in the repo,** as patches to the emulator or as
  scripts in its scripting language. Record what each milestone saw:
  - executed addresses and block entries, direct and indirect edges;
  - interrupts with their registers, port events and code-region writes;
  - file events and frame-buffer or state hashes.
- **Run two CPU personalities when the binary probes the CPU** (286 and 386 for a DOS game).
- **Keep a lossless seam beside every normalised view.** That means the exact instruction
  stream, VM assembly or resource metadata next to the decompiled or transliterated form, so
  decompiler errors stay auditable.
- **An image built from the disc does not model registers or OS-left state.** The stack
  pointer, zero page and workspace the OS hands over are provisional until measured on the
  reference (a 6502 `S` inherited as `$F8`, while a zeroed global gave 0).

## 2. Levels of evidence

Each level answers a different question. None alone proves whole-game fidelity.

| Level | Proves | Blind to |
|---|---|---|
| Instruction semantics: random legal states in an independent oracle against the IR or generated code | Each instruction and lowering | Composition, devices, timing |
| Routine differential: twin against oracle over fixtures | One routine's contract on the host | The target, endianness if run little-endian, anything the two sides share |
| On-target in-process differential | The replacement on the real CPU, and its cost ratio | Inputs the run never produced |
| Whole-program determinism: RAM at frame N against a recorded reference | Changes that move the oracle too (generator, CPU model, memory layout) | Anything the recorded trajectories never reach |
| Behaviour against the reference: milestones, lockstep, picture comparison | The port computes what the original computes | Paths no scenario drives |
| Gameplay regression suites with explicit success records | Lifecycle paths still complete | Fidelity of what they pass through |
| Linked-ELF checks under a CPU oracle | The assembly actually linked | DMA-era timing |

### Gate a change by what it can affect

| Change | Evidence |
|---|---|
| documentation | link and syntax checks |
| pure helper | host checks with boundary and rejection cases |
| loader or binary hook | original-byte guards, register/CCR preservation, bounded native completion |
| new service | original arguments and results, native call-site acceptance |
| display / audio | matching game state, full viewport or event/voice contracts on the target |
| performance | matched scenario in guest ticks or fields, pinned CPU model, profiling overhead stated |
| installer / release | extraction hashes, real Installer run, WHDLoad execution, independent archive check ([native port validation](../native-port-validation.md)) |

**Scope validation by dependency** once the full gate set takes hours. Run the checks the
change reaches through its callers, consumers and shared contracts, and say which and why
before running them; broaden when memory, flags, control flow or interrupt contracts change.
Keep every selected check, oracle and tolerance: scope by dependency, never by whether a test
passes. Green results for unchanged inputs stand, mechanically: run each check through
`amigaxdev.ledger` with its inputs named, so an unchanged check prints its recorded pass
instead of running, and with `--watch` over the inputs checks choose among, so a check that
reads one it doesn't declare fails instead of standing while that input changes. A project
states the rule in its `AGENTS.md`.

## 3. Routine differentials

- **Rewrite in small byte-identical steps.** Turning a transliterated routine into clean C is a
  loop: verify the disassembly, splice the new body in by line, run the routine's differential,
  commit. One routine per commit, each independently green. The ways a green step still
  breaks at runtime are the fixture rules below: an argument in a register the fixture never
  varied, a gating byte that left a branch unexercised, a live exit register filed as incidental.
- **Fixture or fail.** A validated name with no fixture fails the run. A run with zero
  comparisons is a failure (one printed PASS with none).
- **Compare the complete live-out**, not just memory:
  - declared live registers and flags;
  - the sequence of hardware writes, because order is semantic;
  - traps, OS calls and stack.

  A memory-only diff passed 4 of 9 sabotages of a routine that writes the video chip twenty
  times a call.
- **No "incidental difference" bucket.** Each fixture declares its live exit registers and
  flags. Declared ones are hard failures; undeclared ones are asserted dead. An "incidental"
  exit `A=0` shipped a live bug.
- **Mask undefined flags rather than canonising them**.
- **A fast path that bypasses the traced interface must trace itself.** Otherwise the twin is
  validated on the writes it did not optimise.
- **Count unhandled traps (self-modifying-code sites, unknown calls) in both directions:**
  zero over legal cases, nonzero over illegal ones. An oracle that aborts on the first trap
  makes the path untestable.
- **Run the differential big-endian, or lint wide aliases of little-endian guest RAM.** A
  green host run with garbage on the target has happened.
- **Two adjacent asm twins may pass values in registers instead of through guest memory,** but
  keep the shim seam so the C oracle stays reachable through the memory path, and write down the
  precondition the callee inherits, such as which registers arrive zero-extended.
- **A shim or seam reproduces every register and flag its callers read,** transitively, even
  when the native core no longer needs it.
  - A hook seam hands over every register live at that address, not only what the default
    callee reads. A stale Y caused a months-long corruption.
  - Treat an OS call as clobbering everything its contract doesn't preserve.
  - Flags can escape a routine.
  - A trap happens at the guest instruction boundary, after the stores before it.
- **Keep the oracle independent of what is being tested.** A transliteration generated by
  the same transpiler as the twin cannot see a transpiler change. The original bytes under
  Unicorn against generated 68020 code under a second engine can.
- **For a replaced 68k routine, the oracle is the original's own code under Unicorn's M68K.**
  This holds for a WHDLoad slave's replacement loops as for a port. Load the original's bytes
  (from the unpacked executable's hunks, relocated, or a Chip dump) with its tables, assemble
  the replacement from the slave's source, and run both on 20,000–30,000 random inputs
  (random registers, those the routine is said not to read included). Compare every live
  register, N/Z/V/C and the memory or pens written; prove the check with three deliberate
  faults. Whole-frame comparisons cannot do this when the replacement changes the frame
  rate and the frame rate moves the player: 93 of 96 frames differed for a faster floor loop
  alone. Unicorn keeps translated code after `uc_mem_write`: run each code version on a fresh
  engine, or flush (`UC_CTL_TB_FLUSH`) after every patch
  ([Unicorn quirks](x86-real-mode.md#unicorn-x86-16-as-an-oracle)).
- **Audit the architecture, not just the output.** Reject generated code for:
  - unexpected guest-context traffic, helper calls or flag materialisations;
  - dispatcher exits.

  Count interpreter and fallback entries in production scenarios, and fail on an unexpected
  one.

### Integer and FPU replacements

For native arithmetic replacements, compare complete output arrays, clipping and
saturation, signed overflow, GPRs, CCR and preserved FPU state (FP registers,
FPCR, FPSR and FPIAR). Include boundary operands, rounding modes and fallback
conditions, not just operands from one flight. Mask only architecturally undefined
storage, such as padding words in extended-precision memory values; do not waive
numerical or control-state differences. Original guest execution plus an independent
integer oracle works, with deliberately corrupted outputs to check the checker.

Integer code can replace floating point exactly when it proves its own result or falls back:

- **Certify or fall back.** A routine whose result is narrowed to binary32 at once (trig,
  atan) can be computed in wide fixed point and accepted only when no binary32 rounding
  midpoint lies within a margin (2^-50) of it; otherwise call the original routine. Verify
  exhaustively over the domain the game uses (every binary32 radian in [2^-10, 8): 218M
  results, 273 sent to the original); dropping one series term must fail the check. One
  port went from about 94k to 7.4k cycles a call.
- **Fixed-point running sums with a proven bound.** Keep a value's exact start and a Q32
  running sum, and prove the drift after n sums (within 2n+2 units, with starts and steps
  gated). While every decision that reads the value (a comparison, a pixel rounding, an
  integer part) is clear of the bound, use the sum; otherwise replay the n binary64 sums once
  and continue in binary64. Settle at step time, not draw time, or a value on a tie replays
  at every draw. Test against a twin record kept in binary64; a zero bound must fail.
- **Convert stored state, not function boundaries.** Converting to fixed point on entry and
  back on exit cost as much as the binary64 it replaced. Convert each family of stored state.
- **Draw random operands from an LCG's high bits**: its low bit alternates, so a fixed number
  of draws per case gives degenerate inputs.

## 4. Fixtures: what to randomise

**Randomise by default.** Randomise the whole guest state, including gating bytes, and
decorrelate flags from values. Otherwise a branch stays untested because its gate happened
to be zero in every hand-written case.

**The domain rule.** A fixture models the inputs the game actually uses, not every possible
input (a user decision). Narrow a byte only to a representation invariant you can state:
"packed BCD", "index < 21", "pointer in this table".

- Write the invariant at the fixture, together with its writer.
- If it is ever violated at run time, the defect is in that writer.
- If no writer exists, the invariant isn't real; go back to random bytes.
- Control flow must still go both ways.
- The tell that a fixture is too wide: the harness is the only reason the twin isn't written
  the obvious way. One port reimplemented NMOS decimal `ADC` in software before narrowing to
  valid BCD let one `ABCD` do it.

**A random pre-state can be systematically degenerate**:

- A random self-modified byte in a callee can hang the oracle (a branch to itself) or exit at
  once and starve the routine under test. Plant the original's bytes at the callee's sites.
- Uniform bytes are not boundary coverage. Draw boundary values explicitly, and hold a gating
  cell in its interesting range for a third of the cases.
- An equality against a computed value is reached about once in 256 cases. Add explicit
  equality, wrap, `$FFFF` and zero-count cases.
- A callee can loop forever on states the real tables never produce. Exclude them, and say
  why at the point of exclusion.

**State the fixture cannot vary**:

- Values a shim reseeds on every call are invariants of every case. Code conditioned on them
  is unreachable from the harness, so test it through determinism or the picture instead.
- Platform-layer state is pre-state too: an emulated OS cursor, an unwind flag, a relocated
  global. Reset it per case.
- One global PRNG shifts every later fixture's coverage when a fixture is added. Reseed per
  fixture, and never call a reseeding helper in a loop condition.
- A fixture whose oracle and twin read different representations stages both from one value.
  For example, write a distance and the original's float of it, using the real tables.

## 5. Results, not implementation details

"Faithful behaviour from the user's point of view, not exact replication of the original
architecture" (a user decision). The differential pins results the rest of the program
and the player can observe, not the transliteration's working notes.

**Implementation details, and ignorable:**

- scratch cells nothing outside the routine reads;
- registers and flags dead at exit;
- the order or count of writes to a cell whose final value matches.

**Results, and exact:** every cell any other code reads. A written reader audit decides
this, and it must include:

- the transliterated code, through hooks and re-entry on every variant (circuit, level,
  mode);
- the next pass, because one producer's scratch is the consumer's input;
- attribution on the authentic engine under the reference emulator, which reaches arms the
  port's scenarios don't.

**Using the ignore list:**

- Use it only for proven-dead cells, scoped to the one fixture, with the proof next to the
  entry. Adding an address to make a test pass launders a faithfulness bug into a green run.
- A whole-RAM determinism check has no ignore list. A dropped scratch write is re-recorded
  there with the reader audit quoted in the commit.

**Tolerances.** An accepted numerical departure (say one `DIVU` instead of the original's
truncated-divisor quotient, ±1 LSB) uses a tolerance hook, not an ignore mask.

- Check in the space where the error model is exact: the twin exact to the true quotient,
  the oracle within its derived slack. A ±N band on an output is not that check.
- Derive the bound, and tighten it where the arithmetic allows.
- The tolerance must fire, print its census, and be sabotaged at bound + 1.
- The picture gate confirms that the departure is the one the user accepted. Classify every
  new differing pixel.

## 6. Sabotage every gate

**A first-run PASS is indistinguishable from blindness.** Inject a few deliberate defects
into every new gate, oracle, fixture and tolerance. Confirm that each fails, then remove
them.

**A sabotage must be reachable in value space.** Moving a threshold to a value the program
cannot produce proves nothing. Check parity, masks, floors and BCD constraints (`>= $28`
becoming `>= $27` on an always-even value).

**When a sabotage survives,** the explanations are:

- the fixture never reached the code: probe what the pre-state actually became;
- the effect is provably unobservable: prove it by reading the callee, and record the proof
  at the code;
- the output heals itself: later writes overwrite the disagreement, so steer the pre-state
  into the real table ranges and run more cases;
- the oracle shares the input the defect lives in: see §7;
- no input ever reaches the path: a decoder's rare branch (a full table, a mode switch)
  that the pinned data never takes. Measure which paths the pinned inputs take. Make the
  rest loud refusals rather than untested code, and sabotage the refusal's condition so
  that it must fire.

**A sabotage run can lie**:

- **Stale binary.** Unrelated defects report identical small mismatch counts. Remove the
  object and binary before every sabotage build.
- **Saturation.** A count equal to the total case count is every case failing, which is
  honest. Tell it apart from staleness by the first differing byte.
- **Concurrent edits.** A sabotage script that restores the source clobbers edits made while
  it ran.

**A control the gate erases is not a control.** Ask where in time and space the defect is
observable, and compare that with where the gate samples:

- an end-of-run dump misses a one-time prologue effect or a mid-run transient;
- a screen dump misses a cell the frame repaints;
- a picture gate over some lines says nothing about the others.

**A plant needs its path exercised.** Count visits to the path a plant breaks and assert a
floor, so a fixture change cannot silently turn the plant into a no-op (a deferred-present
count was added after one plant escaped).

**A harness around production source rots with it.** A test that compiles the production file
against a stub header breaks as soon as production gains a dependency, and nobody sees it unless
that test is in the gate set for every change to the file (one stopped compiling with a pointer
change and was found only by a later display change).

Change an input rather than a result, and verify the control per gate. Read the gated count,
not the printed listing. Compare summary counts before per-line listings, and never diff two
runs captured with different amounts of output.

## 7. What a differential cannot see

- **A differential is blind to what its two sides share,** in code or in input.
  - A re-decode check that calls the same expansion leaf cannot see a bug in that leaf.
  - A classification derived from an input both sides read is wrong identically on both
    sides.

  Name the shared thing, state the oracle's scope at the oracle, and gate that thing another
  way: by argument, by the picture, or by a path that doesn't consult it.
- **A pass is a pass over its window.** Run a new oracle for at least twice the window that
  first reached every arm it guards. Bisect only with the trajectory pinned (a
  2500-field PASS has failed over 5000 fields).
- **Oracles over the same rows share their scope exclusions,** with the reason stated at
  each one.
- **A derived table needs a staleness guard,** not just a regeneration command. Regenerate
  it and fail on any difference.
- **Never compare memory or pictures between builds of different speed** at a fixed field
  count. The simulation has advanced to a different place. Use an in-process oracle.
- **A guard that works may be the bug.** When a check behaves as designed but the behaviour is
  still wrong, test whether the check itself suppresses the corrective action. It is the same
  family as caching a write-only register ([Amiga hardware](amiga-hardware.md#write-only-registers)).

## 8. Whole-program determinism

- **Keep runs deterministic:** a fixed-seed PRNG, no wall clock, no `rand()`. Anything the
  harness emulates must behave identically for twin and oracle, or the differential compares
  two machines.
- **Drive the real engine for N frames with the clock pinned,** dump all guest RAM, and
  require byte equality with a recorded reference. This is the gate for changes that alter
  the oracle as well as the twin: the generator, the CPU model, the memory representation.
  It is also the gate for drivers that can have no fixture.
- **Record several trajectories, because one trajectory is not a workload.** A driving game
  records parked, driving, steering, each session kind and a crash. A missing engine-sound
  step was identical when parked and failed when driving.
- **Check that the gate can fail:** an unpinned clock diverges, and two configurations never
  compare equal. A wrong flag rule can hang the run instead of diverging, so a run that never
  reaches its dump is a failure.
- **Draw random cases from the values the game produces.** Find every writer of each input
  and pin the ones it never sets. A differential test that randomised two words the game
  never writes (always 0 there) caught a deliberate one-instruction bug in 3% of cases; with
  them 0, as in the game, in 20-43%. Break the replacement on purpose, once per path, and
  check that the test fails.
- **Record only from a clean tree, after the change is proven correct.** Re-record, clean,
  and check again: a sound reference survives a clean rebuild. A record taken after a
  differently flagged build fails consistently, with the same byte count from any build, and
  reads like a real regression.
- **Never re-record to make a failure pass.** Record baselines before changing the generator
  or CPU model, and compare all affected trajectories afterwards.

### Cached boot images are part of the fixture

A seed HDF contains the installed slave, startup command and WHDLoad CUSTOM options.
Changing a host-side slave or option does not change a reused image. Key seeds by
build and option hashes, or regenerate them whenever either changes. Verify loaded
patch bytes as well as launch metadata. Reuse a seed only for the same configuration;
a same-length live patch is an alternative for an isolated routine comparison, with
cache publication handled explicitly. Apparently valid A/B runs have booted the same
options from a shared seed.

### Retaining evidence without retaining every scratch file

Separate immutable inputs and useful evidence from reproducible scratch output.
Keep build hashes, commands, tapes, summaries, screenshots, required raw captures
and tools. Mark generated boot disks and temporary memory-discovery dumps as
rebuildable; delete them only after checking that no active run uses them. Preserve
any unique saves or input data before removing a disk image. Measure allocated disk
space, since sparse image sizes can overstate physical use.

Record what was removed and which checks now require a rerun. Seed loaders must
check image existence, not just the containing directory. Do not delete traces or
oracle inputs merely because a summary exists if those files are needed to reproduce or audit the result.

## 9. Behaviour against the reference

**Milestones and replays**

- **Compare named milestones and comparable outputs:**
  - guest state, video state, sound and device events;
  - files and control-flow landmarks.

  Every negative observation needs a positive control proving execution reached the
  surrounding path.
- **Replays:** use fixed ticks, controlled RNG seeds, recorded input edges and compact state
  digests. Compare persistent state and important events, not only screenshots.
  Compare digests at identical ticks. Both CPUs must use the same precision policy (for
  example, a table against a portable atan).
- **A milestone may start from files the owner supplied** (a recorded film, a save). Pin
  each by SHA-256, never commit it, and place it beside the installation in every harness
  (the reference, host lockstep and the Amiga replay) with one fixed modification time. The
  game sees the file's date through find-first and file-time calls, so a copy stamped with
  the copy time diverges.
- **Different CPU speeds need not show identical intermediate frames.** Capture state pairs.

**Lockstep against the reference**

Replay the port's run on the reference, frame for frame:

- Log every input poll with the question asked and the answer given.
- Log every read of an entropy source, such as a cycle-timed VIA timer. The reference
  answers each poll from the log, and the replay stops at the first poll that asks a
  different question, because that means control flow diverged.
- A diff tool names the first frame where the state differs.

Making two machines agree took several fixes, each one found as a measured divergence first:

- force lottery values, such as the starter's random catch;
- replay the entropy reads;
- align defaults the two front ends set differently (a car's wing angle, which feeds grip);
- build with the original's exact arithmetic, because the physics read the picture and a
  one-pixel edge shift became a different trajectory.

State each excluded region at the comparison tool, with the reason:

- scratch cells the port doesn't reproduce;
- OS workspace;
- interrupt-rate counters;
- stale slots past live cursors.

**Driving the game for coverage**

- **An autopilot that reads only the game's own state** and presses the player's keys changes
  no engine code and stays deterministic. It reaches corners, crests and whole laps that
  straight-line trajectories never see.
- **Gameplay regression suites:** each case requires its own success record, rejects loud
  stops, and cannot pass by timing out. A fixture that places state at a decoded checkpoint
  proves that path, not uninterrupted play.
- **A demo is a performance workload, not proof of playable controls.** A racing game's
  demo and state oracles passed while ordinary throttle from rest failed. Exercise
  real press/hold/release combinations through the emulator's native input path and verify
  resulting player state: launch, braking, coasting, steering, manual gears and restart.
  Do not substitute direct writes to game control variables. Log actions and release held
  inputs on cleanup. The native builds' `monitor key`, `mouse` and `input` do this; see
  [harness commands](headless-fsuae.md#harness-commands-native-builds), and check the build
  with `require_harness` before relying on them.
- **Use a known broken build as an input-regression control.** Drive the controls through
  the shared emulator and `amigaxdev.input.Input`: the fixed build passes throttle, coast,
  brake, restart and steering; a build that receives throttle but stays at zero speed must
  fail. Exercise chords too (hold both buttons, release one while the other stays held,
  then release it). Keep slave hashes, addresses, thresholds and action logs in the
  project. Input-route success is not a timing claim.
- **Input-driven checks must not race the CPU.** A fast CPU acts on input in fewer fields
  than a slow one, so give the input inside the counting command, after its breakpoints are
  armed, and end it when the counted event happens: a mouse move given by a command before
  the count (2 fields) let a 68060 commit its first render before counting began, and it
  took a step more. Count the game's own commit event (a step's end, a render's commit), not
  groups of buffer swaps, which any earlier swap shifts. Enter and leave an input band (a
  pointer's pan edge) in one move each, as a key is pressed and released.
- **An early checkpoint is evidence only for that endpoint**.

## 10. On-target checks

The host harness cannot see Amiga-only code, endianness or beam timing.

- **Keep a WHDLoad diagnostic entry within the positive signed-word range.**
  `ws_GameLoader` is relative to the slave header, not to an appended payload.
  Assert `0 <= entry_offset < 0x8000` before writing it; an unsigned 16-bit pack
  accepting a larger value does not prove a valid boot entry. Growing VERIFY
  code can cross this limit while the lean build still boots. Use a nearby
  trampoline to the distant selection wrapper, preserve its entry ABI, and
  range-check the trampoline's own branch or address calculation. Verify a real
  boot and a nonzero diagnostic count after the repair. A missing initialized
  marker is a failed capture, not an arithmetic mismatch or a capacity result.

- **Target-only assembly needs an in-process differential with a nonzero check count.** The
  assembly and its C oracle run back to back on identical state in every call, and are
  compared. Inline assembly is unverified until it has run on the target: a ROR/ROL-X bug
  assembled and disassembled correctly. Keep the portable C or
  C++ version as the oracle.
- **An oracle that reads ISR-written state can race.** Snapshot before the change, run the
  oracle on both sides, and discard calls where they disagree. A record-and-rerun check
  (record what a site draws, then run the site and compare) races the same way: a VBL
  handler's mouse input moved a crosshair between the record and the site's own read, a
  false mismatch about once in 12,000 frames. In check builds, record and run each site with
  interrupts off (`INTENA`) and restore them after.
- **Shadow execution for simulation changes**:
  1. At each wrapped call, snapshot the state.
  2. Run the reference, restore the snapshot, and run the native routine.
  3. Compare block hashes. Record the first differing block and continue from the reference.
  4. Fail on a mismatch, an error or an unexercised site.
- **Retention check for drawing-order or dirty-region changes**: run every update
  from a snapshot with retention off, then for real, and compare the surfaces and caches.
- **Verify C2P by decoding every pixel,** including those outside dirty areas. Never take FPS
  from that build.
- **Prove a pure reordering on the host.** Compile the old and new bodies side by side over
  randomised inputs; 160 000 cases take seconds. It is the only check that reaches Amiga-only
  framework code. Then re-measure: byte-identical is not cost-identical.
- **Assert invariants the original hardware kept for free.** For example, check that the
  emulated stack pointer stays in its window, at both ends.

## Exercise the user's route as well as isolated fixtures

Direct-entry fixtures are useful for a bounded routine check, but they can bypass the
allocation history and initialization that expose a bug. In one port, cockpit images
failed after the ordinary campaign route because earlier scenes fragmented native memory
pools; a fresh flight fixture did not reproduce the missing rows.

For a scene or rendering fix, retain one short acceptance route through the real menus,
briefing and mission entry. Include the reported user actions, such as Return to skip a
moving cinematic, view changes and the cache option used at the WHDLoad splash. Record
actual cache state when relevant. Inspect allocation failures and available contiguous
blocks, not just total free memory. Do not silently substitute forced scene entry for this
route; describe what each fixture bypasses.

Pair the normal route with the focused native check rather than expanding every issue into
a machine matrix. Verify persistent overlays over several frames, transitions at a nonzero
prediction fraction and re-entry where history is retained. Native CPU checks establish
routine behavior within their modeled boundary; they do not establish complete gameplay,
visual acceptance or hardware performance.

Drive a modified loop to each of its exits, not only through it: finishing a level, a bonus
count, name entry, game over and the return to the menu. Patched state (counters, interrupt
sources, locks) is handed back to unpatched code there. When a bounded route cannot reach an
exit (the timer runs out before a course ends), add a test-only assembler define that stops
the timer, keep it out of the release build, and note what it changes (a frozen timer also
lengthens a remaining-time bonus count). Run the exits at the CPU speeds between the presets
as well ([headless FS-UAE](headless-fsuae.md), "Override precedence").

**A route harness contract.** Each route tool boots its own instance (a fixed `INSTANCE`,
never the user's `default`; [sharing the machine](headless-fsuae.md#sharing-the-machine)),
stops at an entry anchor before the program's first instruction, runs the route, and stops
only that emulator. Name routes in one table and accept custom ones as `FIELDS:INPUT`
segments (`100:,150:JOY2_UP`: 100 fields with nothing held, then 150 holding up), so a
fields-and-input route replays on any machine. The machine (`AMIGA_SETUP`), the slave build
and its WHDLoad arguments are variables of the run. Run several tools at once only within
`$AMIGA_JOBS`.

## 11. Pictures

- **Judge appearance only from a clean real run.** The remote debugger greys the display, so
  a debugged run proves cost and state, never appearance.
- **Decode screenshots against memory dumps** rather than eyeballing them. Fixed store
  addresses map to screen positions: crop that region from a reference frame and look.
- **A dump of the published buffer is memory, not the beam.** DMA-level faults show only in
  per-field screenshots from an instruction trace.
- **Picture gates compare a window.** A gate that prints a difference and still passes is a
  pass for the gated lines only.
- **Record reference pictures from the original on the slowest machine, with a control that
  must fail.** For a WHDLoad fix, hash the displayed buffer after each scripted step of the
  original slave on the A500-equivalent; where a step's picture depends only on the steps
  taken, the hashes hold on every CPU. Keep a control that must fail, such as the original
  slave on a 68040, where it draws wrongly. Run a minimal machine matrix per change and the
  full one at checkpoints ([machine matrix](../playbooks/new-game-playbook.md#8-baseline-profile)).

## 12. The faithfulness seam and deviations

**Decide the seam rule before the first native routine.** The question is whether the
original code still defines the routine's observable behaviour.

- If it does, the routine stays in the validated tier. Its platform variation is a small
  guarded addition: publishing a dirty region, or skipping a hardware tail the copper already
  handled.
- Moving a routine out of the validated tier costs its proof for good. Prefer the smaller
  `#ifdef`.
- A subsystem behind an OS call is OS behaviour. It is faithful, shared and validated against
  real hardware, while its Amiga half only reproduces the chip state.

**Fidelity before improvement**:

- Every deviation is either fixed or listed with its reason and the user's decision.
- Remove port-only additions, and don't add optional UI to hide a failure.
- Keep the original decisions and implement their services. Unknown calls stay named, loud
  stops.

**Undefined or garbage behaviour in the original is a user decision,** recorded as a
deviation.

**Timing departures are written departures**, for example a
frame-rate-independent simulation or a real-time clock. Each has a per-piece argument and its
own gate; see [fixed-time simulation](../playbooks/fixed-time-simulation.md).

**Before calling drift a bug, look for the original's own compensation table.** A table that
equals the formula the hardware model implies proves both the model and the faithfulness from
the binary alone.

## 13. Coverage

- **Enumerate modes, difficulty levels and session types,** and ask which code each one
  excludes. A mode the tests never run is a whole untested subsystem. In one racing game practice
  skipped the multi-car path, and the first race hung. A one-line grep for the gating flag finds
  the exclusion.
- **A body no scenario drives is unproven, not dead.** Static analysis gives an upper bound,
  a trace a lower bound.
- **Delete oracle-tested code the shipped game never links,** together with its tests.
- **Read bounds from the instruction, never from the first example.** Assert the instruction
  shape you rely on (a patch count can differ per level).
- **A static count of a dynamic mechanism under-counts by exactly its dynamism.** The
  operand encoding is the strongest evidence of the legal target set.
- **Untranslatable input fails at generation or reports loudly at run time.** A silent no-op
  looks exactly like working code, and a `TODO` in generated output is not loud.
