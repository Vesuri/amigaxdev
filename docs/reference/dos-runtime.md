# The runtime under translated DOS code

What the hand-written runtime of a translated DOS program models, and the contracts that
held. The translator's method and guardrails are in the playbook's
["x86 translated or recovered"](../playbooks/new-port-playbook.md#x86-translated-or-recovered);
the original running as the reference in [the DOS reference](dos-reference.md); instruction
semantics, MZ executables and the oracles' quirks in [x86 real mode](x86-real-mode.md).

## Services

- **Answer every service as the reference emulator does**: EMS allocation order and page
  counts, MCBs and the PSP, INT 33h, the BIOS keyboard buffer. Guest RAM then compares with
  the reference directly. The reference's `svc`/`svc_ret` records are the oracle
  ([the patch set](dos-reference.md#the-patch-set)).
- Load the user's original executable into guest RAM at run time, so the shipped program
  holds only translated code.
- INT 33h takes the reference's mickey ratios, not a real mouse's
  ([input](dos-reference.md#input)).
- What the guest can see of DOSBox-X's DOS and BIOS, each measured in a port:
  - INT 21h saves the caller's registers below SP and the PSP's SS:SP, and returns
    through a frame at SP−6 holding the final flags;
  - a close returns the SFT reference count before it in AL;
  - a print (AH=09h) leaves the console's BIOS frame (IP DA62h, CS F000h, the caller's
    FLAGS at SP−12) on the caller's stack;
  - the exit to DOS sets mode 3 (with the BIOS data area and INT 43h of that mode) before
    AH=4Ch; a host harness takes the exit from the snapshot's own bytes and passes only
    on the 4Ch with the console's last string equal to the reference's.
- Files the guest writes (saves, rosters) are compared with the reference run's copies at
  each milestone, beside RAM.
- The EMS driver can be opened as the device `EMMXXXX0` with INT 21h open and IOCTL calls
  before INT 67h; answer them as the reference does.
- Before the game installs its own keyboard vector, IRQ1 reaches the BIOS's INT 09h:
  model it with DOSBox-X's sequence into the BIOS data area's flags and buffer.

## Calls and returns

- Guest calls become `jsr`/`rts` over a byte-exact guest stack, with the popped CS:IP checked
  at every return site. A mismatch (an overlay manager rewrote the frame, code popped its own
  return) re-dispatches far or stops by name. Where guest code does that:
  [x86 real mode](x86-real-mode.md#calls-returns-and-compiler-idioms).

## Memory: EMS and XMS

- **EMS mapping must cost what it costs on a PC**: a page-table change, not a copy. Copying
  two 16 KB pages byte by byte per map can take a quarter of a scene's cycles. Design the EMS
  model for speed before the first profile: map pages lazily, run guarded ES accesses on the
  store page itself, and copy in only at DS/SS loads of the frame (one port cut its copies to
  one milestone from 82 MB to 5.7 MB). A page mapped at two frame pages is one memory. At
  least use long-word copies with an exact identical-remap skip.
- **Measure the game's mapping pattern before adopting a donor's EMS layout**: a layout
  built for consecutive frame pages did not fit a game that remaps non-consecutive ones.
  A title screen can call AX=5000h (map multiple) hundreds of thousands of times a minute.
- **XMS**: a game (or its own DOS extender) can probe XMS without using it, so count the
  calls before modelling it. One that does use it: INT 2Fh AX=4300h/4310h, A20 on,
  allocate the largest block (3,008 KB on a 4 MB machine), lock it for its linear address,
  and at exit unlock (0Dh), free (0Ah) and locally disable A20 (06h). Return what
  DOSBox-X's `xms.cpp` returns; the machine's memory size decides whether the game runs
  at all (one exited on 3 MB). Guest RAM is then 1 MiB, the HMA and the block, flat.

## Overlays and loaded modules

- **Model the overlay manager from its code**, then replay the model over every trace (call
  order, residency, exactly predicted reads, caller resident on return) with sabotage rules
  that must fail it. Kinds met so far:
  - a linker's thunk manager: make the overlay resident, then `jmp far`; parents reload with
    their children;
  - Borland VROOMM: INT 3Fh stubs patched to far jumps while resident, returns trapped by
    rewriting saved frames along the BP chain, eviction on probation, buffer compaction by
    `rep movsw`, the run-time segment kept in the stub's own word;
  - a game's own manager.
- **The manager is guest code: translate it**, so it loads the bytes into guest RAM as on the
  PC; the runtime only answers its DOS reads. Translate each overlay once as its own module.
  Take an overlay's run-time segment from the manager's own residency record, key dispatch
  rows by CS:IP and module with a residency bit, and lower stub entries as two-form cells
  (trapping and resident).
- **Runtime-loaded drivers** (sound, graphics) are often called through far pointers the game
  copies into its data from an entry table of near offsets, and receive callbacks the same
  way. Map them by their ports and callers, never by file name or strings: a plan that named
  two drawing drivers sound drivers was wrong. A driver loaded at the same paragraph in every
  trace can be translated at a static segment with a residency check.
- **AIL-style `.ADV` drivers** (layout INFERRED from the name, confirmed by traced calls in
  one port): word 0 of the file is the offset of a function table of (function, offset)
  word pairs ending at FFFFh; the game loads the file whole, finds the offset in its own
  dispatcher and enters with `push dx; push ax; retf`. The drivers made no callbacks; their
  interrupt-time entries were called from the game's own IRQ0 handler, so they share its
  footprint proof. They can contain cells executed in two forms (a hidden `iret`).
- Modules loaded with INT 21h AX=4B03 are read by the emulator, not through a guest DOS read:
  the reference maps them at the call ([module mapping](dos-reference.md#the-patch-set)).

## Interrupt delivery

The default is that the guest's timer handler runs asynchronously from the Amiga timer
interrupt, justified by a footprint proof (the playbook's
[rule for translators](../playbooks/new-port-playbook.md#rules-for-any-generator-or-translator-transpiled-6502-translated-x86)).
The alternative, an owner decision, takes interrupts only at the harness's frozen poll
points in every build, as the reference was recorded; the Amiga timer then only posts the
request, and asynchronous delivery is priced later. For DOS:

- Drive the Amiga timer from the PIT divisor the guest programs (a CIA-B timer latch scaled
  to the E-clock), not from the beam.
- A handler that reaches STI before its EOI needs an "in service" guard: a tick posted
  meanwhile re-enters it.
- Every handler needs the footprint proof: two INT 08h chains, an INT 15h AH=4Fh keyboard
  intercept called from the BIOS INT 09h model, a Sound Blaster IRQ timed by block length
  over rate.
- The test harness's sync set keeps loop heads; fix it before recording long references
  ([determinism](dos-reference.md#determinism)). A handler or path that only a late
  milestone reaches (a real-mode IRQ1 handler, code in a rarely flown mode) changes the
  set and re-records every reference: run the map over a wide route set before freezing.
- **With IF clear a poll point asks nothing**: it returns before reading the clock, and
  STI, POPF and IRET raise the pending flag when they set IF, as the PIC raises a held
  request then. Asking at every poll point of a CLI stretch cost a CIA read each, and a
  delay loop run from the IRQ0 handler with IF clear then outlasted the PIT period: held
  periods grew without end and the image froze.
- **A poll point keeps only its own live flags**: an interrupt there pushes stale dead
  flags, which the handler's `iret` restores dead. Prove that no handler reads its frame
  (they only push, pop and `iret`, or write every status flag before PUSHF), and let the
  snapshot comparison excuse exactly the recorded FLAGS images. Flag spills at compares
  fell by three quarters in one port.
- Timer periods that end while one is held are counted, one delivery each.
- A guarded self-modified region whose reference took IRQ0 inside it polls before its
  guard.
- **A tracer ends an interrupt where its frame is popped, not at the next label.** A
  handler that leaves by a far jump to the vector it replaced (chaining INT 08h every few
  ticks) comes back through the chain's IRET inside the interrupted translated block,
  before its next label. A tracer that ends the interrupt at that label credits the
  interrupted code's accesses to the handler. End it at the pop of the 6-byte frame.
- The PIC model keeps IRR, ISR, the mask, fixed priority and both EOI forms: one game's
  IRQ0 handler sent a specific EOI (60h), its IRQ 7 handler a non-specific one.

## Devices and the display

- **Read the display's geometry from the CRTC**, not the mode number: a game ran 320×240
  in 256 colours, unchained, from mode 12h timing with CRTC 09h = 41h (scan doubling)
  and an 82-byte stride, and its Amiga display showed 200 rows until that was read.
- **The VGA model** (unchained): keep the planes interleaved as DOSBox-X's VRAM (plane p
  of offset a at byte 4a + p), so a row converts as longs in pixel order and host
  lockstep compares the planes with the snapshot's `vram.bin` directly. Apply write mode 0
  to the four plane bytes of an offset as one long, with the register-derived longs set
  where the registers are written. Mark changed 8-offset groups on every plane write and
  present only those (32-pixel rectangles). Store a single-plane `movsb`/`stosb` inline in
  generated code when the write logic is a plain store; everything else goes through the
  model. On one game the last two steps took a cycle-exact 68030 from 49 to 77–80 3D
frames per 520 fields.
  DOSBox-X's default S3 card decodes the sequencer index as `& 3Fh` and locks its
  extension registers unless sequencer 08h = 06h: model that, since games write them.
- A game that renders to system memory and copies the frame to VGA hands c2p a frame:
  replace the copy, not the drawing.
- **Present at the return of the game's own per-frame call** (its copy, flip or graphics
  driver call, listed in an annotation), and stand any timer-driven presents down for a
  while after one. Do not hold the game's polls to one per field: a frame cap on its mouse
  polls cost a fifth of the frame rate (38–39 against 49 frames per 520 fields).
- **The gameport**: a game counting its reads of 201h with IF clear sees a position as a
  count of reads, so the model answers by counting reads (one port: 17 + (p + 1000) × 942
  / 2000 at position p in thousandths, the reference's counts at any Amiga speed), FFh
  with no joystick connected. Take 201h from the reference in sync builds, like 60h.
  A game may count with IF set and keep a sample only if its timer tick did not change
  during the read (else the previous position stays): which reads an IRQ0 lands in then
  depends on host timing. Under poll-point delivery that is fixed by where the poll points
  are; under asynchronous delivery, validation replays the reference's outcome per read
  (the read index within the run at which IRQ0 arrived, from the joystick runs and the
  interrupt events) by delivering the tick at that read, and a free run accepts whatever
  samples it drops, as real hardware does.
- **A Sound Blaster** DSP, DMA and IRQ 7 model answers each port with the time-dependent
  bits named (DSP busy and ready, PIT channel 2's count, port 61h's refresh bit) and checks
  the rest in sync builds; each reference IRQ 7 needs a block playing in the model.

## Guest state that legitimately differs

Uninitialised stack reaches guest state (an `intdos` register block, a local stored on one
branch only), and the port's dead stack holds other bytes than the reference's when its
interrupt handler runs on a private stack. Compare such bytes only under an owner-approved
mask with its own controls, never by loosening the comparison.
