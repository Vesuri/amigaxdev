# Simulation and presentation in a WHDLoad patch

Use this when uncapping drawing or assessing a smaller simulation timestep. It complements
[fixed-time simulation](fixed-time-simulation.md), which covers clock accounting, input
history and catch-up. The examples' equations and record layouts are game-specific; trace
their equivalents before transferring a patch.

## Snapshot what each view actually draws

A correct interpolation formula does not establish that its inputs are correct. Follow the
renderer backwards to its native inputs separately for driving, demo and replay. In one
racing game the cockpit consumes car records, external demo views consume nodes a tick behind
those records, and instant replay updates only the nodes. Snapshotting the records in every mode
can pass a formula check while replay cars stay frozen.

Verify two independent properties: the saved snapshot equals the native input the renderer
would consume, and the rewritten pose equals the intended formula. Exercise native UI paths
into cockpit, demo, instant replay, pause and menus, including transitions between sources.
Keep renderer copies separate from authoritative simulation state. Reset snapshot history
at camera cuts, teleports and source changes; define what happens when simulation stops.

Removing a main-loop wait also accelerates anything that advances once per loop pass.
A replay wipe can need the original wait even when ordinary drawing is uncapped. Audit
transitions and animation state machines, and compare durations using the same emulated
clock, not frame counts. Smooth racing alone does not validate the main-loop change.

## Verify input in the rendered frame

A timestamp for the first frame completion after an input event does not prove that frame
contains the input. Distinguish input injection, sampling, consumption, camera publication,
render completion and display exchange. Agree whether the target is the next newly drawn
frame after sampling or the next completion, which may belong to an in-progress frame.

Compare paired runs from the same pre-input state, with and without a real input event.
Inspect both the camera used for drawing and the resulting pixels; a changed simulation
record alone is insufficient. Input injected after camera publication typically leaves the
in-progress frame byte-identical, while the first subsequent draw changes the camera and the
visible pixels; then the acceptable target is the next newly drawn frame.
Framebuffer evidence does not establish scanout latency, especially with a pending VBL swap.

## Preserve side effects of display work being removed

Before replacing a screen rebuild with bitplane-pointer swaps, inventory its other writes
and their owners. A native rebuild that also restores the normal palette leaves a damage
flash stuck when it is removed. The replacement restores the selected bitmap's saved
background colour when the hit timer expires, including fields with no pending frame.
Do not assume the normal colour is black. Check effect activation and expiry, both buffers,
modal handoffs and screen rebuilds; preserve active effects rather than resetting them at
every swap.

**The renderer can hold simulation; a pass or tick that does not draw must still run it.**
Leaving the drawing out of a pass (catch-up, or ticks that draw nothing while frames are
drawn between them) is the same removal. Renderers seen doing simulation work: a road
projection that sets the off-road flag and camera shake that acceleration and steering read;
the engine sound's pitch; score and pass-counted timers in the screen update; a terrain
collision test done by the object drawer on every projected vertex; RNG draws and smoke
spawns. Leave out only pure drawing. Find what must stay by building the skip and diffing
per-pass state against the original, or by replaying each main-loop call in Unicorn from a
Chip RAM dump: list each call's writes, then split-test passes that simulate only against
whole passes (in one game 8 passes with every other one undrawn ended as 8 whole passes
did, but for a list only the renderer reset).
Keep the replaced work checked against the native one on every drawn pass.

## Preserve recorded-demo ownership when changing live controls

An attract demo can use a tick-indexed input tape and a separate any-key exit decoder.
Replacing the live input path can bypass both, leaving the demo idle and unable to exit.
One remedy selects the entire native game loop at demo entry, retaining native tape timing and
exit handling, while ordinary play keeps enhanced timing.

Audit playback progression and exit separately from live controls, including the transition
back to ordinary play. Native demo ownership is a compatibility option, not a requirement
for every game; if playback is retimed, preserve its tape clock and command semantics
explicitly. Demo progression under native timing is not evidence for enhanced world rate.

## Predict from the native update order when possible

With alpha in [0, 1] measuring time since the latest completed tick:

- Interpolation displays `previous + (current - previous) * alpha`, one tick behind.
- Last-difference extrapolation displays `current + (current - previous) * alpha`;
  it can overshoot when movement changes.
- If the next native pose is derivable, display `current + (next - current) * alpha`.
  This avoids using the previous tick's rate to predict a changed rate.

Opponents that move using stored rates before their controllers choose new rates are an
example: at tick completion those new rates describe the next free-motion update. Derive `next`
with the native arithmetic: preserve the fractional track byte, wrap, signed word behavior,
and the order of lateral velocity and position updates. Use the shortest angular arc for
presentation. Predicting the endpoint does not prove the intermediate path is physical.

Compare each prediction with the next actual simulation pose. Contacts, resets and other
intervening writers can invalidate it; provide a correction/fallback policy. A match in
ordinary free motion is not a guarantee across collisions. Do not reuse the opponent model
for the player merely because the records share a layout: the player's fields can include
published displacement, and its next pose depends on unread input and different physics.

Extrapolation removes interpolation's deliberate presentation delay; it does not increase
input sampling or simulation frequency. Describe those limits separately from frame rate.

**Measure a prediction before you build on it.** Where a pose's rate changes every tick
(thrust and drag on a ship), `current + velocity × alpha` is wrong on nearly every tick: one
game's predicted camera missed the next tick's on 99 of 99 demo ticks, by 1 to 17 units, so
the whole landscape would step back at every tick. Interpolate between the last two ticks
there instead.

## Draw interpolated frames between fixed ticks

With the world on a fixed tick (16.7 Hz, say) and the ticks drawing nothing, a frame between
two ticks loads the previous tick's snapshot, moves it alpha of the way to the latest, draws,
and loads the latest back. The game state must come out as the tick left it.

- **Clamp alpha to [0, 1].** Alpha from a clock goes negative after a tick that ran early
  and past 1 after a late one. Outside the range a step scaled by alpha becomes huge: in one
  racing game the camera jumped to the finish line and the depth sort ran off its list into
  code (Line-F and illegal-instruction exceptions).
- **A sort order kept from the previous tick is invalid for mixed positions.** An object the
  camera passes during the tick can lie behind the mixed camera, with a negative distance
  ahead. A native walk that assumes positive distances then runs below its list and
  overwrites the variables after it. Leave such objects out of the frame; leave the tick's
  own sort unchanged.
- **Re-run, rather than mix, a routine that integrates by the step.** A routine that
  integrates lateral position, steering and its ring buffers by the step length gives the
  right pose when re-run from the previous tick's state with alpha × step. Mix separately
  what the tick sets after that routine (a camera turn set by the main loop) and what the
  routine integrates once a pass whatever the step (pitch, bounce, shake): a re-run adds a
  whole pass of those. Write a mixed value back where later code reads it again (a road
  slope that rereads the pitch); otherwise that part of the picture moves a tick at a time
  while the rest glides.
- **Keep sound interrupt state out of the snapshot.** Snapshot only what the drawing reads,
  and trace each region's writers rather than its neighbours. One snapshot held an engine
  sample change that takes two AUD0 interrupts; restoring it put back the first step's
  state, and the engine played one sample at the other's period, an octave off.
- **A frame must not write simulation outputs.** While a frame runs, skip writes to sound
  triggers, pitch targets (a frame wrote the engine pitch from the previous tick's revs),
  clock gates and score. Hold back the sounds and spawns the renderer starts (warnings,
  smoke), and save and restore the RNG it draws on. Conversely a tick leaves out what only the
  frames draw (HUD, map marker), and nothing draws into the screen on display.
- **Pace frames from the last swap, not from a new field.** Start the next frame right
  after the swap, so its part that does not touch the screen (the projection) overlaps the
  wait for the VBL to take the last frame. Compute alpha for the field the frame will be
  shown in: the next field, or the one after the last queued frame's, with at most one
  frame queued ahead of the one on display. Run the ticks due by then first, and force a
  frame at alpha 1 after 3 ticks without one. Waiting for the field to change before each
  frame left 28.8% of a 68040 idle.
- **Draw as fast as the frames go, in one mode.** Frames take as long as they take; whether
  a frame lands between two ticks or on one only changes its alpha. Do not switch back to
  drawing in the ticks when frames get slow, and do not keep a window that retries
  interpolation later: the frame rate then sticks at the tick rate for seconds after the
  scene gets lighter, and nothing in between 1 and 2 frames a tick is ever drawn. Where an
  interpolated frame costs more than a drawn tick, make the frame cheaper instead: leave
  out of the undrawn tick the presentation work only the frame needs, so it runs once.

Checks:

- A build that draws at alpha 0 repeats the last tick's frame pixel for pixel.
- Game state at the same tick is byte-identical with the feature on and off, in the demo and
  in play. Build a check variant (`NOBLEND`) that draws every frame unblended with the
  release's allocations, and compare data-hunk dumps after the same input. A build without
  the feature allocates less and moves the game's later allocations, so it does not compare
  ([control memory layout](#control-memory-layout-in-state-comparisons)).
- A test knob that draws n frames a tick at fixed alphas (0, 1/n, ...), or leaves the drawing
  out of n of every n+1 passes, whatever the time, makes per-pass state comparable with the
  A500's ([one loop pass per fixed tick](fixed-time-simulation.md#one-loop-pass-per-fixed-tick)).

## Keep fractional precision through projection

Smoother simulation does not remove quantization later in the renderer. A track-segment
racing game needs continuous camera pose across segment boundaries and full fractional object
depth through horizontal projection. Rounding distance to a segment or screen row first
made distant cars and roadside signs jump sideways when they moved to the next row.
Use the same fractional depth for placement and perspective scale, and sample road geometry
at each row's corresponding continuous depth rather than snapping to a segment endpoint.
Round to pixels only after projection.

Sprite changes can introduce a separate jump: bitmap size and viewing angle may change the
image origin even when the projected position is continuous. Anchor car images to a consistent
reference point and roadside signs to their ground contact. Check consecutive frames around
segment crossings, row changes and sprite transitions; a higher frame rate alone does not
establish smooth placement. Keep these presentation corrections separate from physics state.

Visibility needs fractional precision too. Comparing separately truncated object and camera
positions fails: their segment crossings happen at different times, making a steady
separation alternate across the distant-view and mirror cutoffs. Subtract full fixed-point
positions before comparing visibility bounds. Keep the native segment-index difference for
projection if it indexes road samples: visibility distance and projection index are different
quantities. Test both sides of each cutoff while advancing both positions together.

A renderer that collects visible objects while it samples the world (a ground drawn row by
row that notes each object cell a row crosses) misses objects between samples where the
samples lie farther apart than the grid, usually the distant rows. At the original frame rate
an object that came and went with the view went unnoticed; at 50 fps it flickers. Confirm it
from the game's own collected list frame by frame, then search the cells between consecutive
samples too (lines at most a cell apart cross every cell whose centre lies between them), in
the list's order, and only up to the original's distance limit.

Check continuity across track intervals before blaming interpolation. A fractional
camera-height term can use one interval while forward height accumulation begins with the next.
At each crossing that mismatch produced a vertical jump shared by the road and riders. Compare
the same world point immediately before and after a segment boundary, including table wraps
and section reloads. Align the fractional term with the interval being accumulated, and keep
road, scenery, riders and clipping on that same reference. If collision code reuses these
tables, trace the fields it actually consumes before calling the correction presentation-only;
a shared table alone neither proves nor rules out a gameplay effect.

## Control memory layout in state comparisons

A bigger slave can change where WHDLoad loads the game. An option-disabled build can diverge
from the original demo while an original slave padded to the same size reproduces the same
divergence from the unpadded original. At the matched load address, the padded original
and disabled patch matched the compared simulation state. This isolated a layout effect;
it did not prove why the original game depends on its address.

Record actual hunk bases and allocation sizes in local capture metadata, while keeping
published code references as hunk offsets. Compare original, layout-matched original and
option-disabled patch before attributing a divergence to new logic. Keep diagnostic
padding local and verify that it preserves executable contents and produces the intended
allocation layout. Align samples by completed simulation tick, with identical inputs.

A layout-controlled match does not establish equivalence to the normally loaded original,
nor does an option-disabled match validate enabled patches. State the comparison's scope,
classify renderer workspace separately, and retain the ordinary original comparison as a
separate acceptance question. Do not label unexplained differences as random noise.

A concrete address-boundary failure: native grid and opponent selection code used word-sized
additions and subtractions on full track addresses. A carry
or borrow across a 64 KB boundary was lost, misplacing cars or excluding them from the view.
Changing the slave size exposed a vulnerable allocation; a larger diagnostic build hid it.
Check address arithmetic at boundary alignments and compare corrected and original operations
at the same layout. Reproducing a latent native bug this way does not establish that users
encountered it with the unmodified public release; describe that distinction in release notes.

## Analyze a smaller timestep by units and writers

Begin with static code analysis when that is the requested scope. Build an inventory of
state, units, all writers, consumers, update order and cadence before proposing experiments.
For a fine step of h original ticks, keep physical state units unchanged where possible:

| Operation | Conversion to examine |
|---|---|
| Integrating velocity or acceleration | Multiply the increment by h. |
| An explicit acceleration-times-step-squared displacement | Multiply that term by h squared. |
| Force depending on speed squared | Keep the force law; scale the subsequent integration. |
| Derivative from adjacent samples | Divide the difference by the new interval. |
| Exponential retention r per old tick | Use r to the power h for a constant target; quartering the gain is only an approximation. |
| Slew limit per tick | Scale the rate limit, preserving precision and saturation. |
| Collision response | Separate impulses, position projection, continuous forces and event-triggered damage. |

Check the original finite-difference horizon and filters before changing them. Keeping an
old-duration history preserves that window, not the meaning of an instantaneous derivative.
Mixed-use fields need separation: a displacement used to copy a pose cannot also become a
normalized velocity without auditing both consumers.

Integer precision can dominate the conversion. Quartering a word-sized increment can erase
small forces and widen filter dead bands. Use remainders or wider shadow state as needed;
all native writers, including collision, reset, pit and initialization paths, must keep it
consistent. Preserve signed rounding and carry semantics rather than assuming shifts are
interchangeable with division.

Smaller steps also change the integrator's response. With constant acceleration increment A,
semi-implicit Euler gives old-tick displacement `v0 + A`; four quarter steps give
`v0 + 5*A/8`, despite the same final velocity. Decide whether acceptance means a more finely
integrated physical model or preserving the original handling. A correction derived for
constant force is not automatically valid for collisions or nonlinear forces.

Audit AI, randomness, thermal updates, clocks, effects and replay recording independently;
calling them four times as often changes behavior even with correct player equations.
Four substeps in one old-tick burst do not provide evenly spaced input response. Establish
when input is sampled, how pending time is represented, and which consumers need each
intermediate state. Finally, simulation and display clocks can differ: roughly 60 Hz updates
shown at 50 Hz alternate step counts unless presentation compensates. Choose cadence and
presentation together, then define handling and timing acceptance before implementation.

## Interrupt-driven simulation needs a short protected snapshot

Do not assume simulation advances in the drawing loop. A game can update physics from the VBL
interrupt while foreground code draws; removing a drawing wait then does not itself change
its simulation rate. Inventory the interrupt counters, input sampling,
physics period and independent game clocks before changing cadence.

If a foreground renderer copies several related fields, an interrupt can split that copy
between two physics ticks. Use a balanced OS Disable/Enable pair around the smallest complete
snapshot, preserving registers and native call/return semantics. Perform projection-table
rebuilds and other long work after Enable. Save all view inputs that must agree: road,
horizon, scenery and opponents can read different copies of the same pose. A consistent road
alone does not prove a consistent frame.

Validate both the copied values and the interrupt exclusion. Inspect executed PCs between
Disable and Enable, not just the VBR or a sampled counter, and retain a negative control.
Keep rate conversion separate from clock policy: finer physics need fractional remainders,
while lap clocks, decisions, damage and event gates may retain their original periods.

## LoadView is a publication request, not buffer retirement

A LoadView call can schedule a copper-list change without immediately stopping DMA from the
old screen. A call counter is therefore a publication marker, not proof that a bitmap is safe
to overwrite. Trace DMA bitplane pointers and CPU/blitter destinations through the handoff.
A patch can overwrite the displayed bitmap despite apparently alternating two software
buffers; flicker at the top of the view is a typical symptom.

Where the native main loop permits it, publish the new view and do CPU-only geometry work
while waiting for the next field. Before the first screen write, confirm the field has
advanced and drain the pending handoff. Other swap callers, pause and race-exit paths need
their own completion policy. Compare publication counts with completed displayed-buffer
changes and audit every pixel writer; do not report the former as visible FPS.

Derived projection tables also need lifecycle handling. Preserve canonical tables, derive
fractional tables from that copy, and restore the canonical values before the native next-race
initializer rebuilds dependent maps. Test a second race after a nonzero fraction. A first-race
pass can conceal cumulative table drift. Keep native duplicate-row selection rules intact
and require exact fetched-plane equality when the added fractions are zero.

## New camera poses expose word overflow in native clippers

Drawing a camera pose every field reaches poses the native rate rarely shows. Native 2D
clippers often take an edge's dx and dy with `sub.w`. A projection clamp of each endpoint
(for example ±32277) does not bound the span between them. When a large ground face is
clipped at the near plane close to the camera, an edge's ends can project more than 32767
apart. The span wraps, the border intersection lands on the wrong side, and the face fills
the view, sky included, for as long as the pose lasts. The same bug is usually in the
original game. Find it with a random camera sweep over a captured scene in a CPU emulator,
using a symptom detector based on geometry (for example a face whose vertices are all
above the horizon), not on pixels. Fix it in front of the native routine: when either span
overflows, split the edge at its 32-bit midpoint, recursively, and pass each half to the
unchanged native clipper. The halves lie on the same line, so edges that fit are drawn
exactly as before. Keep the native code's register contract, and restore the endpoint
words between halves if the clipper rewrites them.

## Redraw animation scripts without advancing them

Cinematic actors can combine drawing with script-cursor advancement. Calling
such a routine on every displayed frame accelerates the animation; disabling its active flag
can select a different interpretation of the record and cause flicker. Audit the routine's
writes before treating it as a renderer.

For a bounded replay, retain the pre-tick script state and the committed post-tick state.
Stage the pre-tick fields needed to reproduce the current pose, draw, then restore the
committed fields. Include counters, random state and effect creation where the replay touches
them. Preserve background restoration and compositing order: moving actors, room labels and
window scenery must be composed on every newly drawn image even when their logical state
has not changed. Input polling is not a sufficient gate for drawing a persistent label.

Keep world simulation, bitmap script advancement, input polling and display publication as
separate timing owners. A game can run a 10 Hz world clock and, for selected bitmap
sequences, one animation update every three display fields (50/3 Hz PAL, 20 Hz NTSC);
such rates are game-specific choices, not a general historical rate. Smooth transforms may still
advance on every render between bitmap updates. Check native per-cel holds as well as the
outer loop; one script update need not select a new bitmap.

At scene exit, restore temporarily borrowed authoritative poses or tables before clearing
prediction validity. Reset camera, object and effect histories at their actual ownership
boundaries, including skipped cinematics; a stale angular rate can move stars in a later
scene that does not natively rotate them. Do not erase native controls still owned by the
next mode, and do not confuse prediction reset with draining a pending display handoff.
Validate an early skip during motion and a second entry, not just a completed first pass.

**A draw pass can use up lists its step leaves.** When the draw marks each entry it uses
(occluding scenery pieces, texture dots, a broken object's shards), a second draw of the same
state finds them empty: every other picture lost the wall masking, half the dots, and the
shards. Save the lists at the step's draw and put them back before each draw-only job. At a
blended position, pick occluders again with the game's own routine for that position, and
blend shards by their image, since they change list entries between steps. Draw an object
whose image changed since the last step unblended, but moved by the blended scroll, so it
stays on the playfield.

## Pair recorded draw calls by identity, not by position

A game too tangled to interpolate at the state level can be interpolated at its drawing
primitives: record each tick's calls (lines, plots, shapes) as fixed-size ops, then draw the
recording several times between ticks, each op lerped toward its partner in the previous
tick's recording. A wrong pair shows as an object lerping against a different object.

- An op's index in the recording, or its object's table slot, is not an identity. A table the
  game keeps sorted (by depth, say) and compacts on removal moves an object to another slot
  whenever another object is inserted or removed. Key an op by the call site (the primitive's
  return address) plus values that stay constant through the object's life, such as a spawn
  velocity or an accumulated step that the native update adds to. Tell duplicate keys within one
  tick apart by occurrence order. Draw an op with no partner at its current position.
- A swap-remove compaction (the last record copied into the freed slot and handled at once)
  can be tracked exactly: note each removal's move, and a slot's entry is the record that had
  the slot at the end of the last tick, except in the iteration right after a removal. Confirm
  that nothing else moves records, in a replay of the main loop from a memory dump.
- Blend positions word by word. Blend a matrix word by word unless a word jumps past a
  threshold (16384 where 1.0 is `$7FFE`): that is a change of matrix, not a turn, so take
  the nearer tick's. Take discrete fields (colour, model, depth bucket) from the nearer tick.
  Draw unpaired entries on the frames nearer their tick: new ones from alpha ½, vanished ones
  below it.
- Code that writes the screen itself, not through the recorded primitives, can be recorded
  as a *site*. Hook it, record its registers (screen-relative ones as offsets) and the words
  it reads, and at replay run it again from the hook to its `rts` with them put back. Each
  site declares its rows (or a routine that works them out from the registers), its input
  registers, and a fixup for what it does besides drawing when it is not run. Copy the drawing
  loop of a site that also advances state (an animation step, a scroll) instead of re-running it.
- Each op type writes only some fields of the op. When the recorder clears only part of an op,
  a pairing test that reads a field this type never writes sees stale data. The first run can
  pass while a later one fails. No test
  may read a field its op type does not write. Validate a second run after a game over or a mode
  change, not only the first.
- Measure pairing directly: for each paired op, the distance it moves between recordings. Snaps
  that are not near-camera 1/z growth are wrong pairs; count them per scene.

## Give newly spawned projectiles an explicit presentation interval

A reused object slot is not proof of a continuous trajectory. Certify new identity at the
native constructor, invalidate the previous occupant's history, and determine whether the
first published position is the muzzle position or already includes a native movement step.
Predicting forward from an already advanced position can omit the visible near-muzzle
segment; waiting for two samples can instead hold the projectile still. Derive the first
interval from the native spawn/update order and velocity rather than borrowing ship history.
Apply the policy to every relevant constructor, not only the player's firing path.

Prediction is not collision detection. Bound visible prediction at a known impact or scripted
endpoint so that shots do not travel through a target before its explosion. Keep damage,
object retirement and collision tests on committed state; never pass temporarily staged
render positions into them. For fields such as asteroids and mines, verify which coordinate
space and object collection the native collision path actually reads. A convincing shot
image alone does not establish a hit on the same object.

Useful focused checks cover the first visible shot, the next native update, slot reuse,
an impact and scene exit, with prediction disabled as a control. Compare both authoritative
state and rendered positions. Spawn, scripted-shot and field-contact faults are distinct
failure modes; their offsets and record layouts belong in the project's documentation.
