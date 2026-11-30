# Moving a game into fast memory

The procedure for running a game's code, data and stack from WHDLoad's ExpMem or the OS's
Fast RAM while DMA data stays in Chip RAM. On a 68020 or later most of an old game's time
can be Chip-bus waits for its own instructions and variables; moving them is often the
largest single gain, and it needs no change to what the game computes. Fix the game for fast
CPUs first ([fixing an original for fast CPUs](whdload-fast-cpus.md)): moved code runs from
the cache and exposes every missing blitter wait and stale self-modified instruction.

Steps in order of cost. Measure each on its own (same-build A/B,
[§11](new-game-playbook.md#11-measuring-an-improvement)).

## 0. Get fast memory and know when you have it

- **Make ExpMem optional** (negative `ws_ExpMem`): a machine without enough memory still runs
  the original. Size it to the measured need: on a 1 MB A500 WHDLoad puts ExpMem in slow
  memory and must still load its overlays (one slave broke at 136 KB, worked at 80 KB).
- **Use it as fast memory only if it is outside Chip RAM and outside `$C00000–$DFFFFF`**
  (slow memory on the Chip bus), and only on a 68020+; otherwise move nothing
  ([gate on memory too](new-game-playbook.md#10-building-and-gating-patches)).
- Spilled `MEMF_ANY` blocks and CPU-only allocations: §10's
  [expansion-pool and `MEMF_PUBLIC` bullets](new-game-playbook.md#10-building-and-gating-patches).

## 1. Move the stack first

Cheap and often large: without a data cache every call, `movem` and local goes to the Chip
bus. Measured: 21.4 → 22.3 fps (68030) with the stack alone; another game 1.2–1.7 → 2.7
frames a tick; another 32.8 → 36.0 fps.

- Find every stack setting (`lea xxx,sp`, `movea.l #xxx,a7`); there are usually one or two.
  Measure the peak use (the lowest SP in a long trace, or a fill pattern) and give it room.
- Patch the stack setting before the patch list runs it, to the top of an ExpMem area.

## 2. Move a raw block of code and data (no relocation table)

For a direct slave's memory image, or any program loaded without a hunk relocation table.

- **Move code, data and stack as one block, by one distance.** PC-relative reads then stay
  right, and only absolute references need relocating. Leave everything DMA reads (copper
  lists, bitplanes, samples, blitter sources) in Chip RAM at its original address; check with
  a DMA/access census of a trace which addresses only the CPU touches.
- **Find the references by recursive disassembly**, seeded with every executed PC from traces
  (whole-session aprof profiles, Barto traces) plus dispatch, offset and code-pointer tables.
  Fail unless every executed PC is reached.
- **Classify every long immediate as address or number, and fail on unclassified ones.** Keep
  a `NOT_ADDRS` list of numbers that look like addresses: one relocated immediate was a copy
  destination computed as a sum, and the copy wrote 302 bytes past ExpMem's end. Hand-list
  data that looks like code and pointer tables the disassembly cannot see.
- **References from outside the block** (other overlays, a reloaded file): relocate them
  after every load (each `Fix`), and only where the site still holds the original value.
- **PC-relative reads that cross the block's edge** become a `bsr.w` to a trampoline placed
  in range, or `movea.l slot(pc),An` with the address in a slot.
- **Copy once, at the first entry after all patches are in**, then flush
  (`resload_FlushCache`). Patch lists keep applying where the code runs.
- **Developer build: make missed references fail at once.** Fill the abandoned Chip copy with
  `ILLEGAL`, and protect it with `resload_ProtectReadWrite` (needs WHDLoad's `MMU` option on a
  68030+; leave DMA areas and the VBL handler's page unprotected): a missed reference faults
  with a CoreDump naming the accessor ([MMU limits](whdload-mmu.md#protecting-memory-to-find-missed-references)).
  Count CPU accesses to the old range in a trace. Keep the fill out of the release.
- **State logs across layouts:** translate pointers into the copy back to program addresses
  before comparing. Numbers that happen to fall in the copy's range are mistranslated (23 of
  600 passes off by exactly the offset in one game): name them as exceptions.

Measured, one game on a 68030: code moved 23.4 → 32.8 fps, the stack 36.0, work memory and
data 37.8.

## 3. An OS game's `MEMF_CHIP` hunks

A hunk executable that asks for Chip RAM for everything (its code included):

- After loading (or reloading), copy the code part of each Chip hunk to `MEMF_FAST`, plus
  slots for crossing references, and leave its DMA data in Chip RAM.
- Walk the file's `HUNK_RELOC32` both ways: a reference into a moved part gets the new
  address, and a reference from a moved part is fixed in the copy.
- A `lea d16(pc),An` in a moved part that points into the part left in Chip cannot reach it:
  make it `movea.l slot(pc),An`.
- Fall back to running in place if the allocation fails.

## 4. Copy only the hot code

When the whole program cannot move, copy the hot range and redirect its entries:

- Take the redirect list from a trace: every absolute `jsr`/`jmp` into the range seen to run
  (one game: 123 sites). The slave's own hooks in the range continue into the copy.
- Audit PC-relative reads in the copy of data the game writes by address: patch them to read
  by address, or the copy reads a stale value.
- Code that uses return addresses or code addresses as keys (dispatch tables, operation
  records) must translate them back to the original addresses.

## 5. Buffers the blitter used

The blitter cannot reach Fast RAM. A buffer moved to fast memory needs every blitter user
converted to the CPU. Find the users with an operand-address access census over a traced
run (which instructions, and which blits, touch the buffer). Drawing into a fast buffer and
copying to Chip: [draw in fast RAM, copy to chip](new-game-playbook.md#10-building-and-gating-patches),
plus:

- **Copy only dirty rows.** Keep a nonzero flag per row (a line of a plane) for each Chip
  screen; skip rows zero in the buffer and already zero in that screen, and clear only rows
  found nonzero. One game: 31.7 → 35.7 fps on a 68020 with a 16-bit Chip bus.
- **Every path that swaps, points the display at a screen or clears must leave the mode
  first**, early exits included (an ESC straight to game over drew the score screen into the
  buffer).

## 6. Loaders and unpackers

Loading time is often an unpacker reading its own tables in Chip RAM. Profile a whole boot
with aprof, not field-boundary samples (those land in the VBL handler). Move the unpacker's
tables and buffers to fast memory and rewrite the loader's references to them: one game's
boot to the first race fell from 770 to 612 fields on a 68040. Rewriting the inner loop as
well took another game's load from 518 to 275 fields, proven equal on every packed member
under Unicorn.

## 7. Hidden Chip accesses

After the move, profile again for Chip reads that remain: ExecBase read from `$4`
([the Chip bus](../reference/amiga-hardware.md#the-chip-bus)), and code that tests whether a buffer is
in Chip RAM and silently takes a slower path when it moves.

## Verify

Per step: state comparison against the A500 over a long window (pointers translated),
frames at the swap identical, the developer build's protection through menus, gameplay, a
level end and a second game, and the machine matrix with fast memory present and absent.
