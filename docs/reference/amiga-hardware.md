# Amiga hardware and OS for a port

Target-side rules learned from native ports to A500 and A1200 targets. Read the
matching section before writing a copper list, a sprite, an interrupt handler, the takeover or
an audio driver. Numbers tagged **[000]** were measured on a 68000/OCS A500; re-measure them on
other targets. CPU code generation is in [68k optimisation](m68k-optimisation.md); emulator
use in [headless FS-UAE](headless-fsuae.md); building in [port toolchain](port-toolchain.md).

1. [Reference material](#reference-material)
2. [Targets](#targets)
3. [The Chip bus](#the-chip-bus)
4. [Memory](#memory)
5. [OS takeover and return](#os-takeover-and-return)
6. [Interrupts](#interrupts)
7. [Copper](#copper)
8. [Sprites](#sprites)
9. [Dual playfield](#dual-playfield)
10. [Write-only registers](#write-only-registers)
11. [AGA display and palette](#aga-display-and-palette)
12. [Chunky-to-planar, buffering and frame pacing](#chunky-to-planar-buffering-and-frame-pacing)
13. [Blitter](#blitter)
14. [Paula audio](#paula-audio)
15. [Input](#input)
16. [Files, WHDLoad and the OS lifecycle](#files-whdload-and-the-os-lifecycle)
17. [The shared framework](#the-shared-framework)
18. [Compiler traps in hardware code](#compiler-traps-in-hardware-code)

## Reference material

AmigaXDev installs these ([environment](../environment.md)):

| What | Where |
|---|---|
| Hardware Reference Manual (OCS/ECS) as web pages | `$ADCD/HTML/Hardware_Manual.html`; chapters: 2 Copper, 3 Playfields (dual playfield, scrolling), 4 Sprites, 5 Audio (state machine, direct output), 6 Blitter (speed, system DMA), 7 System control (priorities, beam position, interrupts), F CIAs, G Keyboard |
| The same as AmigaGuide | `$ADCD/ROM_Kernel_Manuals/Hardware_Manual` |
| Libraries and Devices manuals, autodocs, includes | `$ADCD/HTML/Libraries_Manual.html`, `Devices_Manual.html`, `I_and_A_3.5.html`; `$ADCD/Includes_and_Autodocs_3.5` |
| AGA registers (FMODE, BPLCON3 banks, 24-bit colour) | `$AGA_GUIDE` |
| Kalms C2P routines | `$AMIGA_SHARE/kalms-c2p` |
| WHDLoad autodocs (`resload_*`, flags) | `$WHDLOAD`'s developer package `Docs/` |

## Targets

| | A500 (68000, OCS/ECS) | A1200 (68020, AGA) |
|---|---|---|
| Memory to design for | 512 KiB–1 MiB Chip, assume no real Fast RAM | 2 MiB Chip, no Fast RAM (WHDLoad adds none unless the slave asks) |
| Compiler | `-m68000`; no 32-bit mul/div | `-m68020 -msoft-float` (optionally `-mtune=68020`) |
| Display | Up to 4 lores planes cost the CPU nothing ([Chip bus](#the-chip-bus)) | 8 planes; FMODE 3 wide fetches whenever the alignment allows ([Chip bus](#the-chip-bus)) |

- **Detect AGA with `GfxBase->ChipRevBits0 & GFXF_AA_LISA`.** On Kickstart 3.1 the AA bits are
  set only after `SetPatch`, so every boot path (Shell, Workbench, the slave) runs `SetPatch`
  first; otherwise an A1200 silently takes the OCS path. A
  `kick31.s` slave gets the same `SetChipRev(SETCHIPREV_BEST)` from `INITAGA`; without it
  KickEmu reports `$13` and with it `$1F` (one port's HIRES pointer was halved without it). Some
  Kickstarts expose only the internal MLISA flag (`$13` measured on an A1200): require
  both `GFXF_AA_ALICE` and `GFXF_AA_LISA`, or fall back to the chip IDs (Lisa `$F8` in `LISAID`
  `$DFF07C`, Alice in `VPOSR`), never the CPU type. A WHDLoad slave tests `LISAID` directly:
  the chip-revision bits WHDLoad passes on can lack the AA ones. Keep an ECS path if the port
  supports it.
- **Read PAL/NTSC from the line count with `VPOSR` V8..V0 only.** A long read of
  `VPOSR`/`VHPOSR` shifted right by 8 and masked with `$1FFFF` includes `VPOSR` bit 8, the
  lowest chip-ID bit: 0 on OCS/ECS, 1 on AGA (`$23` PAL, `$33` NTSC), so every AGA machine
  looks PAL (one game ran 20% fast on an NTSC A1200). Mask with `$1FF`.
- **A 68060 without `68060.library` reports as a 68040 in `AttnFlags`**, and it traps the
  instructions the 68060 does not implement (`movep`, 64-bit `mulu.l`/`divu.l`), which the
  support library emulates slowly. Gate on the instruction forms as well as the CPU
  ([sharing routines](m68k-optimisation.md#sharing-optimized-routines-across-020030040060)).
  FS-UAE's 68060 executes them unless `--uae_cpu_no_unimplemented=true`.
- Code that must stay correct on accelerated machines must not rely on 24-bit addresses: code
  that tags the top byte of pointers (`and.l #$00FFFFFF`) breaks when a buffer lands
  in 32-bit Fast RAM at `$01000000` or above. Keep such buffers in Chip RAM, or separate flags
  from pointers. Address arithmetic that relies on the 24-bit wrap breaks there too: an
  `lsr.l` of a sign-extended negative offset gives an address that wraps into place only
  on a 24-bit bus (use `asr.l`). Test such code with its data in Zorro III RAM
  (`a1200-040`, [named machine setups](headless-fsuae.md#named-machine-setups)).
- Re-run beam-deadline checks on a fast CPU (`--cpu=68040`): a slow CPU publishes late and hides
  early writes ([Copper](#copper)).

## The Chip bus

- **The CPU, blitter, copper and display DMA share the Chip bus.** On a 68000 every CPU access is
  a Chip-bus access; on a Chip-only A1200 every data access and every instruction fetched outside
  the 256-byte cache is one.
- **Up to four lores bitplanes cost the 68000 nothing**: the 68000 uses only every other Chip-bus
  slot, and up to four lores planes fetch only in the slots it leaves (Hardware Reference Manual
  chapter 6, "Blitter Operations and System DMA"). Below five lores planes the question is Chip
  RAM, not cycles: going from two to four planes costs Chip RAM and no cycles. Five or six lores
  planes, or hires, take CPU slots.
- **On AGA, fetch bitplanes 64 bits wide (`FMODE` = 3) whenever the screen can meet the
  alignment rules below.** FMODE sets the width of each bitplane fetch: 16 bits (0), 32 (1 or 2)
  or 64 (3). The display needs the same data either way, so wider fetches take a quarter of the
  Chip-bus slots and leave the rest to the CPU, blitter and copper. At FMODE 0 each lores plane
  takes one slot in eight: eight lores planes take every slot of a fetched line, and four hires
  planes do the same. It pays most with five or more lores planes (or three or more hires) and
  Chip-bound code; with four or fewer lores planes the CPU already has its slots and only blitter-
  and copper-heavy code gains. It does nothing for code that rarely touches Chip RAM, or outside
  the fetch window. One Chip-bound eight-plane screen went from 88.5 to 69.0 ms per step
  (Chip-bus time 26.5 → 8.08 ms) on FMODE 3 alone, while gameplay that was not Chip-bound did
  not change. A port may pin FMODE 0 on purpose so an A1200 fetches like an A500.
- **What FMODE 3 requires:**
  - every bitplane pointer on an 8-byte boundary, checked in code (`static_assert` the
    picture size and check the buffers at run time);
  - a fetched width that is a multiple of 64 pixels, and modulos that keep every row 8-byte
    aligned. The displayed width need not be: 608 hires pixels can be shown from 640-pixel rows
    with the padding masked by the display window;
  - its own `DDFSTRT`/`DDFSTOP`: the OCS formulas do not apply. One measured hires window fetches
    `$38..$c8` on AGA against `$3c..$cc` on ECS. A 320-pixel lores window fetched from `$20/$98`
    works but its `$20` start costs sprites 3–7 (below); the same pixels at the same place come
    from `$38`/`$b0` with every sprite (checked in real video). The framework's AGA branch is an
    unmeasured pair. Derive the values for your width and validate the picture ([AGA display and
    palette](#aga-display-and-palette));
  - coarser hardware scrolling: at 64-bit fetch the pointers move in 8-byte (64-pixel) steps,
    so a smooth horizontal scroll needs the AGA delay bits in `BPLCON1` ([AGA display and
    palette](#aga-display-and-palette)) and a fetch window one 64-bit fetch earlier. A recipe
    checked in real video for a lores 8-plane left scroll by s pixels: `DDFSTRT` `$18` with
    `DDFSTOP` `$b0` (one fetch more than `$38`/`$b0`; check what the earlier start costs the
    sprites, below), each modulo 8 bytes less than without the extra fetch, pointer = plane +
    ceil64(s) / 8 − 8, delay ceil64(s) − s on both playfields, and 8 bytes of padding before
    each plane for the fetch at s = 0;
  - an OCS/ECS path that writes FMODE 0 (detect AGA as in [Targets](#targets));
  - when an original's screens move to an 8-byte boundary, every reference to them moves
    too, data tables of line addresses included (a gauge marker drawn from such a table
    landed 6 bytes off unnoticed). Verify by per-line frame hashes against an FMODE 0 build.

  FMODE bits 2–3 set the sprite fetch width separately; writing 3 leaves sprites at 16 bits.
  Write FMODE with the rest of the mode, on both paths, never inherit it: nothing guarantees what
  the last OS screen left there.
- CPU reads of blitter targets wait for pending blits ([Blitter](#blitter)).
- **Count the hidden Chip accesses.** `movea.l 4.w,a6` reads ExecBase from Chip RAM every
  time (one game did it 57 times a frame); keep ExecBase in a local or a register. A stack in
  Chip RAM makes every `jsr`, `rts` and `movem` wait for the bus on a CPU without a data cache
  over it: in one A500 trace the stack took 128,000 of 722,000 CPU data accesses to Chip, the
  most of any data outside the screens and custom chips. Put the stack in Fast RAM when there
  is some.

## Memory

- **`MEMF_CHIP` only for what DMA reads**: bitplanes, copper lists, sprites, Paula samples,
  blitter operands. Everything else `MEMF_ANY`, so it uses Fast RAM when present.
- **Reserve all game memory at startup, all-or-nothing**; no Exec allocation after the startup
  checkpoint. Allocate large blocks before many small ones.
- **`__chip` static initialisers are discarded**: `.MEMF_CHIP` is a BSS hunk. Fill Chip data at
  runtime and guard it in the link audit (otherwise, for example, a waveform becomes silence).
- **The stack is small.** A Shell task gets the default 4 KiB stack; big buffers go in BSS or the
  heap. An 800-byte automatic buffer corrupted an asset cache below the stack (the same binary
  passed with 16 KiB); check a 256-byte canary at the stack bottom in the verifier. Code running
  in exception/trap context measured a 6 KiB system stack under FS-UAE and must leave room for
  the whole interrupt chain; a 32-byte margin corrupted Exec during a VBI.
- **Keep the original pointer when aligning**, and free that pointer with the same size.
- **Wide AGA fetches need 8-byte-aligned plane pointers** and rows padded to the fetch unit
  (for example, pad to 640 px and allocate +8 bytes).
- **Audit allocations from the host**: AllocMem/FreeMem breakpoints across repeat launches and a
  low-Chip run (this catches per-launch leaks). To measure transient Chip residency, watch
  Exec's Chip `MemHeader.mh_Free` from gdb for the low-water mark and walk the free list at
  checkpoints for the largest block. Debugger stops make these runs useless for
  timing.

## OS takeover and return

The ports take the machine over: per-line copper work and direct Paula need it, and an OS screen
re-inserts the system copper list after every `WaitTOF`.

**Takeover order** (restore-checked):

1. Save `ActiView`, `GfxBase->copinit`, `DMACONR`, `INTENAR`.
2. `LoadView(NULL)`, `WaitTOF` twice.
3. `INTENA`/`INTREQ` = `$7fff`; all DMA off.
4. Swap the VERTB vector under `Disable` ([Interrupts](#interrupts)).
5. Install your copper list **with display DMA off**, then enable DMA `MASTER|COPPER|RASTER`
   (copper last). Otherwise an OS copper frame intermittently resets one-time register writes.
6. `INTENA` = `INTEN|VERTB|PORTS`.
7. `Forbid` for the whole run. Nothing inside may `Wait`; library opens/closes and `WaitTOF`
   pairs stay outside.

**Return order**:

1. Stop your own interrupts and DMA.
2. `COP1LC` = saved `copinit`, strobe `COPJMP1`; `BPLCON3` = `$0c00` on AGA; copper DMA on.
3. Drain the blitter; restore the VERTB vector.
4. Clear everything, then restore the exact saved `DMACON`/`INTENA`.
5. `Permit`; `LoadView(saved)`, `WaitTOF` twice.
6. Free display memory only after DMA has stopped. `LoadView` restores neither `COP1LC` nor
   DMA; freeing first returned to an all-white Workbench.

- **Prove the return with readable state**: `ActiView`, the vector, `DMACONR`, `INTENAR`
  (`COP1LC` is write-only), with a restore-check make target.
- **Leave sprite DMA off unless sprites are used**; if used, point idle channels at an empty
  sprite every frame. The OS turns sprite DMA on inside an I/O window (`DMACONR` 038Fh
  before one, 03FFh after, measured on an A1200 68030 model), so taking back only disk and
  blitter DMA leaves the sprites fetching from wherever the OS left their pointers:
  clear sprite DMA when retaking the machine, and load all eight `SPRxPT` with a cleared
  Chip sprite in every copper list.
- **For disk I/O, hand back interrupts, not the display**: restore the VERTB vector, saved
  `INTENA`, `DISK|BLITTER` DMA and the keyboard ICR, then `Permit`; keep `LoadView(NULL)` and your
  copper/raster DMA, and reverse on return. `WaitTOF` works in this window and a loading panel
  stays on screen.

## Interrupts

- **Replace `SysBase->IntVects[INTB_VERTB]` (under `Disable`) instead of `AddIntServer`.** This
  drops graphics.library, gameport.device and timer.device off the vblank: ~780 µs a frame,
  3.9% of wall clock [000]. Keep an `AddIntServer` build
  for bisecting. Consequences:
  - The handler clears `INTREQ` VERTB itself, or level 3 re-triggers forever.
  - `WaitTOF` is dead while the vector is yours (graphics.library's server signals it). Wait on
    your own vblank counter, and restore the vector before the closing `LoadView`/`WaitTOF`.
- **Leave PORTS (level 2) on Exec's chain; hook the keyboard through `ciaa.resource`.** Starving
  FS-UAE's host-filesystem trap server resets the emulated machine; leaving it costs ~0.3%
  [000].
- **Mask `INTF_BLIT` during takeover** unless you use an interrupt-driven blitter queue
  ([Blitter](#blitter)): each
  blit-done was a useless graphics.library dispatch, ~6 × 52 µs per render iteration [000].
  Restore `INTENA` verbatim; the OS needs it for QBlit.
- **Treat BLIT masking as scoped ownership, not a one-time boot setting.** Trace writes
  enabling bit 6 from boot through race entry, overlay reload, pause/resume, pits and menus.
  Prove both graphics.library QBlit/QBSBlit queues remain empty during the owned interval
  and audit other BLIT servers before masking it. In one slave a 68020+Fast trace had BLIT
  disabled, while accelerated profiles enabled it and paid for empty interrupts on every
  blit; one CPU's trace does not establish the others' state. Save the entry BLIT
  enable state, acquire at the rendering epoch and resume, and check INTENAR at draw entry
  for re-enables. Restore the owned bit on every exit, fault and unload, without overwriting
  unrelated interrupt changes. INTENA uses set/clear writes: writing a saved INTENAR value
  directly is not a restoration. Test lifecycle and injected-fault paths as well as racing.
- **Publish objects to the interrupt handler only after they are fully built**, guarded by a flag
  set on the last line of `initialize()`, not a non-null pointer. A VBI during construction
  installed a half-built copper list and latched it: a black screen whose probes each read
  healthy but were mutually inconsistent.
- **VBI work stays well under one frame**; bracket it with `VPOSR`/`VHPOSR` reads. Overrun
  silently drops a displayed frame (for example, a 19.7 ms decode in the VBI).
- **Copper, bitplane and sprite publication run first in the VBI**, then input, then audio: a
  Paula restart can busy-wait and must not delay a beam-critical write.
- **Never run the original's timer-driven game body inside the Amiga interrupt.** The VBI counts
  ticks and updates time, input and Paula; the main loop runs the original's handlers at points
  where the engine is provably not drawing (one port went from 238 bad frames to 0). Run
  original callbacks only at safe return points.
- **Derive a PC timer from the beam**: `vblank_count * 313 + line`, re-read until the count and
  `VPOSR` agree; a read just after line 0 that looks backwards is zero elapsed. BIOS ticks:
  accumulate 1193182 per VBI and tick every 65536 × 50 (exact at the 15625 Hz line rate)
  Game timing in general: [fixed-time simulation](../playbooks/fixed-time-simulation.md).
- **Never poll `INTREQR` for VERTB while a level-3 handler runs.** A handler that
  acknowledges VERTB as soon as it is taken clears the bit before a poll
  (`btst #5,$dff01f`) can see it, except by timing: on a fast CPU the poll never sees it and
  hangs (a black screen). Wait on the beam for the next field's line 0 (V8 set, then clear)
  or on a counter the handler increments.
- **Count fields with a VERTB server above graphics.library's** (`AddIntServer` with
  `ln_Pri` 20 works), so a task that `WaitTOF` wakes already sees the new count. CIA-A's TOD is not a field counter: FS-UAE ticks it a little after the vblank
  (a wait on it took two fields), and some machines clock it from the mains.
- Main-loop/interrupt shared state goes under nested `Disable`/`Enable`; no interrupt handler
  allocates.
- Under WHDLoad the VBR is moved and the real vector table belongs to WHDLoad; never assume
  vectors at 0. Exec `IntVects` takeover is unaffected. For exception vectors see
  [WHDLoad MMU](../playbooks/whdload-mmu.md#whdload-owns-the-real-vector-table).

## Copper

- **An all-zero copper word halts the copper** for the rest of the frame (`MOVE #0` to register
  `$000`). Symptom: the whole screen uses the top region's pointers and modulos, which looks like
  a geometry bug. Either prefill every list with copper NOPs (`$01FE0000`; the framework's
  `CopperList` constructor does) or write every slot up to the terminator and check the built
  length. A NOP does not excuse an unwritten slot: when you
  add or move a slot, check both ends.
- **Slot 0 (`WAIT 16,0`) and the last slot (`WAIT 255,254`) belong to the constructor**;
  per-frame builders start at 1. A variable-length list terminates right after its content, or
  double-buffered lists run into stale tails and flicker.
- **Colour MOVEs take effect immediately** (there is no one-line latency). For a split at line R:
  `WAIT (R-1, $E0)` in the right border, then **pointers first** (a late pointer breaks the
  band; a late colour is a few-pixel edge), then colours. Keep the horizontal position in
  `$C0`–`$E2`. Six pointer MOVEs overrun ~16 px into the band's first line, so a colour that
  must hit the first pixel needs its own slot before the pointers.
- **One WAIT per scanline; drop zero-height bands.** A WAIT already satisfied runs its pointer
  writes into the visible area.
- **Never poke a live list's `BPLxPT` mid-frame**: a torn hi/lo pointer garbages a frame. Swap
  pointers in the VBI. Colour-only mid-frame pokes are tolerable.
- **"In the VBI" is not "in the blank".** A handler that does game work first reaches the swap
  late (one port measured 49 of 49 presents at lines 46–149). A rewritten WAIT whose line is behind the beam
  blocks the copper until the next field and skips every later band. Do copper work first, stamp
  the beam line at every publication and keep a standing "late" counter that must read 0. A
  frame-boundary dump cannot see this (twelve clean captures preceded a broken screen).
- **Sprite pointers have an earlier deadline**: the copper writes `SPRxPT` at the list's first
  WAIT (line 16 in this layout) and sprite control words are fetched around line 25, so both must
  be final before then. A slow A500 render hides a violation; a 68040 exposes it (31 of 32
  advances at line ≤ 16 on a 68040 in one port, with zero violations reported on an A1200).
- **A list whose pointers move must be double-buffered**: build the inactive one, then `COP1LC`
  + `COPJMP1` in the VBI; never edit the active list. Drop "last value written" caches: they
  compare against the live list while you write the stale back one. An immediate `COPJMP1` is
  safe only at vblank (all handoffs measured at lines 1–3 on 68020/030/040); mid-frame it
  smears sprites.
- **Alternative handoff**: write `COP1LC` without `COPJMP1` from the main thread at safe lines,
  and retire the old buffer at the next VBI; a late interrupt can then never restart a list
  mid-screen.
- **When the CPU swaps lists through `COP1LC`, jump inside lists through `COP2LC`/`COPJMP2`.**
  A list that jumps by a `MOVE` to `COP1LC` then `COPJMP1` can be sent into data if the CPU's
  `COP1LC` write lands between the two: the copper then runs from a mixed address every field.
  It shows only rarely (minutes of play); with `COP2LC` for internal jumps `COP1LC` only ever
  holds a list head.
- **A list whose `BPLxPT` the VBlank interrupt swaps starts with a `WAIT` for an early line**
  (line 8, before the display window). Without it the copper loads the pointers at the top
  of the field before the interrupt has swapped them: the new frame shows a field late, and a
  copy into the other buffer tears.
- **Point the copper at a blank list before freeing or reusing memory it displays**, also
  for in-game exits, not only at the return to the OS: until the next field the old list
  still fetches it (a field of garbage).
- Install a list built during a frame at the end of that render, never partway through.
- Bitmap height equals the number of lines the copper gives its region.
- **Hardware scrolling by pointer**: a circular bitplane whose pointers advance each line scrolls
  vertically with no copying; refill hidden lookahead rows in blocks.
- **Screen shake is a display scroll, not a repaint.** Shift right with the `BPLCON1` delay;
  shift left by fetching one fetch unit further on (`BPLxPT` + 2 at FMODE 0, + 8 at FMODE 3:
  [FMODE 3](#the-chip-bus)'s scrolling recipe) and delaying by the rest; move the
  hardware sprites by the same amount. Clip retained content a few pixels wider than the
  window so the exposed edge columns hold real pixels. One game saved about 39 ms of
  blitter-bound repaint per shaken update.

## Sprites

- **Chaining reuses a channel without copper writes**: `[ctrlA][dataA][ctrlB][dataB][0,0]` in one
  buffer; after VSTOP the DMA reads the next control words. The second VSTART must be **strictly
  greater** than the first VSTOP. Double-buffering a chained channel duplicates the whole
  chain; mirror the control words per frame rather than copying the block (that was ~1% of wall
  clock).
- **Sprite pair 0/1 uses COLOR17–19 (`$1A2`/`$1A4`/`$1A6`)**, pair 2/3 COLOR21–23 (`$1AA`…), every
  eight bytes. COLOR16 (`$1A0`) is never displayed by a sprite; writing pens from `$1A0` puts every
  colour one register low.
- **HSTART is `$80 + x`** for a playfield whose first pixel is at DIWSTRT's `$81`; `$81 + x` is one
  lores pixel right (measured). `HSTART = ((SPRxPOS & $FF) << 1) | (SPRxCTL & 1)`. Fit the
  offset from a dumped plane buffer composed with the sprite words, not by eye; then confirm
  in the real video (below).
- **Over a pen-0 playfield pixel a sprite wins at every `BPLCON2` value.** Priority cannot hide a
  sprite where the playfield draws nothing; blank the sprite's pen or end it.
- Lower-numbered channels cover higher ones; assign parts front-to-back in the original painter
  order.
- **AGA sprite colours come from a 16-entry bank** (`BPLCON4` bits 7–4 even sprites, 3–0 odd):
  entry `bank·16 + 4·(pair & 3) + colour`, so with bank `F` pair 4/5 shows `F9`–`FB` and 6/7
  `FD`–`FF`. In a 256-colour game no bank is free: census the entries actually displayed on
  every screen the sprite appears on, give each exact game colour its own channel (sprite 6
  colour 2 = `FE`), and steal one never-displayed entry for the rest, set only in frames that
  show the sprite (for example, a mouse pointer on `F9`).
- **Bitplane DMA from `DDFSTRT` on takes the sprite slots there**: sprite n fetches at
  `$15+4n`/`$17+4n`, so `$20` leaves sprites 0–2 and `$30` costs sprite 7. A channel without
  its slots showed as a fixed-width block that moved only vertically (the framework's AGA
  `$20`). Composing dumped sprite words over the planes cannot see this: check sprites in
  the emulator's real video (a one-field `monitor profile` screenshot,
  [headless FS-UAE](headless-fsuae.md#harness-commands-native-builds)).
- **Put `SPRxPT` before a 256-colour AGA palette in the list**: the 24-bit palette is ~530
  MOVEs, about ten lines after the first WAIT at line 16, past the line-25 control-word fetch.
  Sprite data per display buffer, next to its list, avoids writing words DMA is reading.

## Dual playfield

- **PF1 is the odd planes (1/3/5), PF2 the even (2/4/6), and so are the modulos** (`BPL1MOD`,
  `BPL2MOD`). Two independent interleaved bitmaps, one per playfield, each need only their own
  modulo, and each layer keeps its own buffering: for example, double-buffered terrain on PF1
  and a single-buffered cockpit on PF2, rewriting only PF1's pointers at the swap.
- **PF2's pen 0 is transparent and PF1's is the background** (COLOR00), so PF1 has four colours
  and PF2 three. With two planes each, PF1 is COLOR00–03 and PF2 COLOR08–11; COLOR08 is never
  displayed. Count the colours in each region before deciding the split (remapping a source
  pen may be needed to fit PF2).
- `BPLCON2` bit 6 (`PF2PRI`, `$0040`) puts PF2 in front; it is inert without `DBLPF`.
- **A pen-level oracle cannot see a wrong colour register.** Read the copper back and check each
  PF2 register against its PF1 partner.

## Write-only registers

- **Every write-only display register (`BPLCON2`, …) is scene state with a named owner.** A list
  that does not write `$104` inherits whatever the previous scene left (a gauge drawn over the
  cockpit, but only after a scene change). Program sprite and playfield priority explicitly;
  never depend on the OS value.
- **`PFxP = 0` is playfield in front of every sprite**; `PFxP = N` is behind groups 0..N-1;
  `PFxP = 4` (`BPLCON2 = $0024`, what Intuition and the framework's `setPlayfield` write) is every
  sprite in front. It is easy to get both arms of an `#ifdef` inverted.
- **Never cache a write-only register's value**; one 16-bit store is cheaper than reasoning about
  who wrote it last.
- A 68000 read of `$DFF104` returns the floating bus; gdb's read under FS-UAE returns the stored
  value. Cross-check with `BPLCON0` (`$DFF100`). Use two marker functions rather than one with a
  tag argument: a breakpoint fires at entry, before the body records the tag.

## AGA display and palette

- **Reuse a proven mode and validate the words it writes.** A proven 320×200×8 mode: FMODE 3,
  interleaved 320-byte rows, `BPL1MOD`/`BPL2MOD` 280, `DIWSTRT` `$3881`, `DIWSTOP` `$00c1`,
  `DIWHIGH` `$2100`. The framework's AGA data-fetch branch is otherwise unverified.
- **`DIWHIGH` is always written, never inherited**; DIW is in lores, non-interlaced units.
- **The PAL displayable lines are `$1D`–`$137`** (29–311, Hardware Reference Manual table
  3-13): `DIWSTRT` vertical `$1D` or later, `DIWSTOP` `$138` at most. Rows above `$1D` fall in
  vertical blanking.
- **An own copper list writes `BPLCON4`, `BPLCON1`, `BPLCON2` and `DIWHIGH`.** FS-UAE starts
  them at 0, so only real hardware shows inherited values (one picture was garbage on a real
  A1200). In `BPLCON4` (`$10C`) write the bitplane XOR bits 15–8 as 0 (an inherited value
  remaps every pen) and the sprite bank bits 7–0 as the sprites need: the system's `$0011`
  puts sprites at COLOR16–31 ([Sprites](#sprites)); `BPLCON4` 0 moves them to COLOR00–15. The
  system's `BPLCON2` is `$0024` ([Write-only registers](#write-only-registers)).
- **AGA `BPLCON1` (`$102`) delays in 35 ns (super-hires) units, its new bits apart from the
  old ones.** Per playfield the delay is 8 bits: PF1H7–6 in bits 11–10, PF1H5–2 (the OCS lores
  pixels 0–15) in bits 3–0, PF1H1–0 (quarter lores pixels) in bits 9–8; PF2 likewise in bits
  15–14, 7–4 and 13–12 (AGA Guide, `BPLCON1`). A lores delay d of 0–63 is d bits 3–0 in bits
  3–0 and d bits 5–4 in bits 11–10 (PF1), 7–4 and 15–14 (PF2). Putting the 16- and 32-pixel
  bits into 13–12 scrolls the even planes by quarter pixels (12.75 instead of 60).
- **Check a hardware scroll in real video, not only through a model of the registers you
  wrote.** A copper-list decoder that shares the author's misreading of a register passes;
  the emulator's screenshot of the field does not. Prove that the real-video check sees what a
  decoder cannot with a plant only the picture shows (a `BPLCON4` XOR value).
- **Interleave the bitmap so chunky and planar share the row offset** (`y * 320`): one multiply
  serves both.
- **A 24-bit colour is two MOVEs**: high nibbles, then `BPLCON3` LOCT (`$0200`) low nibbles, with
  a bank switch every 32 colours; restore bank 0 with LOCT clear. A 256-colour load is ~528 MOVEs
  (a full list is about 558 longs). VGA 6-bit to 8-bit is `v << 2 | v >> 4`; a measured transfer
  table can replace a fitted gamma.
- **Record each colour MOVE's slot once and patch words in place** for palette changes; rebuild a
  list only after waiting for display blank, and apply queued palette changes at publication time
  (a mid-frame change splits one frame). If the colour MOVEs sit in the list's first lines,
  the CPU patches them only after the copper has read them (wait for line `$20`, not vblank
  or line 0): a CPU trailing the copper makes it read the old high and the new LOCT low
  nibbles, off by 16 for a field wherever a fade step carries.
- Keep sprite palette setup from overwriting the 256 game colours.
- **To give few-bit source colours (12-bit, say) 256 pens, take a colour census first**:
  capture the frames of every level (one game had 491 distinct colours over 14,551 frames),
  then take the most popular colours of a pixel-weighted histogram plus the colours farthest
  from them in CIELAB (200 + 40 showed 99.3% of pixels exactly). That beat Wu's quantiser,
  dithering and a colour cube; per-level palettes were not worth it. Build the palette and
  remap the shade tables once at start-up.

## Chunky-to-planar, buffering and frame pacing

- **Full rows: Kalms `c2p1x1_8_c5_bm`** (width a multiple of 32, x a multiple of 8); it reads 32
  bytes past the source, so allocate +32. For dirty rows, call a row converter through a C ABI
  wrapper (the shared [Kalms adapter](../../share/kalms-c2p/README.md)). Record the pinned upstream revision.
- **Know the c2p's reference speed before optimising it.** Kalms gives `c2p1x1_8_c5_030_2`
  1.22 frames for 320×256 with all DMA off on a 50 MHz Blizzard 1230-IV, about 20.6 ms at
  288×240; FS-UAE measured 20.0 ms with the display on (about 36 clocks per Chip store on
  the 68030). At that speed only fewer bytes to Chip help. Convert contiguous rows in one
  call (per-row calls cost 12–15% in set-up), which may need rows as wide as the view:
  a 288-pixel row is 36 bytes, a multiple of 32 bits but not 64, so FMODE 1. That is a
  per-CPU trade-off: on a Chip-bound 68040 FMODE 1's extra display slots made the c2p 13.1 →
  17.5 ms, so from the 68040 on keep padded rows at FMODE 3.
- **A copper-chunky renderer writes a Chip word per pixel** (colour MOVEs as pixels): move
  its copper lists to Fast RAM first, then show them through a c2p. With the lists in Fast,
  walls and floors on a 68030 went from 29.3 to 20.3 ms a frame (67 to 60 on a 14 MHz 68020).
  Then have the writers store pen bytes straight into the linear buffers the c2p reads, which
  removes the colour-to-pen pass (17–22% less work a frame); check pens against a
  colour-word build in still frames.
- **Dirty rectangles**: 16-pixel aligned, merged on overlap, bounded; overflow unions, never
  drops. Combine a frame's bounds *before* C2P alignment, so separately aligned strips
  don't overlap. Compute bounds from what was drawn, never from shadow
  comparisons. For sparse updates a 16-pixel C2P that stores only final plane words and sparse pixels use per-pixel `BFINS`; 8-pixel and hybrid C2P gave no
  gain in one measured port.
- **Verify a C2P against a bit-level reference, hooking every destination store**, which catches
  intermediate values written to the shown bitmap. Keep the full-frame verifier out of
  speed measurements.
- **A double-buffered back buffer also converts the rectangles changed in the previous update**,
  or partial updates show two-frame-old pixels.
- **Single-buffered publication waits for the display-end edge** (line `$100`) as an edge, not a
  level; a late update publishes at once and missed slots are not queued (one port went from
  33–48 to 46–50 updates/s, no visible tearing).
- **Pace completed frames, never drawing calls**: one wait and one publication per completed
  frame.
- **On a fast CPU, wait until the VBlank has taken the last handed-over buffer before drawing
  the next**, or the CPU draws into the screen on display (half-drawn frames, flickering
  objects); put work that does not draw before that wait. The wait costs rate (one 68040
  29.8 → 24.6 fps); a queue of finished frames recovers it: draw into extra screens in free
  Chip RAM and let the VBlank show one per field, writing `BPLxPT` before the display starts.
  Place the screens so that the original's low-word offset arithmetic stays inside one 64 KB
  bank. Swap only inside the vblank: skip a swap that would be late rather than waiting for
  it mid-field.
- **Redraw only changed bands**: give each 8-row band of each screen a signature of the
  drawing operations in it, clear and redraw only bands whose signature changed, and
  invalidate the signatures on any draw that bypasses the record.
- **Game time comes from a real-time clock in the original's units**, not a fixed credit per
  drawn frame, which runs slow motion when an update spans two frames. On fast CPUs cap
  source-defined animation loops at one step per field. See
  [fixed-time simulation](../playbooks/fixed-time-simulation.md).
- **Double buffering costs a second bitmap (64,000 bytes at 320×200×8) and every dirty region
  twice**: decide on measured headroom (~95 KB free was too little in one port).

## Blitter

- **The blitter is a measured candidate, not free.** On an A500 it shares the bus with the CPU: a
  whole-row blitter paint was byte-exact and 2× slower; only blits that replace CPU work (a
  D-only clear) paid [000]. On faster CPUs it can become the bottleneck.
- **Read `DMACONR` once before polling BBUSY.** Agnus sets BBUSY a cycle after the `BLTSIZE`
  write, so a fast CPU's first `btst #6,dmaconr` can read it clear and then load the next blit
  over the running one or draw under it. Do a dummy read first (`tst.b dmaconr`), as
  WHDLoad's `BLITWAIT` macro does. A start that the code itself waits for before its next
  blit, with no memory access between, needs only that one read, not a full wait (one game
  went from 15.8 to 19.1 fps on a 68020 by dropping such waits).
- **Drain before CPU access**: CPU reads of blit targets wait, and CPU writes, cache eviction,
  free and teardown all need the blitter idle. Code written for a 68000 often skips this by
  accident: with `BLTPRI` set and the code in Chip RAM the 68000 is held until the blit ends,
  so it never reads BBUSY set after a `BLTSIZE` write (0 of 4032 reads in one game), while a
  68020+ running from its cache runs beside the blit (6208 of 6208 read set on a 68040).
  Wait for the last blit before CPU drawing into its area and before a buffer swap or a
  frame-ready flag.
  Audit library calls as well as direct register writes: an asynchronous `BltClear` must
  finish before the CPU reuses its buffer. In one slave the clear raced LZW dictionary use on
  68040; waiting for completion fixed corruption with full MMU and CACHE enabled. Check
  this ownership boundary before attributing corruption to caches or disabling the MMU.
  Emulator success establishes that tested path, not real-hardware certification.
- **A plane-by-plane clear of a displayed bitmap shows intermediate pens.** `RectFill` and
  similar calls blit one plane after another, so a field can show the area half cleared,
  in a pen whose index is a bit subset of the original (pen 30 `%11110` shown as pen 24
  `%11000`). This happens even when the area was faded to the background colour first. To
  diagnose, dump the live copper list (`GfxBase->LOFlist`): if its colour moves are correct,
  the wrong colour comes from bitplane data, not the palette. A beam-timed blit of several
  full-width planes may not fit in the time the beam is away from the area. Instead, clear
  with the CPU one row of every plane at a time, skipping a row while the beam is on it or
  a few lines above it. Every displayed row is then entirely old or entirely new. Leave
  enough lead for a 68000 row under display DMA (2–3 lines for five 40-byte planes).
- **Interleaved bitmaps multiply blit height by the plane count**; split tall blits (a
  4-plane 292-row clear needs two).
- **The first/last-word masks apply to channel A only.** For a masked blit of a constant pen, put
  the opacity mask on A and the pen pattern on B; with opacity on B, unaligned edges stay
  unmasked. Cover the whole fetch span with the edge masks, including a zero mask for a spill
  word.
- **An interrupt-driven blitter queue**: the blit-done (`INTF_BLIT`) handler acknowledges,
  waits for the blitter, then starts the next queued blit. The CPU waits for the whole queue
  to drain, not only the current blit, before rewriting the queue (a 68060 crashed
  otherwise); it masks `INTF_BLIT` while it edits or drains the queue, enables it only while
  blits wait, and drains before handing the vector back to the OS for I/O
  ([OS takeover](#os-takeover-and-return)). Measure first: time each blit's busy span, the
  idle time with blits queued and the CPU's drain waits. Chaining from the interrupt instead
  of starting queued blits at the CPU's next poll cut idle-with-blits-queued from 9.6–29.3 ms
  to 0.1–0.3 ms per update in one port. Leave `BLTPRI` clear on that path so the CPU keeps
  rendering.
- **Overlap the CPU with the blitter only when the CPU runs from real Fast RAM.** Give the
  CPU part of a D-only fill queue (two planes) while the blitter runs the rest, or share a
  clear: the CPU from the front, the blitter taking 512-byte chunks from the back whenever
  idle, until they meet. One game's queue wait fell from 14.1% to 2.3% of the time. On a
  stock A1200 a WHDLoad ExpMem is Chip RAM, and the CPU's accesses during the blits slowed
  them (37–42 against 41–43 fps): there let the CPU work alone. FMODE 3 hardly speeds a
  D-only fill.
- **`BLTPRI` holds the CPU's Chip accesses, its own screen writes included.** It helps when
  the CPU only polls the blitter ([measuring an improvement](../playbooks/new-game-playbook.md#11-measuring-an-improvement)), and
  gives nothing on a 68020+ that writes Chip RAM during the blits.

## Paula audio

- **Four DMA channels; allocate them by explicit priority rules** and document where the port
  departs from the original. Channels 0 and 3 are left, 1 and 2 right.
- **Period = 3546895 / Hz (PAL)**, clamp 124..65535; for higher rates use half- or quarter-rate
  loops prepared at load, with hysteresis.
- Convert samples once at load into Chip RAM as signed 8-bit with the original's gain. Volume is
  linear 0..64: map relative levels, not RMS. Offset or unsigned data played as signed sits
  on a DC level (`+35 × volume` for data centred on 35) and pops at each start and end:
  convert it through a 256-byte table that centres it on 0, and mark converted headers so a
  cached sample is not converted twice.
- **Paula has no one-shot mode**: start the sample, and one VBI later point the reload registers
  at a two-byte silent loop; expire by VBI counters. The silent loop is a cleared word in
  **Chip** RAM: zero words in Fast RAM are not what DMA reads, and the loop pops.
- **A stopped channel holds its last byte as a DC level** at its volume until the next sound
  jumps from it (a pop). After switching a channel's DMA off, write 0 to `AUDxDAT`. A driver
  that stops on the audio interrupt raised as Paula takes the silent loop stops one too
  early: count one more interrupt so the channel reaches the loop. Before an
  `audio.device` `CMD_FLUSH` cuts a note mid-loop, ramp `AUDxVOL` to 0 over about 2 ms (32
  lines); `ADCMD_FINISH` with `ADIOF_SYNCCYCLE` does not help, since `audio.device` stops when
  Paula already plays the next loop's first word. A loop whose ends do not meet can be patched
  in a few bytes at each end, chosen by a least-squares linear predictor fitted to the sample.
- **Keep DMA control in blanking**: stop in one VBI, program and start in the next. DMA control
  during display coincided with one-refresh horizontal strips in static scenery (20–40 ms
  latency). If a restart must wait inline, wait at least two sample periods of the largest
  period since the stop (from the Hardware Reference Manual's audio state machine). A
  channel stopped during its high byte finishes that period, then plays the low byte for one
  more period using the period register's current value (already the new note's, if the
  driver wrote it), and goes idle only then. Time the wait by the beam (count `VHPOSR` line
  changes, one line is about 227 colour clocks on PAL), never by CPU loops.
- **Protect note setup from the audio interrupt, not just DMA timing.** A pending request
  can consume a partially prepared attack/loop state before the new sample starts. Mask that
  channel during preparation and restore it only after the state and DMA startup are ready.
  The shared handler must intersect `INTREQR` with `INTENAR`: another channel can interrupt
  while the protected channel still has a pending request.
- **Clear a channel's request when enabling its interrupt.** Paula sets a channel's `INTREQ`
  bit at every reload, interrupt enabled or not, so a channel that played with its interrupt
  masked has a request pending. A driver that enables the interrupt and counts interrupts from
  the start (one as the sample starts, one per pass, stopping at 0) takes that stale request as
  the start, and the real start ends the count: the sample is cut to a click. Write the
  channel's bit to `INTREQ` together with the `INTENA` write, before `DMACON` starts it.
- **Check actual sample starts as well as acknowledgements.** In one slave's 68030 capture, an
  interrupt race replaced 19 initial 2,250-word sample lengths with 550-word loop lengths;
  the A500 reference did not. Compare note commands, driver state and DMA fetches. Account
  for the startup fetch discarded by Agnus, and verify actual capture lengths: a requested
  600-field Barto capture returned only 100 fields in this backend. Use bounded chunks and
  do not assume register continuity across their boundaries.
- **Or leave all DMA on and silence with volume 0**: period and volume changes are then plain
  pokes and only a waveform change restarts. A mixer with no audio interrupts works this way:
  all four channels idle on an 8-byte silent Chip loop; a start writes the registers for
  Paula to latch, and the next VBlank points a one-shot's reload back at silence (loops keep
  theirs); a cut turns the channel's DMA off for one VBlank. The main loop passes the field's
  channel commands to the VBlank through a mailbox under `Disable()`. Steal a free channel on
  the side opposite the last start first.
- `AUDxLEN` counts words; pointer and length latch only at a loop wrap. Odd loops need an aligned
  copy; no header bytes inside a loop. Clear the pending audio interrupt before writing `AUDxDAT`
  for direct output.
- **The LED filter is on at boot** (~5 kHz low-pass); turn it off when the original had none.
  The A500 also has a fixed ~4.4 kHz RC output filter, separate from the LED filter, which an
  A1200 and an unfiltered emulator lack: preview sound both with and without it.
- **Re-host synthesised sound chips as chip state driving Paula loops**, not per-note rendered
  banks: square waves at computed periods; noise from a rendered LFSR or evolving buffers
  refreshed in slices. Envelopes clocked at 50 Hz quantise 100 Hz steps in pairs; a CIA
  timer fixes that.
- **Re-host OPL2 FM (AdLib) the same way.** The runtime keeps a shadow of the guest's
  388h/389h writes and key-on counts; once a field a re-hoster turns them into commands for
  Paula's voices:
  - each sounding operator pair becomes one period loop (at most 4 KB) rendered on demand
    into a Chip pool (64 KB in pages of 256 bytes), with the modulator quantised to 0.75 dB
    steps and a per-voice memo, so that a pitch change is a new period, not a new render;
    bound the renders per field;
  - render a feedback loop with its modulator at the chip's own rate (49,716 Hz), averaged down
    to the loop's samples, with the patch's own multipliers. Feedback 6–7 is close to chaotic,
    and its sound depends on the rate its feedback runs at: run once per loop sample (14–29
    kHz) it was several dB too bright, and fixed noise tables (one carrier ratio, a period that
    cannot follow the pitch past Paula's fastest) turned a pitched feedback-7 sweep into hiss.
    Cap the chip samples per render at the longest loop's, so a sub-audio loop costs no more
    than before. Do it only where the rate shows, a modulator loud enough for its feedback
    (feedback 4 within 6 dB of full level, 5 within 9 dB, 6 within 12, 7 always; in a loop under
    128 samples feedback 1-6 within 21 dB, 7 always). Quieter, the loop's own rate has the chip
    rate's harmonics within the chip rate's own spread over neighbouring rates (on four games'
    traces about 0.4 dB at most, mostly under 0.1; a short loop's on average within 0.1 dB from
    21 dB down, 3-9 dB apart within 15 dB). Those are most of a game's feedback renders, and a
    chip-rate step costs several plain ones: short loops with a quiet feedback-3 modulator were
    two thirds of one game's chip-rate renders, and loop rate for them cut its render work by a third;
  - render noise (feedback 6–7 with a loud modulator) as a loop of at least 100 ms of the note's
    periods, a chip sample a loop sample: one period repeated is a buzz at the note's pitch, and
    a loop of 25 ms was a metallic flutter on a cymbal that the chip plays as white noise (200 ms
    sounded the same as 100). Its modulator's level in 6 dB steps, so a patch costs a few long
    renders, not one per level;
  - keep a loop's length through vibrato and small pitch moves: a carrier with vibrato takes the
    loop that puts its period 3 clocks above Paula's fastest, a held note's falling pitch keeps
    its loop to 8 clocks past twice the fastest, and a chip-rate loop keeps its render while its
    rate moves an eighth either way. A vibrato across a boundary otherwise switches loops every
    few fields, heard as periodic clicks in a held bass note;
  - average the chip samples without a division per loop sample (the count from a carried
    remainder, the mean by a constant divisor): a 68030's 32-bit divide costs more than the
    chip samples it averages;
  - an additive channel's loop holds both operators at their levels relative to the louder;
  - choose the voices from all nine channels by level. Channels layering one note (within
    about 1.6% in frequency, exact or detuned by a few F-number units) are one note: it takes
    one voice at the layers' summed power, and the voice stays on the layer it plays while that
    layer is held. Voices toggling between layers change the note's timbre and cut it in
    mid-waveform; a voice per fixed group of channels displaces louder notes when a driver
    spreads its notes over the channels. Of layers keyed together, the one loudest once the
    attacks end leads: the fastest attack is often a dull doubling layer, and leading with it
    lost the lead's filter sweep;
  - rank beyond level, in units of the level's 6 dB: keep the melody (the highest-pitched keyed
    note within 24 dB of the loudest, noise aside) 6 dB ahead, but only to keep its voice or to
    start on time; hold a note that missed its start 6 dB back from taking a voice later; give a
    note keyed in the last four fields 6 dB to keep its voice, and the melody keyed in the last
    two fields as much to take one. By level alone a melody lost its voice to a louder bass note
    after note, notes cut by a drum came back fields later, and new notes started late and in
    pieces: heard as wrong notes, where a note that never sounds goes unnoticed in a dense
    arrangement. A driver writes its channels over several milliseconds, so a field read can
    split one update and leave a note keyed at another pitch: one melody note, read at its
    key-on at a transient high pitch, was quiet under key scaling and lost to the notes keyed
    with it, which then held their voices as fresh;
  - a noise hit (a drum or cymbal: FM, feedback 6-7, its modulator loud), the loudest if several,
    takes a voice before any other note for the three fields after its key-on, beside the
    melody's; the note it displaces may come back without the late penalty. By level a snare
    played on some beats and not others, which sounded like a fault; every hit briefly is the
    drum part, where none would be a quieter arrangement;
  - one instrument's sub-bass notes (its lower operator under 60 Hz) take one voice between
    them, the newest key-on's: sub-bass booms struck in a row took every voice from the music;
  - an octave doubling (one instrument keyed on two channels an octave or two apart in one
    field) takes one voice: the lower note's loop with the upper's period repeated into it, at
    their levels (the difference in 3 dB steps), the louder at half scale and the volume 6 dB up.
    Two voices for one doubled line took voices from the other parts, and one note alone played
    half the timbre. The pair holds while both sound with the ratio exact and neither is keyed
    alone. It costs a render whenever either note's level moves a step: on a song doubling
    most of its lines, about 40% more render work;
  - take the modulator's level for a field's loop at the field's middle, as the carrier's, an
    attack's too (as it stood at the field's start a slow attack was silent in its key-on's
    field, its note a field late and its first loop without its modulator);
  - play every command a fixed number of fields after the field that made it, a key-on's
    restart at the time of the tick it came in plus that delay, from the first interrupt at or
    after it, so starts, envelopes and key-offs keep one latency and notes their lengths.
    Against Nuked OPL (third-octave bands, 10 ms windows, the first 100 ms after each rise)
    starting at the key-on instead of the next field took the attacks' error from 6.2 to 4.7 dB
    on one song and from 8.7 to 6.8 dB on another. Within the field, quarter-field steps of the
    loop and volume, from a restart's attack start or the field's start, took it a further
    0.1-0.5 dB lower on four songs and 0.3 dB higher on a fifth, and by ear smoothed the attacks'
    timbre on both kinds, at about twice the loop renders: two to three times the field's audio
    work on a 68030, not worth it there, so they are an option and off by default;
  - play a key-on's field of an instant attack at the note's peak: its loudest stretch came
    between the key-on and the field, and a fast decay (a drum: 6 dB a field) has lost it by the
    field's middle, which played drum hits 6 dB too quiet;
  - rhythm mode (BDh bit 5; the drums keyed by BDh bits 0-4, counted at the write like a
    channel's key-on, since a driver clears and sets a bit within one tick): render each drum
    once, alone and at its peak, as a one-shot sample at the chip's rate / 3 (Nuked's rhythm
    operators: the hi-hat, snare and top cymbal phases from the hi-hat's and cymbal's phase bits
    and the noise LFSR, the bass drum channel 6's pair, each output twice a channel's), keyed by
    its patch without its level; the drums struck in one field play as those samples mixed at
    their levels, on one voice, with the level in Paula's volume. A drum's doubled output is
    louder than a voice's peak (a loud strike lost 6 dB at full volume): render the sample at
    four times its peak through a soft clip (127 tanh(x / 127)): the doubling, and as much again
    to make up in loudness for the peaks a voice can't play (by ear the nearest the chip of
    two, three and four times); sum drums struck together past a
    voice's peak (clipped, at full volume) rather than averaging them, keep the volume at the
    channel's level, and rank the drums for a voice at their doubled level. A Paula voice can't
    play the chip's drum peaks, so a loud drum stays some 3 dB under the chip's in power; the melodic
    voices' scale stays as it is. Drum patches rarely change
    while their levels change on almost every strike, and drums mostly strike together (bass
    drum and hi-hat), so one voice carries the kit and cannot spread over the melody's voices.
    Render the game's drum sounds at startup, from a table a build-time tool collects by
    replaying traces of its songs through the re-hoster (a single drum's render costs tens of
    milliseconds, a mix a few), in their own store outside the loop pool; render one the table
    lacks at its strike and keep it within half the pool; follow an early key-off with the volume; silence the voice before Paula would
    wrap (silent samples after the sound, the end counted in fields); and never bring back drums
    that lost their voice in mid-sample;
  - the oracle is Nuked OPL on the host, rendering the same register log: level within 3 dB
    and pitch within 10 cents. Measure pitch on an oracle chip that is stationary but plays
    the same frequency: vibrato bits cleared and the operators' decay held (60h-75h low
    nibble 0). A modulator that decays while keyed on (sustain level 15, a common bass patch)
    moves the timbre inside the window, and the autocorrelation peak then reads 7-15 cents
    flat, or finds no period at all, at the right loop period. Low notes from a x0.5 modulator
    with an odd base F-number are only quasi-periodic, because the phase steps (f>>1, f) are
    not exactly 1:2.

  Music re-hosts live; effects are prerendered at start-up from the driver's own writes
  (playbook §9). One gunshot re-hosted live rendered 192 KB of loops in its 0.88 s, about
  19 M cycles, some 40% of a 50 MHz 68030. Real-time software OPL synthesis, mixed per
  sample, was estimated at 15–35% of the CPU and rejected. The shared re-hoster and Paula
  backend are `share/dos-runtime/audio` (`fm_paula.c`, `paula_out.c`; `PORT.md`).
- Keep the refresh in the VBI and bounded in time, with no per-sample interrupt mixer.
  When the original drives more voices than it has channels, port its priority mixer and map
  its channels to Paula's, rather than mixing voices together (for example, 16 voice slots
  onto four POKEY channels).

## Input

- **Keyboard**: a CIA-A serial-port ICR handler via `AddICRVector`; if it returns the owner,
  remove theirs, add yours, restore on exit. Code = `ROR(~SDR, 1)`; the handshake holds SPMODE
  output ~85 µs. Clear modifier state at takeover: releases while the OS owned the keyboard never
  arrive.
- **Keep a level map and an edge latch.** A level poll misses taps shorter than its period (for
  example ~37 ms); latch the down edge, consume it when the original reads it, expire after a few fields.
  Never feed held keys only through an event queue. **Deliver a press until the original actually
  reads it**: a generated input clock edge is not acknowledgement (taps get lost that way).
- One raw-key → original-code table; count unmapped codes. Emulate typematic repeat if the
  original relies on it (for example 500 ms delay, 10.9/s).
- **Joystick**: `JOYxDAT` is crosswise quadrature (forward = b8^b9, left = b9, back = b0^b1,
  right = b1); fire is CIA-A PRA bit 7 (port 1) / bit 6 (port 0); button 2 is `POTINP` bit 14.
  Sample once per VBI. CD32 pads are a bit-banged read with interrupts off, detected over several
  spaced samples at boot.
- **An empty joystick port reads pressed on real hardware.** With nothing in port 2, its fire
  and button-2 lines (and directions) are undriven: a real A1200 read them as held (every timed
  wait of an original ended at once, clicks and keys were lost; a joystick plugged in cured it),
  while FS-UAE reads them released. Read a port only for a controller the player asked for, never
  merge its buttons into the mouse's by default.
- **Mouse**: left = CIA-A PRA bit 6; right/middle = `POTINP` bits 10/8 after `POTGO = 0`, or they
  read held on real hardware (FS-UAE does not model this). `JOY0DAT` counters are 8-bit and wrap:
  take the delta every field (in a VERTB server, summed into 16-bit totals when the game reads
  less often) and confirm the sign with a real mouse. Clamp a delta passed in a byte to
  −127..127: a game that negates −128 gets −128 back (fast moves left went right).
- **Proportional joystick**: start `POTGO` once per field and read `POT1DAT` in the next. On
  a real stick X came from the high byte (pin 9) and Y from the low byte (pin 5), the
  reverse of the Hardware Reference Manual's names (user report). The jitter the manual
  warns of is the stick's own pots; a PC original that reads raw values needs no averaging.
  An original's gameport (201h) timing loop wants a count range: answer from the POT value
  plus an offset, checked against the original's own calibration screen.
- A keyboard sampled once per vertical blank without an interrupt also works: disable the
  serial-port interrupt with `AbleICR`, poll it with `SetICR(0)`, then do the handshake.
- WHDLoad OS switches can clear held-key state; see
  [WHDLoad MMU](../playbooks/whdload-mmu.md#compatibility-structures-must-have-real-backing-storage).

## Files, WHDLoad and the OS lifecycle

- **Load before takeover**; touch the disk only at explicit boundaries inside an I/O window
  ([OS takeover](#os-takeover-and-return)).
- **Whole-file reads in one `Read`; saves rewrite the file in place in one write**, skipped when
  unchanged (CRC); no temp file, backup or rename. Each WHDLoad OS switch is a visible pause plus
  write delay. Pre-create files that saves will overwrite: creating files under
  WHDLoad's write cache hung in low memory.
- **Use only the DOS packets WHDLoad's kickfs serves** (`Src/sources/whdload/kickfs.s`, the
  `.action` table). It has no `ACTION_RENAME_OBJECT`, `ACTION_CHANGE_MODE` (`ChangeMode`),
  `ACTION_SET_FILE_SIZE` (`SetFileSize`) or `ACTION_PARENT_FH` (`NameFromFH`, `ParentOfFH`).
  Without `DEBUG` its lookup does not stop at the table's end: an unknown packet jumps into
  code, a privilege violation or an Access Fault in the drive's task (`DH0`), the type in D4 of
  the dump (seen for rename, `ChangeMode`, `SetFileSize` and `NameFromFH`).
  `SET_DATE`, `SET_PROTECT` and `SET_COMMENT` succeed without effect. Instead: overwrite with
  `MODE_NEWFILE`, never rename; for a shared handle to a new or emptied file, `MODE_NEWFILE`,
  `Close`, `MODE_OLDFILE`; keep the opened path rather than asking the handle. Test every file
  write path under WHDLoad, not only native.
- **Handle Workbench startup yourself**: without `pr_CLI`, `WaitPort`/`GetMsg` the WBStartup
  before opening dos.library and reply last, under `Forbid`; the freestanding startup does
  neither. Last means after the finalizers (`fini_array`) too: once Workbench has the
  message back it may unload the code (RKM Libraries ch. 14). Data via `PROGDIR:`, identical
  under Shell, Workbench and the slave.
- **Parse Shell arguments with `ReadArgs`**, not by scanning `GetArgStr`: keywords are
  case-insensitive, `?` prompts with the template, a bad line fails with `PrintFault(IoErr())`
  and result 20. From Workbench read the icon's tool types with the same keywords. `ReadArgs`
  reads the line from `Input()`'s buffer: a WHDLoad slave must start the program with
  `RunCommand` (`SetArgStr` never reaches that buffer), and a supplied `RDA_Source` loses the
  `?` prompt on Kickstart 3.1.
- **List a directory in one `Examine`/`ExNext` pass; never rescan it per entry index.** An
  emulated DOS find-next that relocks and walks to entry N each call is quadratic: a 230-file
  drawer took 17 s with the drive light on. Snapshot the names once, match the pattern on names,
  then `Lock`+`Examine` only the matching files (838 to 5 fields in one measurement).
- The shared `_start` ignores `main`'s return value; supply a start that preserves it.
- **Flush caches after writing code at runtime** (`CacheClearU()` natively, `resload_FlushCache`
  under WHDLoad): see [hardware debugging](../playbooks/new-game-playbook-hardware.md#flush-after-the-final-executable-write).
- **WHDLoad's quit key cannot run deferred saves**, and must not be a game key (move it off
  F10 if the game uses F10).
- Crash dumps, installer updates and release archives: [native port validation](../native-port-validation.md).

## The shared framework

Ports vendor a C++ hardware framework; the canonical copy is `share/framework`
([framework](../../share/framework/README.md)). Vendored copies drift: check which copy a fix
came from before porting it, and compare a port's copy against the canonical one.

The framework's `setPlayfield` writes FMODE 3 on AGA with an unmeasured fetch window. A port
with its own display owner overrides it, with FMODE 0 or its own measured window.

- `--gc-sections` hides dormant link traps until the first caller; partial-link the framework
  (`ld -r`) to see them: a bridge with no asm body, a helper pulling `__mulsi3`, or methods
  declared (`getVBR`, `isLongFrame`, `isBlitterBusy`, `blitterWait`) without definitions in
  some copies.
- Non-interleaved asm arms of `Bitmap` were silent no-ops in older copies: treat interleaved
  as an invariant. Check that the factories free earlier allocations when a later one fails,
  and that `Bitmap` allocates the word-padded stride it draws at, not `width/8`.
- A statically allocated blitter queue leaks 49,158 bytes per launch unless released at
  shutdown.
- **Include every system header first and `AmigaHardware.h` last**: its bare register macros
  collide with `struct Custom` members.
- Record every local framework change in the project's `framework/` notes so it can be re-synced.

## Compiler traps in hardware code

- **`volatile` on every custom-chip pointer and interrupt-written flag**: `-O2` turned a
  blitter-queue wait into `bra.s .` and duplicated a `BLTSIZE` store.
  CIA registers too: through a non-volatile `ciaapraPointer` (older vendored framework copies)
  the 68020 build reads and tests `$BFE001` with `bfextu`, an access wider than the one CIA
  byte; volatile gives byte `move.b`s. Check a port's copy against `share/framework`.
- Normalise asm `Scc` results (`$FF`) with `!= 0` before using them as `bool`: `!b` gave `$FE`.
- No function-local statics: they need `__cxa_guard_*`, which the freestanding runtime lacks.
  Build with `-fcheck-new` so a failed `new` returns null.
- A cross-object `bsr` is `R_68K_PC16`, which `elf2hunk` cannot represent; use `jsr`.
- No undefined weak symbols: `elf2hunk` refuses them ("SHN_UNDEF symbol ..., type 1
  unsupported"). For an optional hook, give the image without it an empty definition.
- Every global a debugger reads must be kept from `--gc-sections` (a `PROBE_SYMS` list), or its
  symbol resolves into instruction bytes.
- 4-byte alignment of globals (`aligned(4)`), the mul/div audit and the other link audits: [port toolchain](port-toolchain.md)
  and [68k optimisation](m68k-optimisation.md#2-68000-versus-68020).
