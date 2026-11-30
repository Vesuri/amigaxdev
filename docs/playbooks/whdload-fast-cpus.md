# Fixing an original for fast CPUs

A checklist for a game that misbehaves on a 68020 or later, with caches or Fast RAM, and for
making a game run correctly before enhancing it. A 68000 in Chip RAM hides most of these:
it is held off the bus during blits (blitter-nasty, `BLTPRI`), it has no caches, and its
code takes as long as the original authors tested. Each entry gives the symptom, the cause,
how to find the sites, the fix, and how to gate and verify it. The hardware rules are in
[Amiga hardware](../reference/amiga-hardware.md); this page is the WHDLoad procedure.

Work through it on the fast cells of the machine matrix
([§8](new-game-playbook.md#8-baseline-profile)) with the caches on, and keep every fix that
the 68000 does not need from changing what the A500 runs. Put each fix behind the patch
list's version check, always on if it cannot change the A500's behaviour, behind a `CUSTOMn`
otherwise ([§10](new-game-playbook.md#10-building-and-gating-patches)).

## Blits garbled, missing or drawn over each other

- **Cause.** The game polls BBUSY right after writing `BLTSIZE`, or the CPU draws, or swaps,
  before the last blit has ended
  ([Blitter](../reference/amiga-hardware.md#blitter): BBUSY latency, the 68000's masking).
- **Find.** Every BBUSY poll (`btst #6,2(aN)`, `btst #14,dmaconr`, `move.w 2(aN)` tests) and
  every `BLTSIZE` store. Then every place the CPU writes or reads a blit's destination, or
  publishes a buffer, after a blit without waiting first: the line drawer that returns with
  its last plane's blit running, CPU plots, digits and lines drawn after blits, the last blit
  of a scroll step before the field flag or swap.
- **Fix.** Each poll reads `DMACONR` once before it tests (WHDLoad's `BLITWAIT` does this).
  CPU drawing and swaps after blits wait for the blitter first. A `PL_PSS` over
  `btst #6,2(a6); bne.s` keeps the original flow.
- **Verify.** Frame comparison at the swap (screens of the same fields) on a 68020 and a
  68040 against the 68000. Add the waits on every CPU when they cost the 68000 nothing.

## A blitter-queue or interrupt-driven blit crashes (PC $4 or garbage)

- **Cause.** The CPU rewrites a blit queue while the blitter interrupt still runs it, or the
  blitter interrupt starts the next blit before the current one has ended
  ([Blitter](../reference/amiga-hardware.md#blitter): blit-queue drain). One game's 68060
  crashed at PC `$4` without caches.
- **Fix.** Wait for the queue to drain before rewriting it, and wait for the blitter in the
  interrupt before starting the next entry.
- **Verify the replacement's register outputs.** A wait routine that looks equivalent can
  leave a different value in a register the following code uses. One fix routed a start
  through the queue's wait, which left `a6` at the queue instead of `$DFF000`; the next two
  blits wrote their registers into memory on every CPU, in a published release. Diff every
  register and flag the original sequence leaves live, not only its effect on the blitter.

## Start-and-wait blits waste the CPU's time (an old slave's fix)

- **Cause.** Old slaves make every blit start wait for its blit (`move.w Dn,$58(a6)` becomes
  a `jsr` to start-and-wait), so a fast CPU idles through every small blit.
- **Find.** A tool over a memory image: starts followed, in straight-line code, by the
  game's own BBUSY wait with no access in between other than custom registers. One game
  had 91 such sites of 134. Starts where the CPU touches blit memory before the game's own
  wait (edge words written by the CPU) keep the full wait; starts that reach a branch first
  stay too unless you follow the branch.
- **Fix.** Those sites only start the blit and read `DMACONR` once. One 68020 went from
  15.76 to 19.11 fps (19.89 with all 134, unsafe sites included).
- **Verify.** Frames at the swap identical before and after on two CPUs.

## Half-drawn frames, flickering objects: drawing into the displayed buffer

- **Cause.** A swap hands the new buffer to the VBL (or copper) and returns; the next frame
  starts drawing into the other buffer while it is still on screen, until the VBL takes the
  new one. On the 68000 the next frame's first writes come late enough; a fast CPU gets there
  first.
- **Find. Instrument "shown".** At each swap, read the screen that is still displayed; read
  it again when the VBL takes the new one; report the planes and lines that changed. It is
  exact on any CPU and finds every writer: in one game a map marker, panel updates and a
  steering wheel, and undrawn passes clearing into the shown screen (41 of 43 starts at 25 Hz
  on a 68030).
- **Fix.** Before anything draws into the old front buffer, wait until the VBL has taken the
  handed-over frame. Move the wait after work that draws nothing, so the two overlap. A third
  screen recovers the time the wait costs (one 68040 fell from 29.8 to 24.6 fps).
- **Gate.** Gate the wait to 68020+ so the A500 runs the original; that matters most when
  game speed follows the frame rate, where any added wait slows the game.

## The picture tears or shows the other buffer from the top: swaps outside the vertical blank

- **Cause.** A swap delayed until the blits are done (a vertical-blank hook that waits for a
  late step's blits before restarting the copper) lands mid-display on a fast CPU: one
  68030/50 swapped at lines 34 to 178.
- **Fix.** When the blits are not done in the vertical blank, skip that field's swap and keep
  the buffers; never wait inside the vertical blank.
- **Verify.** A harness gate that breaks at the copper restart, reads the beam for N swaps of
  a held scene and fails any swap after the vertical blank (about line 25).

## Hangs at a fade or black screen; copper runs data; wrong colours; garbled first picture

Hardware rules, each found only on a fast CPU or real hardware:

- A field wait polls `INTREQR` for VERTB while a level-3 handler acknowledges it: wait on the
  beam instead ([Interrupts](../reference/amiga-hardware.md#interrupts)).
- A `COP1LC` write between another routine's `COP1LC` and `COPJMP1` sends the copper into
  data: jump through `COP2LC`/`COPJMP2` ([Copper](../reference/amiga-hardware.md#copper)).
- The new buffer shows a field late or torn: put a copper `WAIT` before the `BPLxPT` moves
  ([Copper](../reference/amiga-hardware.md#copper)).
- A fade writes the colour moves before the copper has read them, or a list inherits
  `BPLCON4`/`BPLCON2`, which FS-UAE starts at 0
  ([AGA display and palette](../reference/amiga-hardware.md#aga-display-and-palette)).
- AGA detected as PAL from a long `VPOSR` read
  ([Targets](../reference/amiga-hardware.md#targets)); mouse counter wrap at −128
  ([Input](../reference/amiga-hardware.md#input)).

## Wrong drawing only with the instruction cache: self-modifying code

- **Signature.** On a 68040/060 the picture is right with WHDLoad's `NoCache` and wrong with
  only the data cache off. The 68020/030's 256-byte instruction cache rarely still holds the
  patched loop, so it masks the bug; FS-UAE's 68060 did not show stale opcodes in one case,
  so an emulator pass proves nothing.
- **Find, fix, cost.** [§10 "Find self-modifying code"](new-game-playbook.md#10-building-and-gating-patches)
  and [flush after the final executable write](new-game-playbook-hardware.md#flush-after-the-final-executable-write).
  Include the game's own setup routines that rewrite renderer instructions, not only the
  slave's patches.

## Music loses notes; screens and fades flash past; an intro overlaps itself

CPU-timed audio DMA waits and CPU-timed screens, fades and loads:
[§8](new-game-playbook.md#8-baseline-profile). This includes a screen held only by
computation (table building behind a title) and a loop racing a field-timed sequence.

## The game runs too fast: it steps once per drawn frame

- **Cause.** The game advances one step per frame and its swap waits for "at least one
  field" (a copper flag, a VBL), so it runs at the CPU's frame rate. One game's attract cycle
  took 7 s on a 68060 against 40 s on the A500.
- **Find.** Fields per frame by state on the A500 and the fastest CPU (a frames histogram
  from the trace, or swap breakpoints).
- **Fix.** Count fields in the VBL server; make the swap wait until N fields have passed
  since the last swap, N from the A500's measured distribution (one game: mostly 3–4, so 3).
  The A500 keeps its frames; the fast CPU runs at the A500's rate. Decoupling game time from
  the frame rate is the larger alternative
  ([fixed-time simulation](fixed-time-simulation.md)).
- **Verify.** Fields per frame on every machine, per state (menus, play, high scores).

## Slow inner loops on a 68060; a keyboard that loses keys

- `movep` traps on a 68060 and is emulated by `68060.library`
  ([Targets](../reference/amiga-hardware.md#targets)). In a hot loop (a span filler), replace
  it with long or word writes masked to the bytes `movep` wrote, and check the replacement
  against the original under Unicorn.
- A keyboard handshake timed with a `nop`/`dbf` loop is too short on a fast CPU (and on any
  CPU if a slave has zeroed a boot-calibrated count): wait 3 raster lines, over the 75 µs the
  keyboard needs ([Input](../reference/amiga-hardware.md#input)).

## Caches and memory

Cache policy, `CACR`, `resload_SetCPU` and the icon's cache tooltypes:
[caches on fast CPUs](new-game-playbook.md#8-baseline-profile). Moving code and data out of
Chip RAM: [moving a game into fast memory](whdload-fast-memory.md).
