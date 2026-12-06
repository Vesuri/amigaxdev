# WHDLoad MMU compatibility and crash diagnosis

Use this alongside the [profiling playbook](new-game-playbook.md) and the
[hardware crash guide](new-game-playbook-hardware.md). MMU-disabled timing measurements do not
establish compatibility with an MMU-enabled accelerator.

## Keep timing and compatibility checks separate

Retain the fixed-clock setup used for performance comparisons. Add a separate functional
run with a full 68040 or 68060, its MMU enabled, and JIT disabled. For the tested FS-UAE
68040 setup, the relevant options are `--cpu=68040 --uae_cpu_model=68040
--uae_mmu_model=68040 --uae_cpu_24bit_addressing=false --jit_compiler=0`.
Do not use a `-NOMMU` CPU or WHDLoad's `NoMMU` option for this check.

Verify the effective configuration and WHDLoad's saved registers, not just the launch
arguments. In the tested 68040 translation setup, `.whdl_register` must show `TC=8000`;
a run without enabled translation does not test WHDLoad's MMU protection. Do not apply
that exact register value as a 68030 assertion. Require positive scenario completion:
startup, gameplay, file operations and normal quit, including vector restoration.
A timeout or an emulator that merely remains running is not a pass. Treat this as a
functional test, not a fixed-frequency performance measurement; retain real-hardware
confirmation separately and record the CPU, clock, MMU state and memory configuration.

**gdb breakpoints can fail to fire while WHDLoad's MMU is on** (`Snoop`, or an MMU-enabled
68040 such as `a1200-040`). The same breakpoint works on a CPU without the MMU; take
breakpoint-driven traces there and keep the MMU run for the functional check.

## Protecting memory to find missed references

`resload_ProtectReadWrite` (and `ProtectRead`/`ProtectWrite`) makes any CPU access to a range
fault with a CoreDump naming the accessor. Its use when relocating a game is in
[moving a game into fast memory](whdload-fast-memory.md#2-move-a-raw-block-of-code-and-data-no-relocation-table).
Its limits:

- It needs WHDLoad's `MMU` option on a 68030 or later; prefer a 68030 for these runs. With
  the 68040's 8 KB pages one protected game crawled through its title screen.
- Protection is by whole page. Start at the first whole page of the range, and leave out
  any page that holds code or data that must keep running: an interrupt handler cannot run
  in a protected page.
- Leave out DMA areas: the protection catches CPU accesses only, and a DMA buffer inside the
  range is not a missed reference.
- Keep it in a developer or verify build.

## WHDLoad owns the real vector table

Under WHDLoad, the real VBR belongs to WHDLoad and may point into protected memory. Do not
write into that table or replace VBR to bypass the protection.

**A program that does not work under WHDLoad is fixed by its slave**, with WHDLoad's patch
list: `resload_PatchSeg` with `PL_` commands, applied to the seglist right after `LoadSeg`
and before the program runs (`resload_PatchSeg` flushes the caches). The executable gets no
WHDLoad build option or runtime binding, and the slave no hand-written patch loops.

**A program that reads the VBR** (`movec vbr,Dn`) and writes its autovectors there faults
under a kickemu: the VBR is WHDLoad's, and on a 68040 or 68060 (a 68030 with WHDLoad's
`MMU` option) WHDLoad's MMU write-protects that table, so the first vector write is an
access fault (`$4008` on a 68060). WHDLoad forwards level 1-3 interrupts to the vectors in
base memory at `$64`-`$6C`, where the kickemu's Kickstart vectors are, so from the program's
side the VBR is 0. Check WHDLoad's forwarding contract (its History) for any other vector
the program writes before relying on that. The slave patches the read to 0:

```
        lea     (_patches,pc),a0
        move.l  d7,a1                   ; the seglist
        jsr     (resload_PatchSeg,a2)
        ...
_patches PL_START
        PL_L    GETVBR_MOVEC,$70004e71  ; movec vbr,d0 -> moveq #0,d0; nop
        PL_END
```

For another register, `movec vbr,Dn` is `$4E7A n801` and `moveq #0,Dn` is `$7000 | n<<9`.

**Take the offset from the build, never by hand.** `PL_` offsets run through the hunks in
order: the sizes of the hunks before plus the offset in the hunk, as WHDLoad's crash report
counts them. Scan the built executable's code hunks for the exact instruction, fail on none
or several, and write the offset as an equate to an include the slave assembles with, so the
slave is built after the executable. An incremental and a clean build can place the same
instruction at different offsets.

Verify with a functional run on a 68040 or 68060 with WHDLoad's MMU on (the translation
enable bit of TC in `.whdl_register`) that returns normally. As the plant, set the patch's
value back to the original instruction: that run must fail with the access fault at the
vector write. Also check WHDLoad's quit key, and measure the latency the forwarding adds to
each interrupt where its timing matters.

**Line-A** is forwarded the same way: set the slave's `WHDLF_EmulLineA` flag, and the
handler goes in the guest vector at `$28` (with the VBR read patched, the program writes it
there itself). Save and restore the guest vector on every ownership transition and normal
exit. Do not generalize the Line-A flag to other exception classes; check their documented
forwarding contracts.

See WHDLoad's [install guidelines](https://www.whdload.de/docs/en/howto.html) and
[EmulLineA contract](https://www.whdload.de/docs/autodoc.html#WHDL_EmulLineA), also available
in the installed developer package's `Docs/` directory.

## Read the complete fault evidence

- Keep the supplied archive unchanged; inspect or extract it under ignored `tmp/`.
  `.whdl_register` can contain appended reports from unrelated games and older runs.
  Select the matching slave and timestamp before interpreting its addresses.
- Use the fault's read/write address and width, exception frame and nearby disassembly
  together. A 68040 write fault can be reported with PC past the offending store; do not
  assume the instruction highlighted at PC performed the reported access.
- Map `.whdl_expmem` with that report's ExpMem base. Match the exact executable and
  resolve each loaded hunk independently: code, data and BSS need not share one relocation
  delta. Publish findings as game code/resource offsets rather than transient addresses.
  `python3 -m amigaxdev.whdldump DIR --seg A,B,...` does the mapping: the fault address and
  width, the frame's fault address and SSW, and PC as `hunk N +$offset`.
- Reproduce with the old build, then rerun the same scenario with the correction. If a
  later fault appears, investigate it too. An MMU failure alone does not establish a
  cache bug; `NoCache` is a diagnostic comparison, not a substitute for finding the cause.

## Compatibility structures must have real backing storage

A zero-initialized emulator can hide invalid pointers: an absent compatibility table
may accidentally read harmless zeroes from unrelated memory. Own and initialize the
structures the original code dereferences, even when higher-level service calls already
work. Do not map a foreign platform's low memory over Amiga vectors or Exec state.

For example, a Macintosh program's stdio close can read an FCB's VCB pointer and volume
reference even for read-only files. Such a port owns an FCB table and a compatibility VCB;
file references are non-overlapping record offsets, and table updates follow file-model
changes. Cover the layout and lifecycle with host unit tests and the functional behaviour
with a WHDLoad run on a 68040 with the MMU on. These are Mac-port requirements, not
structures to add to an ordinary Amiga game.

For scripted input, remember that WHDLoad OS switches can clear a runtime's held-key
state. A controller that intends to keep a key held should reconcile that level after
such a switch, without queuing duplicate key-down events. Distinguish a stalled input
fixture from a game or file-service failure; retain explicit save/load and quit assertions.
