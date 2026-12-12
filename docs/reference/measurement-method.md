# Measurement method

How to get a number you can trust on the target, and how to decide with it. The rules come
from port and slave work; the figures quoted are examples of the effect, not targets.
Related docs:

- [m68k optimisation](m68k-optimisation.md): what code costs.
- [Amiga hardware](amiga-hardware.md): what the machine costs.
- [headless FS-UAE](headless-fsuae.md): how to drive the emulator and gdb.
- [validation harness](validation-harness.md): whether a change is still faithful.
- [port toolchain](port-toolchain.md): build flags and link audits.

1. [Order of work](#1-order-of-work)
2. [Units: what to quote](#2-units-what-to-quote)
3. [Instruments](#3-instruments)
4. [Verify the instrument](#4-verify-the-instrument)
5. [A/B discipline and baseline trajectories](#5-ab-discipline-and-baseline-trajectories)
6. [Pricing a change](#6-pricing-a-change)
7. [The experiment loop](#7-the-experiment-loop)
8. [Budgets](#8-budgets)
9. [When to stop](#9-when-to-stop)
10. [Reporting](#10-reporting)
11. [Shared instruction-profile reader](#shared-instruction-profile-reader)
12. [Explicit native-service scopes](#explicit-native-service-scopes)

For short waits or startup stalls, see [clock resolution](#clock-resolution-and-loading-stalls).

## 1. Order of work

1. **Measure the original first.** Run it under its reference emulator and record its own
   frame time, with a calibration line printed beside the figure. For example, one PAL field
   should measure 40 000 cycles against the expected 39 936. Every port figure is quoted
   against that, for example as a median over a few hundred settled frames.
2. **Get an end-to-end skeleton running on the target, then profile it.** Do not choose
   optimisation work or promise a frame rate before that. An "algorithmic floor" judged
   earlier can turn out to be the compiler's floor.
3. **The user sets the bar.** That covers the frame rate and which workload must meet it:
   best case, combat load, mean, p95 or maximum. Calling something impossible needs a
   hand-written assembly datapoint. A bar can be, for example, 25 FPS on the best case with
   combat allowed to sit lower.
4. **Measure, don't theorise.** The headless emulator and gdb loop finds timing and render
   bugs where static reasoning keeps failing. Keep it cheap enough that measuring beats
   arguing.
5. **Profile several heavy scenes from the start, not one fixture.** Tuning on one
   opening-frames window can miss a cost that dominates another scene (a later profile found
   one at about 25% of the heavy windows). A window's content follows its start field, so rank
   on several runs. If the game records and plays back films or replays, a recorded fight
   played from its own viewer is a repeatable heavy scene that needs no scripted flying.
   Measure what playback costs against live play before using it to rank.
6. **Re-measure; never quote an old number.** A figure belongs to one build, probe set,
   window and workload. A stale "~6 FPS", really 14.4, can steer scope for months.

## 2. Units: what to quote

| Rule | Why |
|---|---|
| Quote ms per frame, or raster lines (64 µs; a PAL frame is 312/313 lines, 20 ms) | A percentage of an unknown total is not a measurement |
| Displayed FPS is quantised to `50/N`; size changes in ms | The frame wait pads work up to the next field. A pad can absorb 75% of an added 7.9 ms, and a 12.5 ms saving can read as +1.5% FPS (under-read about 4×) |
| Report work and cadence separately; give mean, p50/p95/p99, maximum and the count over budget | The phase table of the last frame is not the frame with the most work |
| Time in emulated fields or beam ticks, never host wall time | Warp and host load change nothing emulated. A 30 s wall window covered 75 s of emulated time in one run and 144 s in another |
| An absolute figure belongs to (build × window × workload) | One binary read 24.88 FPS over fields 1900–4900 and 23.57 over 4900–7900 |
| Don't add gains measured in different scenes or transfer them across CPU presets | Each gain is relative to its own scene and CPU |
| Time saving is `1 − new/old`; FPS gain is `old/new − 1`; say which | The two differ for the same change |
| Cycles in a trace are emulated CPU clocks (142 102 per PAL field for a 68000) | Not colour clocks or host time; the field length follows the capture's CPU cycle unit ([headless FS-UAE](headless-fsuae.md#verify-explicit-cpu-frequency-scaling)) |
| Compare a pixel loop in clocks per pixel: its aprof cycles ÷ the pixels it drew | When the game's timing follows the frame rate, two runs of one build play different scenes: one gave 96.2 and 99.8 ms a frame of work while each loop's clocks per pixel held within about 1%. Record the build and `uae_cpu_frequency` in each capture |

## 3. Instruments

Pick the instrument by the question. Shares, progress, exact attribution and correctness
each need a different one.

| Instrument | Answers | Limits |
|---|---|---|
| Frame counter that the program samples: `FPS = 50 × frames / vbi`, with gdb reading the counters only at the end | The standing baseline | Quantised to `50/N`. Under-reads a win the frame pad absorbs; over-reads a cross-run win when the workload has shifted |
| Whole-update work timer in the normal build: raster stamps around step, HUD, audio and C2P, excluding the sync wait | Progress, the work distribution, frames over budget | Needs a deterministic fixed-clock benchmark; it must refuse a stale executable and print a final-state hash |
| Phase brackets (beam stamps) with an emulated-field window | Shares within one run; a field-bounded A/B can resolve 0.03 ms on a 197 ms frame | Brackets cost real time; include nested callees; bill an ISR to the phase it preempts |
| CIA-B timer PC sampler with a jittered period, recording PC and SR from the exception frame | Shares by routine, about 12% uniform overhead | Shares only. When the port already uses both CIA-B timers (an emulated timer and an audio block timer), none is free under the OS: share one (run the block timer continuously and time the block's end in software, in profiling images only). **Never sample through gdb interrupts:** FS-UAE services them only at vsync. That has doubled C2P's share and hidden physics, and filed an autovector stub as "Kickstart 8%" |
| VBL-counted phase marker: scopes publish a phase word, and the VBL handler counts it once per field | Statistical attribution without per-scope clock reads | Aliases with repeated work; a short phase can get no samples |
| FS-UAE instruction profile (Barto format, `monitor profile`) | Exact cycles per PC over whole fields; call stacks can be rebuilt from `jsr`/`bsr` and SP (shared as `amigaxdev.callprofile`, which also chains 100-field chunks: back to back they leave no field untraced on a build with `gapless-profile`, but a register read between two leaves one). It keeps one stack for both CPU modes, interrupts nested under the code they interrupt; when the user stack lies below the supervisor stack no interrupt frame ever pops, so check SP by mode and use one stack per mode there (its docstring) | Code must be in the first hunk. No breakpoints in the window. The first and last frames are partial. A profiled field runs slightly differently from an unprofiled one on the 68020 core, so compare only captures that profiled the same fields ([headless FS-UAE](headless-fsuae.md#harness-commands-native-builds)). A blitter stall can carry its cycles into the next field. Moving code changes attribution. Records no instruction on the 68030 MMU core or on the non-cycle-exact 040 path (fields with cycles and no records): profile a 68030 with `--uae_mmu_model=0` |
| aprof FS-UAE, installed by AmigaXDev (`FSUAE_APROF`, `monitor aprof start/stop`) | Every instruction's cycle units, wait states included, per PC; timing for every CPU Chip-bus access; a call tree that includes Line-A traps | Cycle-exact 68020–68060 without an MMU model; refuses MMU and fast mode. PCs outside 24-bit space are kept only in the 16 MB Zorro III window at `0x40000000`. The emulator's memory model, not hardware proof; on 040/060 it is an instruction count (below) |
| In-process differential: new and reference code on identical state in one run | The cost ratio of a replacement, and correctness | Quote the ratio; absolutes can swing 15% between runs while the ratio holds to 0.5%. Below about 500 cycles per call the timing column can have the wrong sign |
| Shape probes: counters over a routine's own input distribution | Which cases dominate. Two special cases absorbed 47.7% of one rasteriser's subdivisions | One-off; remove them afterwards and keep the record |
| Host build as a census | Exact call and line counts, matching the target | Never timing |
| Doubling or removal arms: run an idempotent pass twice, or delete it | The price of a sub-step without a bracket | Removal gives a ceiling only |
| Static objdump cycle count | Finds defects | Over-reads about 6× at a grain of 2–7 instructions. Use it to find a defect, never to size one |
| Read-only probes on the normal build | Acceptance figures | Ledger and trace observers add about 6–7%, and once inflated cold start by about 45% |

**FS-UAE's 040/060 timing is an instruction count.** Its cycle-exact 040/060 loop charges no
time to instruction execution or to 32-bit Fast RAM accesses. Time advances only on
Chip/custom accesses and multiply/divide, plus one colour clock after every four
instructions that advanced nothing. The emulated CPU therefore runs about 14 million
instructions per second whatever frequency is configured: 040/25 and 060/50 came within 1 FPS
of each other in one game. aprof books those charges as `gap`; it equals the zero-time
executions × CYCLE_UNIT/4. Price emulated 040/060 work by instruction count plus Chip time,
and confirm hardware frame rates on a real accelerator. A pure memory-layout change there
(a stride across cache sets, alignment of Fast RAM data) measures nothing by construction.

Instrument rules:

- **Build diagnostic flags off by default and never release them.** Clean when toggling.
  Audit the release for diagnostic markers.
- **Never compare an instrumented total with a shipping total.** Take ratios from the
  instrumented build and absolutes from the plain one. A probe build can run about 35%
  slower.
- **Put no gdb stop inside a measurement window.** A conditional breakpoint biased FPS by
  10× in either direction, and it agreed with the truth on one build while being wrong on
  another.
- **Calibrate a new bracket with a known burn:** add N × a known cycle count and fit the
  slope. An empty bracket at the same call rate gives the probe floor.
- **Bracket each arm of a routine separately.** An average over calls that do different jobs
  hides the finding.
- **Accumulate beam brackets through a monotonic epoch**, not `beam − beam`. The raw
  difference drops brackets that straddle the frame wrap, and it drops the longest phases
  hardest.
- **A VBL handler timestamp is not necessarily the field boundary.** Interrupt masking can
  delay entry by several lines. Unwrap the physical beam independently, then reconcile it
  with the interrupt epoch. For NTSC, account for alternating long lines and the observed
  LOF/LOL bits rather than assuming every line or field has one fixed length.
  In UAE's `vhpos_adj` convention, VHPOSR HP=0 denotes the final clock of the reported line;
  HP=1 denotes clock zero with the previous line's VP. Test these rollover cases and reject
  non-monotonic or inconsistent timestamps instead of clipping negative durations.
- **Calibrate debugger beam observations before using them without instruction traces.** Use
  the exact same binary and deterministic scene with an independent instruction trace on a
  supported CPU; compare presentation-field patterns, complete-call durations and matched
  state. Retain raw observations and quantify disagreement. Such scopes include interrupt
  execution and wrapper overhead; blitter-wait elapsed time is not pure DMA cost. Missing
  blitter DMA records in a non-cycle-exact recorder do not mean no blitter work. Keep the
  ordinary field/counter interval as the throughput measurement.
- **Count a loop's instructions per element before calling it bandwidth-bound.** Use a per-PC
  instruction profile over the loop's body. A compiled compare loop that looked like a memory
  limit took 9 instructions for each long it read: the limit was instruction count, and
  tighter code removes it. Call a loop bandwidth-bound only once its accesses, not its
  instructions, account for its time.
- **Keep inclusive and exclusive measurements apart.** Never add a parent's inclusive time to
  its children's, or add independently selected probes together.
- **Label a capture that covers only part of a stall** as slice time, not frame time
  in its report.

### Clock resolution and loading stalls

Keep TickCount, direct low-memory Ticks reads and queued callback timestamps on one
coherent clock. Interpolating only TickCount can put it ahead of the low-memory shadow;
callbacks catching up must observe their virtual pass time through both interfaces.
Test pending interrupts, field boundaries and unsigned rollover separately. A correct
within-field arithmetic helper does not establish a coherent hardware snapshot.

Run the original deadline loop in isolation against a reference machine before blaming
the clock. On PAL, a 60 Hz Macintosh five-tick wait can settle at six ticks (100 ms versus
about 83.3 ms on the Mac) and a seven-tick wait average 7.2 ticks, while long holds still
reach their deadline. That establishes quantization, not a gameplay slowdown or a reason to
change original game logic. Measure a matched animation/input route before redesigning its
clock.

For song-loading stalls, report preparation CPU work, physical read/seek calls,
scheduler/OS-window waits and the full transition interval separately. Count logical
resource requests separately from physical reads when testing read-ahead. Compare
standalone AmigaOS and WHDLoad/resload explicitly, recording PRELOAD and available
memory. A standalone wait measurement is not evidence of a PRELOAD delay: cached
resload reads should not require an OS switch. Verify actual switches and cache
coverage before blaming storage; resident reads still have copying and preparation
costs.

### Compare within one CPU model

Keep the emulator binary, CPU core, MMU, cache and memory settings fixed within an
A/B pair. One tested non-cycle-exact 060 path did not charge Chip RAM writes, and a
per-PC observer worked only on the 040 NOMMU core. These are properties of
those builds and paths, not promises about every FS-UAE version. Check observer
availability and memory charges on the selected core before interpreting results.
Do not rank physical accelerators from cross-preset frame counts.

Even an identical input tape can draw different workloads when speed changes:
more frames can mean more simulation steps, objects or fill calls. For small exact
optimizations, compare routine costs on identical inputs and count calls separately;
use flight throughput as supporting evidence. Report estimated hardware cycles as
estimates, and leave real-hardware FPS unclaimed until measured.

## 4. Verify the instrument

A first reading proves nothing until the instrument has failed on purpose. The rules below
each replaced a habit that had already cost time.

**Accounting and controls**

- **Validate a microbenchmark's time base before reading it**: time a stepping-only
  baseline of known cycle cost first. Against the CIA-A time-of-day counter, a 50 MHz
  68030 model's `add` loop took 2.3 ns per `add` (under one cycle), and a 68060 model's
  75 ns (several): neither model's CPU runs at its nominal speed against that clock, so
  no pair measured with it was evidence.

- **Print a total-accounting check on every run**, for example "bracketed/elapsed must be
  about 100%" and "body ticks per field must be about 1". At 1.4 FPS, a profile that lost
  beam deltas at the frame wrap accounted for 4% of the frame and named the wrong hot path
- **A hedge is not a control.** A note saying "this zero may be a wrapped bracket" under a
  headline table does not license the headline. Test the doubt or don't publish the table.
- **Suspect the instrument hardest when it agrees with your expectation.**
- **Every "not observed" needs a positive control in the same run**: a landmark proving the
  run reached the surrounding code. Three zero-hit probes on main-loop sites came from a run
  stuck in the front end.
- **Bisect an explanation with counters, not guesses.** Count each candidate cause separately
  in one run.
- **Instrument persistent state, not events,** when the event may already be under way. For
  example, read the stack to see a call in progress.
- **On a wrapping quantity, assert both ends.** A watermark that appears without the values
  before it was reached from the other side.

**Symbols and scripts**

- **A dropped probe symbol reads garbage that looks like data.** `--gc-sections` removed a
  counter, and gdb resolved the name into `.text`. Root every debugger-read symbol in the
  link (`-Wl,--undefined=`), and fail the link when one is missing; see the
  [port toolchain](port-toolchain.md). When a number is wrong by orders of magnitude, first
  check that you read the symbol you meant.
- **A gdb script aborts at the first unknown symbol.** "The trace stopped after the header"
  means the script is stale. Grep every `.gdb` file when you rename a global.
- **gdb names `$pc`, `$ps`, `$sp`, `$d0` and `$a0` are CPU registers.** `set $ps=…`
  corrupts SR. Name script variables `$sXxx`.
- **Read the full output file, not the terminal.** A wrapper that ends with `tail` drops the
  header, which holds the sanity lines. Check the log belongs to the current run.

The shared APROF reader keeps the unassigned stop remainder separate from
function costs. Its alignment is `gcd(cpucycleunit, CYCLE_UNIT)`: CPU units
need not divide the Chip clock. At requested 50 MHz, units 36 and 512 allow
an 80-unit remainder (`512 - 12*36`) after Chip-boundary synchronization.
Its size bound, exact PC/tree accounting and the return-pairing requirements are
[below](#shared-instruction-profile-reader); synthetic tests reject negative, misaligned and
oversized remainders.

**Builds**

- **Prove the flags reached the build.** zsh does not word-split `$VAR`, so
  `make $COMMON X=1` passes one assignment. Use an array. `VAR+=` on the command line
  replaces the Makefile's list. Have the build print a fingerprint and assert it in the
  script, for example the probe-symbol count. A frame total that doesn't resemble the
  published baseline is the cheapest tell.
- **Clean after changing build flags or widely included headers.** A stale object reproduces
  the previous build's number to the digit.
- **A run script is an instrument.** Sabotage it and fingerprint it before believing its
  output.
- **Record the binary hash per run.** Wait for one run to finish before starting the next. A
  killed batch left a stale binary that measured as a phantom regression. Identical results
  from a 120 s run and a 300 s run mean the machine stopped.
- **Never rebuild an ELF that an emulator or oracle is using.** Freeze the executable and
  ELF for long runs, and never edit a launcher while it runs.

**Snapshots and windows**

- **A frozen numerator over a live denominator prints a plausible lie.** When a window
  freezes its accumulators, snapshot every other counter at the window edge. Don't gate
  counters inside the hot loop; that moves the measurement.
- **A run that timed out is not a pass.** Every case needs an explicit success record and
  must reject loud stops. Zero coverage fails rather than printing an empty measurement.

**Analyses and reports**

- **A metric that improves because the tool got looser is worse than no number.** When a
  metric moves the way you want, check whether the thing changed or only the measuring
  (widening a resolver window once took 5327 unexplained bytes to a fabricated zero).
- **A wrong static analysis still emits a confident ranked table.** Point a new analysis at
  a known case and require agreement first.
- **A top-N report answers magnitude, not presence.** Ownership and dependency questions live
  in the tail. Print the whole distribution, group it by the thing being decided, and check
  that the groups partition the independently counted total.
- **Two runs of one instrument that disagree about a shared input** mean the instrument is
  defective.
- **A zero in a windowed census means "none in this window".** Widen the window before
  acting on an absence.

## 5. A/B discipline and baseline trajectories

**The control and the workload**

- **The control is the exact parent build, in the same session, on the same window and
  workload.** Never diff against a ledger row or another session's figure.
- **Pin the trajectory.** Use a fixed RNG seed for every performance run, and a fixed clock
  where the game allows it. Without them, render speed changes the trajectory and even the
  level: a 50 Hz interrupt asynchronous to the main loop shifts phase when the renderer
  speeds up. Never judge gameplay or rendering from a pinned build.
- **Match race-entry entropy before diagnosing a loop regression.** Title/menu loops can
  consume RNG a timing-dependent number of times. Even an extra startup capability query
  can change the later demo. At the first simulation call, compare RNG state, countdown and
  other relevant entry state. Use an equal-work control that executes the same query and
  selector but discards its result, or control the RNG in both arms. Keep the exact-state
  gate unchanged. If entry state agrees, trace the first divergence instead of attributing
  it to startup timing.
- **A behaviour-preserving change must reproduce the final-state hash exactly** under the
  fixed clock. Real-time-clock runs cannot gate fidelity.
- **A pinned seed pins the level, not the path.** Cross-build per-phase or per-iteration
  deltas carry about ±10% trajectory noise. Moving the start press 120 frames later, with no
  code change, moved a phase by the size of a filed "8% regression".
  Use phase tables for shares within one run, a whole-frame A/B or in-process differential
  for progress, and an in-process oracle for target-only changes.

**Windows and controls**

- **Bound windows in emulated fields, not host seconds.** Check that each arm actually
  reached the cap. Freeze on fields, not painted frames: at the cap, both arms have then
  simulated the same game time.
- **When the simulation steps once per painted frame, a faster arm simulates further** inside
  the same fields. For a change under about 2 ms, add a frame-matched control.
- **Keep scripted transitions out of a benchmark window.** Start after a fade-in, on a field
  boundary, and end with the last stretch of the measured work (a demo's end). A 1250-field
  window that held a demo's fade-in and, on fast machines, its end capped every machine at
  47.6 fps while they drew 50; the cap hid every difference between them.
- **Measure an enhancement's speed in the game's own units.** Count fields per game tick (the
  game's speed) and frames drawn per tick, against a build that draws every tick directly as
  the game-speed invariant. Quote ranges and means over many windows of 150–250 fields from
  the same start, the stock A1200 included: one enhanced game kept its speed (3.26 fields a
  tick against 3.22 drawn directly) while showing 23.5 frames a second against 15.6.
- **Built-in controls must not move.** Phases the change cannot touch should agree to about
  0.05 ms. When an untouched row moves, suspect the ISR landing elsewhere: quote neighbouring
  rows combined.
- **Size against the work, not the frame total.** The frame total moves in 20 ms steps, and
  the spin phase grows to absorb a saving. Use the sum of work phases excluding the spin, or
  the row you changed. The payoff is a step function: the last 1.5 ms before a field
  boundary can be worth +10% FPS.
- **If a change needs an enabling restructure, measure three builds:** the old code, the new
  code with the feature off, and the new code. Only the old code is the baseline (a
  feature's own switch once read +34% while the real change was +10.7%).
- **Know your noise floor before claiming.** End-to-end FPS differences under about 3% are
  agreement, not evidence. Run any baseline at least twice after a rebuild; an n=1 baseline
  produced a bogus "4% regression".
- **Layout moves timing.** Moving unrelated globals or sections changes alignment and beam
  phase. 101 longword objects landing on 2 mod 4 measured 8% slower cold start; align them
  and audit it. A lowering step judged on ±0.7% layout noise selects lucky layouts, so use a
  layout-blind meter for such steps. To price a change to one object, the control is the old
  build padded at the end of that object (the pad a separate object linked right after it,
  kept with `-Wl,--undefined`), so everything else lands where the new build puts it. A pad
  upstream that matches one symbol's address leaves the rest a few bytes off, and that arm
  measured one to two frames apart from both.
- **The same executable can show trajectory modes**, for example run medians of 24.5 and
  28.5 fields. Make per-step decisions on a deterministic fixed-workload meter.

**Workload**

- Measure while driving or flying, not parked: some counts run many times higher in motion.
- Keep practice, race, reset, crash and front-end windows distinct. Discard rows where the
  run stopped doing the measured work, for example a crash cinematic or the car leaving the
  track.
- Short windows hide bursts, such as synchronous level generation. Long windows dilute
  the scene.
- Cold first frames and steady-state frames are different measurements. Measure startup
  loading separately rather than dividing it across frames.
- Measure on the default memory configuration. A run with expanded memory does not establish
  the baseline.
- Suspect a beam-timing race? Re-run on a faster CPU, which moves a violation into the race
  window. Quote durations, not hit counts.

**Presentation targets and stopping rules**

Count complete presentation-to-presentation intervals, excluding partial endpoints, after
an explicit warm-up. Report mean, p95, maximum and the interval histogram in display fields;
use the measured field duration rather than assuming exactly 20 ms. A useful scoped target
is at least 285 of 300 intervals at two PAL fields, with the rest at most three fields.
This is a 95% two-field target, not a 25 FPS average or a guarantee for every gameplay scene.
It can close common-scene work while a separate dense-scene no-regression gate remains.
State the target before accepting the result.

Use a small representative matrix tied to the change: the affected CPU/memory path, ordinary
play and a stress scene, plus regression coverage for shared paths. Expand only when a new
failure or dependency justifies it. Keep exact state, complete RGB, elapsed simulation time
and native controls as separate gates. Stop adding optimizations when the agreed target
passes; a slower optional stress fixture does not silently expand the release goal.

**Capture retention**

Budget disk space before long captures. Retain compact summaries, interval records, source
and emulator identities, configuration, hashes and reproduction commands. Compress accepted
large traces and snapshots, verify decompression against the original hash, then remove the
redundant raw copy. Preserve evidence needed to explain rejected results; remove redundant
intermediate builds only after checking that no active run or retained manifest depends on
them. Clean up only task-owned files and processes. Repeated full dumps and fixture builds
can fill the disk; a larger test matrix has a storage cost as well as a runtime cost.

Make cleanup part of each bounded diagnostic run after collecting its verdict and
required evidence. Remove task-owned disposable emulator logs, repeated builds and
staged data copies once no active run or retained report needs them; retain the exact
binary or symbols needed to interpret accepted profiles. Preserve original inputs,
owner saves, crash reports and current release artifacts. Do not assume a scratch disk
image contains no unique saves: preserve it with verified compression unless its
contents are known to be disposable. Verify duplicate data against a retained source
before deleting it. This is a diagnostic-output policy, not permission
for setup to delete installed shared files or another task's output.

## 6. Pricing a change

**Before building**

- **Three numbers:** what the change deletes, what one unit of the new shape costs, and what
  it cannot touch. Built and proven optimisations have been lost to the missing third.
- **Price the prize before building it:** reachable share × removable fraction, compared with
  the noise floor. A skip scheme needs the visits removed *and* the cost of one visit in the
  new shape; compute the break-even (39.5% of visits can be 2.4% of the frame).
- **Name the quantity the cost is proportional to,** and check that the change reduces it.
  Direct-to-bitplane plotting cut stores, but the loop's cost was source reads. It came out
  9% slower.
- **Check whether a cheaper change already took the prize.** Two optimisations can compete
  for one saving.
- **Read what the worst case is made of before tightening its loop.** The largest wins were
  work not done.
- **Census a blitter path before choosing its optimisation.** Count blits by kind and size,
  and time each one's busy, idle-with-blits-queued and CPU drain spans
  ([blitter](amiga-hardware.md#blitter)). In one port merging per-plane twins into
  interleaved blits would have saved 0.4–0.6 ms an update, while the blitter sat idle with
  blits queued for 9.6–29.3 ms: the queue's start policy, not the blit count, was the prize.
- **Audit Chip-bus time per routine before moving data to Fast RAM.** aprof records each PC's
  Chip accesses: list every routine that still touches Chip outside the display path. In one
  slave only the music player's Paula writes and the game's reads of ExecBase at `$4`
  remained (0.8 ms a frame).
- **Lever order:** do less work (skip unchanged work, fewer items), then change the
  representation, then code shape and assembly last.
- **Clean up the C before proposing assembly.** Read the target instructions and measure the
  whole affected path. Source size and instruction count don't price it.

**What does and doesn't count**

- **Deferring is not removing.** Price the flush minus the record. Work done inside a
  blitter or DMA shadow pays only for the part that exceeds the shadow.
- **Divide by the right denominator.** Count how often a loop runs before pricing it per
  iteration. A per-body instruction census counts inline copies, so rank by instructions
  ÷ inline copies × a counted call rate.
- **Measure both the removed work and the replacement cost.** Never attribute a residual to
  an unmeasured component.
- **An instruction's traced cycles are not what removing it saves.** In a 68020 loop of two
  `divu.w` a step, the profile put about 1 ms a frame on the six memory accesses around the
  divisions (variables in fast memory, data cache off). Keeping them in registers left CPU
  work a frame unchanged (19.35 to 19.37 ms) and the frame rate too. Price a removal by
  rebuilding and tracing the whole loop, not by summing its instructions' cycles.
- **The recipe that broke a "structural" ceiling** (−36% on one rasteriser): shape-probe the inputs, prove the algebra on the host over millions of random
  cases, write the assembly, then run the on-target differential against the same C oracle.
  After special-casing a recursion's leaves, re-price their parents.
- **A reject path is already at the floor.** Any "check before drawing" re-reads the byte
  the check was meant to avoid.
- **Estimates are upper bounds.** They have over-read by between one third and 6×.
- **A measured 68020 cost model** charged about 1.1 cycles per code byte plus data
  accesses. Price in executed bytes, data accesses and taken branches, not
  instruction count.
- **Compare with the original only on a matched workload,** including the original
  platform's system and display services. A port-only stage (C2P) is not a slowdown "versus
  the original".
- **An isolated routine win may not show in the whole workload;** the whole-workload A/B
  decides (a 5.48 µs dispatch saving can give no visible gain).

## 7. The experiment loop

1. Build and run a quick correctness smoke test (the routine oracle).
2. Time against the parent. Reject a clear regression now and record one line.
3. A promising candidate earns the full fidelity gates (see the
   [validation harness](validation-harness.md)).
4. Confirm the final timing, then commit.

Never pay for full validation of a candidate already rejected on performance.

**Reference switches.** Keep the old path behind a build switch while it serves as a paired
measurement or pixel/replay oracle. Profile scripts restore the normal build when they
finish, on success or failure. Never ship a reference switch.

**What counts as a null.** A null counts only if the change ran (a positive-control counter),
was emitted (check the objdump) and was faithful. It proves this shape dead, not the
hypothesis false. A change that measured zero by FPS alone was never shown to be worth zero
milliseconds.

**Recording dispositions.** Keep or revert on the number: validated but slower is reverted.
Record each disposition in one line with its reason, and write "do not retry" at the code.
Read the measured dead ends before retrying, and require a changed premise and a new
measurement.

**Build behind a switch, measure, let the number decide.** Keep the machinery if its oracle
is reusable, and say plainly that it did not ship.

## 8. Budgets

- **Frame:** 20 ms (312 lines) per PAL frame at 50 Hz. Decide with the user whether the mean,
  p95 or maximum must meet it, and on which workload. At 7 MHz, spending 10 ms on anything is
  half the budget.
- **ISR:** a separate, fixed tax on all wall-clock time, capped at one frame. Over that, a
  displayed frame drops, and the player sees the stall, not the cost. Copper and pointer work
  go first, bounded work after. ISR time hides inside the phase it interrupted. Its
  per-firing total is one of the few legitimately cross-build numbers. Cache-gated parts of
  it still carry trajectory noise.
- **Memory:** measure, don't reserve. Report Chip separately from the rest, and check before
  adding tables (675 KB in use with about 170 KB of it Chip-mandatory still needs 1 MB).
  For a budget by owner, break on Exec `AllocMem` and `FreeMem` along a route, attribute each
  block to the program function that asked (for `operator new`, its caller), and print the
  live set at the route's Chip and public-memory peaks. Cross-check it with the free-memory
  low-water mark ([Amiga hardware](amiga-hardware.md#memory)); one port's agreed to 8 bytes.
- **Game speed against frame rate:** when the original's speed depends on its frame rate,
  decouple it. Then the worst-case frame time stops being a ship blocker (33–48 updates/s
  can become 46–50). See
  [fixed-time simulation](../playbooks/fixed-time-simulation.md).
- **Scene transitions:** judge them by overall latency and visible stalls, not per-frame
  limits.

## 9. When to stop

- **The bar is met.** Do not reopen a closed candidate for margin.
- **The profile is flat and experiments move totals by 0.03–1%.** Change the structure or
  declare the scope (for example when no routine is above 7%).
- **"Closed" means measured at about zero or negative,** not pessimism about small numbers.
  Five or six honest 5-point wins reach a 1.2× gap.
- **Below the instrument's resolution,** stop re-running for a better number. Use the static
  count or the differential as the evidence.
- **"At its floor" covers only the named operations.** Re-check the surrounding call and
  counter shape before closing.

## 10. Reporting

- Name the build (commit and flags), the harness, the window and the workload with every
  number. Never quote the better of two runs.
- Mark the evidence level: MEASURED, DERIVED or INFERRED. A plausible name or estimate is
  not a fact.
- A figure in an older note or commit is wrong by default. Delete obsolete figures rather
  than annotating them.
- Quote the in-session A/B or the differential ratio as the win, and FPS only as the
  standing baseline.
- Keep current measurements and one-line dispositions in the project's performance doc.
  Investigation logs belong in git history.

## Shared instruction-profile reader

`amigaxdev.aprof.parse_profile` reads `APROF 1` flat-PC and call-node records;
`call_tree` supplies child lists, traversal order and inclusive totals. Consumers
retain their own symbols, buckets and workload denominators. The parser requires
flat-PC time plus gap/high time to equal node self-time. Elapsed time may exceed
that accounting by an aligned tail: profiler stop prints the current clock without
charging the last gap to an instruction. The stop is an emulator event that can fall
inside an instruction, so the tail is that instruction's elapsed time so far (6.5 colour
clocks on a 14 MHz 68020). The reader reports `header['tail']` separately, never assigns it
to a function, and rejects a tail over one raster line (`max_tail_clocks`, default 228
colour clocks) with `UNBOUNDED PROFILE TAIL`: past that, the profile has lost accounting.
`python3 scripts/test_aprof.py` tests zero, partial, mid-instruction and over-line stop tails,
accounting corruption, overflow and malformed trees.

A structurally valid tree is not proof of correct dynamic return pairing.
Unmatched RTS/RTE counters remain visible. `require_return_pairing(header)`
rejects missing/nonzero return diagnostics or overflow; consumers must also
establish workload-specific completion before claiming paired inclusive or
active-work costs. Historical approximate opening reports retain their explicit
qualification and are not promoted to exact call-tree evidence. Frame rows and
actual publications can have different phase boundaries; consumers must state
which denominator they use and retain it in before/after comparisons.


### Explicit native-service scopes

`fsuae-native-service-scope.patch` extends the aprof instrument with host-only
Line-A scopes. Build it as a separate variant with `scripts/build-fsuae.sh`;
retain the source receipt and binary hash. Before starting a profile, configure
`monitor aprof native <text-low> <text-high> <native-rte> <c-rte> <user-rts>`
using verified loaded ELF addresses. The three distinct, aligned return sites
must contain RTE, RTE and RTS respectively. Invalid configurations and changes
while profiling are rejected. No guest instructions or cycles are added. The instrument freezes executed
PC/opcode before dispatch for both flat-PC records and service scopes: RTS
can change `regs.instruction_pc`. It emits `executed_pc_frozen 1`. Consumers
should verify live known-return instruction counts against independent scope
endings, including the explicitly counted pre-window service tail. Legacy
variants without this marker can charge RTS cycles to the return target;
retain their captures but remeasure affected function-level attribution.


Choose boundaries that finish the service before original game callbacks.
A deliberate intermediate return into a user-mode bridge is not the service
exit. Executed Exec negative vectors are admitted only at a six-byte entry whose
current opcode is an absolute jump into ROM. The ROM Supervisor entry is
verified through Exec; its privilege-handler work remains charged to the
service. Other exceptions inside a service remain faults.
The counter follows nested interrupts separately, carries open scopes
across profile boundaries, records foreign PCs, and partitions every measured
instruction unit between service work, interrupted service work and unscoped
work. It is independent of the heuristic call tree. It is not automatically a
valid boundary for another port: that port must verify its return instructions,
callback boundary, loaded text extent and independently counted Line-A calls.

Per-PC `linea_*_units/calls` records retain CPU Line-A entry explicitly.
`amigaxdev.native_service_scope.linea_entries` requires exact flat-PC charges
and matching exception-event counts. When a dispatch budget includes CPU trap
entry, add these charges for PCs outside the dispatch bucket; do not count
cached native veneers twice. Attribution correction is not a speedup.

`amigaxdev.native_service_scope.validate` rejects faults, missing counters,
changed boundaries, lost scope/interrupt continuity and incomplete accounting.
Consumers must also reject foreign PCs and partial measured services, check
positive interrupt activity and independent call counts, and retain full-trap
costs separately. Pin the helper and instrument. Run
`make test-native-service-scope` for the exact embedded C++ counter under
sanitizers and the Python reader's malformed-evidence controls. Original-paired
callback and cadence checks remain necessary; scoped costs do not replace them.
