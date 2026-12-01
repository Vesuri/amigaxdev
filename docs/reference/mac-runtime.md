# The runtime under native Macintosh code

What a port that runs the original 68k instructions natively must provide in the Mac's
place, as the Macintosh ports measured it on System 6.0.8 and 7.5.5. The playbook's
[native-68k rules](../playbooks/new-port-playbook.md#original-68k-instructions-run-natively-mac-68k-boards)
come first. The reference these contracts are measured on is in
[the Macintosh reference](mac-reference.md); the canonical helper code is in
[the shared Mac runtime](../../share/mac-runtime/README.md). Every contract below holds for
the game it was measured on: measure it again on yours before relying on it.

## Loading the application

- **`CODE 0` is the jump table, not code.** Its header gives the bytes above A5, the bytes
  below A5 and the table's offset (A5+32). Each unloaded entry is `offset`,
  `MOVE.W #segment,-(SP)`, `_LoadSeg`. Validate every entry before using the table.
- **Near and far model.** Under 32 KB of globals below A5 is the near model: every global is
  in `d16(A5)` reach. A THINK C far model had 75,616 bytes below A5. Its code reached far
  globals through `CREL` relocations: 16-bit offsets into the CODE resource, header
  included, each naming a longword. An even offset adds A5; an odd one adds the `STRS`
  resource's base to the longword at offset & ~1. Some relocated longwords are 68020 `bd.l`
  displacements, not only `abs.l` operands.
- **Let the original `CODE 1` run.** It builds the A5 world itself (`DATA` words, `ZERO`
  runs, `DREL` relocations), installs its own `_LoadSeg`, `_UnloadSeg` and `_ExitToShell`
  patches through Get/SetTrapAddress, and flushes caches through `_vCacheFlush` when it
  exists. The loader then resolves only `CODE 1`. A native `_LoadSeg` service loads each
  segment the original asks for, and the game-installed patches run because
  Get/SetTrapAddress honour them. Compare the whole below-A5 world with the reference's
  bytes, without masks.
- **Resource payloads sit at odd offsets in the fork.** Copy each CODE resource into
  aligned RAM, as the Resource Manager would; patches go in those copies, never in the file
  image.
- **Check the code before takeover**: each CODE resource's size and hash, and the original
  bytes at every patch site. A changed instruction is a loud stop.
- **Census the CPU first** (`python3 -m amigaxdev.mac.m68k_sweep`). One game had 319
  68020-only instructions on reachable paths (`EXTB.L`, `MULU.L`, scaled and memory-indirect
  addressing, bitfields), so a 68000 target was never possible. Build such a port with
  `-m68020 -msoft-float` and a link audit that rejects floating-point helpers.

## Low memory

- **Rewrite absolute low-memory operands to A5-relative shadows of the same length**:
  `abs.w` becomes `d16(A5)`, so no instruction moves. One port had 29 addresses and 58
  operands, another 56 sites, a third 87 `Ticks` sites. Check the original bytes at each
  site and assert the exact count: an unexpected site is a loud stop.
- **Put the shadow above the A5 world**, past the jump table and application parameters
  (for example A5+3,776 or A5+$2000). There `d16(A5)` reaches it even when a far model puts
  more than 32 KB of globals below A5.
- **Initialise each shadow to the reference's value.** A zero `MBarHeight` shadow moved a
  window by 10 pixels where the reference read 20, although the port draws no menu bar.

## Traps and hooks

- **Line-A through the VBR.** Under WHDLoad, `WHDLF_EmulLineA` forwards the exception to
  the guest's vector at `$28`: install and restore the handler there, never in WHDLoad's
  own VBR table, which its MMU protects.
- **Run the game in user mode on a private stack** (64 KB in one port) and the services on
  their own stacks. A large service frame overflowed one port's 32 KB service stack (a
  49 KB serializer frame): give large work buffers heap storage.
- **Condition codes.** OS traps return with CCR set from D0.W, as the Mac's dispatcher
  does; Toolbox traps keep their specified condition codes. Preserve every live register
  and flag at hooks. A diagnostic wrapper that pushed its continuation with `MOVE.L` after
  restoring CCR clobbered N, Z, V and C; reserve the slot with a flag-neutral `LEA`
  before the restore. FS-UAE's gdb stub reported a stale `$sr`: take flag evidence from
  the CPU-saved frame, not from the debugger's register.
- **Private hook words** (`$AFEF`–`$AFFF` in one port) can replace checked original
  instructions at hot sites. Give the hottest a fast path in assembly ahead of the general
  register save. Keep a full trap table behind Get/SetTrapAddress, so the game's own patches
  run.
- **Make dispatch cheap early.** Before optimisation, trivial traps (`SystemTask`,
  `HLock`, `HGetState`, `StripAddress`, `SwapMMUMode`) cost 77–101 µs each on a 68030 and
  340–500 µs on a 68020. Trap entry and dispatch were 30.6 ms of a 68030 frame. Warm native
  entries (the shared `QuickOSWarm`) and direct Pascal entries returned by
  `GetTrapAddress` for hot rectangle calls brought them to 13.5–22.5 µs, inside a budget of
  25 µs per trap. An opcode-indexed native entry table saved the full register image once
  and served both assembly and C entries.
- **Split the dispatcher by Toolbox manager from the start.** Single loader files grew to
  8,700 and 12,000 lines.
- **A trap seen only on an error path points at a port failure.** A four-slot GWorld table
  reported `memFullErr` for the fifth world and sent the game into its error dialog, whose
  traps then looked like the next work. A full port table is a loud stop, never a Mac error.

## Identity

`Gestalt` and `SysEnvirons` answer exactly as the reference machine does
([the machine](mac-reference.md#the-machine)): the game chooses its paths from them.
`StripAddress` keeps native pointers whole
([native high pointers](../native-port-validation.md#macintosh-logical-addresses-and-native-high-pointers)).

## Memory Manager

- **Size the application zone from the `SIZE` resource** (3 MiB in two ports), with a
  separate system zone. Place `NewPtr` and `MoreMasters` blocks low and move with `MoveHHi`
  as System 7.5.5 does: the shared heap helpers carry those contracts.
- **Keep the display memory outside the application zone**, as on the Mac. A port that put
  its 307 KB screen buffer in the zone left too large a block too few: `HandToHand` failed
  on a 374 KB copy with 428 KB free.
- **Return the measured error, not a stop**, where the original continues. `MoveHHi` on a
  locked handle returns `memLockedErr` (−117) in D0 and MemError, sets N and leaves the
  handle unchanged; the game then calls `HLock`. Errors that depend on the heap's layout
  (`HPurge` or `HUnlock` on a disposed handle: −111, sometimes −113) are supported only at
  the measured call sites. An unknown handle stays a loud stop.
- **Time Manager and VBL callbacks preserve MemError**; they must not leave the heap's last
  result in it.
- **Flush caches once after a heap move** that may carry code
  ([cache publication](../native-port-validation.md#cache-publication-at-dynamically-installed-entries)).
- **Fast RAM.** Two ports needed 8 MB: both failed at startup with 4 MB. Peaks measured in
  one: an application zone of 2.37 MB, 0.59 MB of port Chip allocations and 3.60 MB of port
  Fast allocations.

## Resources and files

- **Keep the resource map, load bodies lazily** and read ahead in 64 KiB blocks per
  non-resident fork, instead of loading every resource up front. One port's measured
  open-file chain held 1,123 resources. A CD-sized game cannot preload.
- **Write a fork by replacing the whole file** (`MODE_NEWFILE`), never by renaming: renames
  reset the Kickstart under WHDLoad's kickfs. The shared `ResourceWriter` holds that contract.
- **Publish an owned FCB table** through the `FCBSPtr` shadow, with `FSFCBLen` 94, when the
  original reads FCB fields directly (one stdio close routine read `fcbVPtr`).
- **Async File Manager calls complete synchronously** on local HFS: the completion routine
  runs exactly once before the trap returns, with A0 at the parameter block and D0.W the
  final `ioResult`. The routine's returned D0 survives as the trap's D0, and NZVC follow its
  low word. Synchronous calls clear `ioCompletion` and never call it. Closing the
  application's working directory succeeds at once with no callback.
- File access goes through a bounded system window, restoring the OS vectors and the VERTB
  server chain; under WHDLoad through resload. Saves are durable at close.

## Events and input

- **KeyMap is low-bit-first within each byte**: key code k is bit (k & 7) of byte (k >> 3).
  Escape (`$35`) is byte 6, bit `$20`. A reversed bit order made the game read keypad 8 as
  the next key, and Escape never arrived.
- **Physical key state is separate from the queue.** The CIA interrupt records key edges and
  the VBI turns them into KeyMap state and events. `FlushEvents` discards queued edges but
  never releases a held key.
- **On a fast CPU a held key can outlive a mode change**: a game returned from its Escape
  menu to gameplay with Escape still held, and the menu reopened. Wait for the release at
  the verified handback, without rewriting game state.
- **A full event queue drops its oldest event** on the Mac (Inside Macintosh). A hard stop
  there, or on Amiga keys with no Mac position, is a port choice to put to the owner.

## Time and callbacks

- **60 Hz ticks on 50 Hz PAL**: interpolate within the field from the beam (`VideoTicks`).
  A field-only 6/5 accumulator skips a tick in each six-tick group and turns a five-tick
  wait into six. Keep every elapsed VBL pass as its own pass (`VBLPasses`).
- **Callbacks run at safe user-mode boundaries**, never from an Amiga interrupt: a trap
  return is one. An active-callback flag stops a nested trap scheduling another callback.
- **Re-priming an active Time Manager task keeps its original deadline** (System 7.5.5): the
  second `PrimeTime` does not reschedule it.
- **Pace complete frames, not drawing calls.** Some originals are timing-fragile on fast
  CPUs. Compare by game state at different CPU speeds, never by frame number.

## QuickDraw and the display

- Implement only the forms the original uses, each measured: depth, `rowBytes`, CopyBits
  modes, region forms. Anything else is a loud stop.
- System 6's 32-Bit QuickDraw 1.2 has no `GetGWorldPixMap` (it returned handle 7).
  `$AB1D` QDExtensions dispatches the GWorld calls (`NewGWorld`, `LockPixels`,
  `NoPurgePixels`, …) by a selector in D0.
- CopyBits keeps pixel indices when source and destination colour tables have equal
  `ctSeed`s. Activating a palette whose colours the device already holds leaves its seed.
  A pixel value is an index, not a colour.
- **Present from the GWorld directly**: c2p from the original's offscreen buffer, over
  dirty rectangles aligned to 16 or 32 pixels. No shadow framebuffer and no compare
  pass: dropping the compare raised one port from 7.12 to 7.59 frames/s.
- Kalms' 8-plane c2p serves 256-colour games (the shared [Kalms adapter](../../share/kalms-c2p/README.md)).
  Its 4-plane routine takes one byte per pixel and pairs pixel i with i+4 in its first
  merge: fed packed nibbles, it produces a plausible but wrong picture.
- The card's colour transfer is part of the picture: embed the measured 256-entry table in
  the executable rather than loading it at run time ([captures](mac-reference.md#captures)).

## Sound

- **Games often bring their own music driver** rather than the Sound Manager: Halestorm
  SoundMusicSys (an encrypted, packed `MDRV`) in two ports, the Bogas driver in a third.
  The Halestorm loader asks for a `Jnth` resource of the driver's ID first, and takes the
  `MDRV` decrypt-and-decompress path only when it is missing. A port-owned `Jnth` resource
  therefore enters a native driver without changing game code, and the original driver
  never runs.
- The drivers' five or six logical voices meet Paula's four. Both Halestorm ports chose, by
  owner decision, to map voices with no software mixing.
- Run the native sequencer from a CIA interrupt on its own stack (8 KB in one port; a worst
  case of 6.3 ms per interrupt), independent of trap safe points.

## Other managers

- **SANE**: one game used five FP68K selectors at ten sites. They were implemented with
  integer arithmetic for FPState 0 (extended precision, round to nearest-even). Any other
  selector, state or operand class is a loud stop. These are software traps, not FPU
  instructions, so the `-msoft-float` build and its link audit stand.
- **Apple Events**: the Finder gives an application one `oapp` launch event. Queue it when
  the game registers its handler and deliver it once, through the high-level-event mask,
  at a safe point.

## Pricing the target

Measured on native-68k Mac ports; DERIVED for any other game until its own profile
confirms them ([price the target](../playbooks/new-port-playbook.md#price-the-target)).

| Quantity | Measured |
|---|---|
| Amiga frame against the Mac frame, both 68030 at 15.6672 MHz with 8 MB (MAME Mac IIx, FS-UAE fixed-clock 68030) | 1.13–2.12× across 19 moving scenes |
| One 68030 fight frame, 213.7 ms | original instructions 128.6, trap entry and dispatch 16.6 (14.4 after work), CopyBits 13.7, c2p 13.0 ms |
| Port work against the original's own instructions | 4–5× (one port, its landing scene) |
| A 4-bit game on an A1200 68020 and on a 68030 + 68882 preset | 223 ms (4.5 frames/s) and 70 ms (14.3 frames/s) a frame |
| c2p share | 39% of the A1200 profile in one port (4 planes); 40.6% of a page-turn step in another (8 planes), half of it Chip-bus waits, at about 10.3 cycles per CPU Chip access |
| Per call through direct entries, including Line-A entry and return (68030) | `PenMode` and `MoveTo` about 37 µs each; `RGBForeColor` about 86 µs with its callbacks |

- **Price before building.** One port scaffolded for a 68020 and optimised for weeks. The
  original's own work already took 99.8 ms of an 83.3 ms frame budget there, so no port
  optimisation could meet it; the 68020 target was closed at about 249 ms a frame. Profile
  an early scene on the reference and the empty runtime first.
- Profile a 68030 with no MMU model (`--uae_mmu_model=0`): the cycle profiler refuses an MMU
  model. The ordinary emulator with the same no-MMU model reproduced the profiled run, while
  the unmodified preset ran the scene faster, so such profiles are conservative. FS-UAE's
  deterministic mode failed GLib assertions; establish reproducibility by repeat runs.
