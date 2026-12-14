# The x86 translator's port interface: options, names and annotations

A port holds its game's facts in three places, and the translator in `translator/` holds
none of them:

- `port/`, a Python package at the project root;
- an image model, which `port/` imports as `MODEL`;
- `annotations/*.csv`, the tables described here.

`translator/port.py` loads `port/` and checks it before anything is generated. The
synthetic test port in `testport/` uses the minimal profile; copy it to start a port.

## `port/`

| Name | Required | Meaning |
|---|---|---|
| `MODEL` | yes | the image model module (below) |
| `OPTIONS` | yes | the contract options (below); every option must be given |
| `VERSION` | yes | the generator name, the first line of every generated file's header |
| `GEN_INPUTS` | yes | the ignored files `make gen` reads, relative to the project |
| `LOADSEG` | yes | the load segment the reference runs the program at; generated code adds it to every link paragraph |
| `GUEST_VECTORS` | yes | the interrupt vectors the game installs handlers for (INT 21h AH=25h). Every other `INT n` is a runtime service, which reads no guest flags |
| `VRAM_MODULES` | no, `()` | modules whose stores to A000h mark display rows (graphics drivers) |
| `IRQ_ENTRY` | no, `{}` | handler -> ({register: class}, {flag: class}): entry state beyond the vector's |
| `SYNC_SYMBOL` | no, `X86_SYNC` | the assembler symbol a sync build defines (poll points test only there) |
| `BIOS_ENTRY` | no, None | linear address of the BIOS INT 08h handler a timer handler chains to (an `indirect.csv` traced target) |
| `BIOS_INT15` | no, None | linear address of the BIOS INT 15h handler a keyboard hook chains to |
| `coverage_checks(traces)` | no, no failures | hook: extra coverage failures, one message each |
| `annotation_rows(name, rows)` | no, the rows unchanged | hook: an annotation file's rows as this build reads them (`image.rows`), for a port whose tables hold rows of several build choices |

The second lineage (`VARIANTS["lineage_b"]`, below) needs more names, by module:

| Name | Needed by | Meaning |
|---|---|---|
| `DRIVER` | `cfg`, `emit`, `gen`, `irq`; required with `drivers=True`, else None | the one loaded driver the build translates (a module in `SCOPE`), at `LOADSEG` plus its `modules.csv` driver_seg (`DRVSEG`) |
| `DRIVERS` | `gen`; with `drivers=True`, else `()` | every driver a build may translate: another one's module files in `build/gen` are moved to `.replaced/`, and a `tests/audit.csv` row whose `driver` column names `DRIVER` replaces the shared row of its counter |
| `driver_layout()` | `emit` | the runtime's driver layout, [(name, value)], as the table `driver_layout` in `program.s` |
| `irq_facts()` | `irq` | the footprint proof's driver tables, a dict: `GAME_DS_SLOT` (module, paragraph, displacement) of the word holding the driver's DS (class `G`); `SEGMENT_WORDS` (class, displacement) -> the class of the segment the word holds; `GAME_DS_PARA`; `CLASS_ALIAS` class -> class; `SEGMENT_LOADS` (module, offset) -> the class of the segment word an indexed load reads; `IVT_SEGMENTS` the `mov es,ax` sites with AX = 0 that address the vector table; `DEAD_READS` (module, offset) -> the value of a read whose value reaches no use; `CONST_TABLES` (class, first, last) -> reason, words the driver image initialises and no code writes; `CONST_BASE` class -> its offset in the driver image |
| `EGA_MODULES` | `lower`, `emit`, optional (`()`) | modules whose ES and DS memory operands may address EGA memory: a segment that may reach the A0000h window goes through the runtime's EGA model (`rt_ega_*`), and its OUTs are device writes |
| `FRAME_DRIVERS` | `emit`, optional (`()`) | the display drivers whose code may run a frame (VGA and EGA): `hle.csv` kind `device` rows lie in them |
| `VRAM_PLANT` | `lower`, optional (`False`) | the video DS fallback's diagnostic plant: ES stores unmarked as well, `vram-ds.csv` ignored (never a release) |

`OPTIONS`:

| Option | Values | Meaning |
|---|---|---|
| `cpu` | `"8086"`, `"8086+186"` | with `"8086"`, the decoder raises DecodeError on the 80186 forms it knows: `push imm`, `imul r,rm,imm`, shifts by an immediate (C0h/C1h), `enter`, `leave`, `outs`. `pusha`/`popa`, `bound`, `ins` and 0Fh are refused under both values. The semantics are a 386 in real mode either way: shift counts masked to 5 bits, `push sp` pushing the old value |
| `overlays` | `"none"`, `"stubs"`, `"thunks"`, `"plink"` | `"stubs"`: a stub-based manager (Borland VROOMM), with stub cells and its INT 3Fh trap. `"none"`: no overlay, no stub cells; the overlay rows of the dispatch table are empty. `"thunks"`: the game's own manager, reached through thunks in the root (a manager call, then a `jmp far` into the overlay area); the second lineage only (`lineage_b` `cfg`, `emit`). `"plink"`: a PLINK-style overlay manager: a `call far MANAGER; dw id` before a `jmp far` into the overlay, whole overlay files at their link segments, a parent chain per overlay; the call skips its id word, the dispatch table's overlay ids are the modules' index plus 1, and the manager passes the caller's flags through; the second lineage only |
| `interrupts` | `"async"` | hardware interrupts delivered asynchronously behind the handler footprint proof (`translator/irq.py`) |
| `drivers` | `True`, `False` | loaded drivers translated as modules at their measured segments. `False` refuses `modules.csv` driver segments and `irq-gates.csv` rows |
| `ems` | `False`, `"loads"`, `"es-guard"` | the EMS page-frame model. `"loads"`: every ES, DS and SS load whose window may meet the frame copies its pages in (`rt_ems_seg`). `"es-guard"`: each ES access guarded (`rt_ems_es`, its one-entry cache checked inline), DS and SS checked at their loads, and in `ems-ds.csv` code DS accesses guarded too (`rt_ems_ds`, `rt_ems_ds_leave`, `rt_ems_restore`). `False` refuses INT 67h in a handler and `ems-ds.csv` rows |

`VARIANTS` (optional): the transitional variants below where the port's translator chose
differently from the canonical one, as {name: value}. Each keeps a port's generated code
identical until the ports converge on one behaviour; then the variant goes. An unknown
name or a value of another type stops generation.

## Variants

Transitional variants (`translator/port.py` `VARIANT_DEFAULTS`): where a shared function
differed between the ports' translators. The default is the canonical behaviour. The
synthetic test port generates with every one away from its default as well as at it
(`scripts/test_x86_translator.py`).

| Variant | Default | Away from the default |
|---|---|---|
| `lineage_b` | `()` | the named modules load from `translator/lineage_b/` instead (`translator/__init__.py`): the second lineage's `cfg`, `emit`, `gen`, `irq`, `lower` and `smc`, a translator family that diverged before the canonical one's footprint proof, overlay schemes and VGA work. Its own options, names and annotations are marked "lineage_b" here. The shared modules it uses (`compute`, `flags`, `support`) serve both: `flags` holds ES guards over within a run where the lowering has `ems_held`, and `support` takes its segment equates from the lowering |
| `smc_form_switch` | `False` | every form region is entered whole at its first byte, as a switch over its whole-instruction forms (`emit.smc_switch_text`): no entry guard and no exact cell walk |
| `smc_operand_cs_load` | `False` | a run-time operand must be the immediate of a `mov`, read as a CS load (not a run-time immediate or displacement of any instruction) |
| `vga_xrefs` | `True` | `False`: the VGA device lowering's runtime entries are not imported |
| `far_branches` | `False` | a sized copy branch more than `emit.FAR` estimated bytes away is `.l` |
| `code_sections` | `True` | `False`: a module longer than `emit.SECTION_LINES` stays one code section |
| `audit_copies_apart` | `False` | guarded copies' audited events stay out of the totals, and each must be matched in the exact code (audit counter `guarded copy audit excess`) |
| `sync_sizes` | `False` | unsized branches take the sizes vasm chose assembling the sync image |
| `outline_unfused` | `False` | `outline-sites.csv` leaves out a jcc fused over the jump after it |
| `lower_rep_short` | `False` | REP MOVS and STOS with a count up to `lower.REP_SHORT` run the element body |
| `ems_write_bits` | `False` | `ems="loads"`: each segment load's entry says whether a store may go through the register before its next load (`rt_ems_ds_w` or `rt_ems_ds_r`, and the SS and ES pairs, in place of `rt_ems_seg`), so the runtime writes a frame page back at a map only when it may have been written; the loads in `ems-deferred.csv` re-checked at their routines' return sites. Refuses `seg-repeat.csv` rows on checked loads |
| `far_pointer_unwrapped` | `False` | far CALL/JMP [m] reads the segment word at linear base+offset+2, not at offset+2 modulo 64 KiB (LES/LDS still wrap) |
| `irq_ctx_limit` | `16` | exact input contexts per function in the footprint proof before one joined one |
| `irq_joined_consts` | `True` | `False`: constant arguments do not split a joined context |
| `irq_kept_facts` | `True` | `False`: constant-address memory facts do not outlive calls, constant-address stores set no fact, and stores through other module classes kill facts. With `irq_call_facts` `False` the handler body's facts are kept across its calls, and the proof checks that no called code writes their bytes; with it, a callee's return state carries them instead |
| `irq_call_facts` | `True` | `False`: a constant-address memory fact does not enter a callee or leave it. With it, a fact (a number or a segment) enters a callee, and the facts the callee holds at its return are the caller's: its stores and segment writes kill the others (a callee's reload of a word its caller just stored keeps its bound; a reload otherwise is a loaded word, typed by its displacement) |
| `irq_fact_paths` | `True` | `False`: states do not stay apart by the constant values they know of the bytes a `test`/`cmp byte [m],imm` tests. With it they do, so a callee's stop flag and the index it returns with it stay together until the state limit joins them |
| `irq_signed_bytes` | `True` | `False`: a signed word's high byte splits to any byte, and widening takes only 0 and -1 as lower bounds. With it the high byte stays signed (FFh or 00h: -1..0). A low-byte write then keeps a signed word range, or keeps the two bytes apart when that range would lose the low byte (the signed hull serves as an address or operand), and widening takes -80h and -100h too |
| `irq_narrow` | `True` | `False`: a low byte's compare does not bound its word, and a fixed-class word is not compared as a number |
| `irq_if_kept_pairs` | `False` | a `flags.csv` pair's POPF that restores the IF it finds (no instruction on a path from its PUSHF can change IF or leave the pair) is no sync point |

The second lineage's own variants: the default is its later behaviour.

| Variant | Default | Away from the default |
|---|---|---|
| `vram_window` | `True` | `False`: a `VRAM_MODULES` store is marked only when its segment is A000h exactly, every such store is marked (no `vram-ds.csv`, SS too), always through `rt_vram_mark`, and a string store's mark follows the REP setup |
| `atomic_shift` | `True` | `False`: a constant-address byte shift is a plain read-modify-write, not a CAS loop |
| `far_pair_long` | `True` | `False`: a constant-address far pointer is read as two words |
| `dispatch_chain_sizes` | `False` | compare chains of indirect targets size their own branches |
| `far_complete_stops` | `True` | `False`: a far indirect transfer with a proved target set falls back to the runtime dispatcher, not a stop |
| `smc_window` | `True` | `False`: the cell cache's segment check is the limit alone, a dropped cache is cleared whole, form compares after the first fall through to the next form, and the hooks take no dropped-cache test |
| `module_sections` | `True` | `False`: `program.s` keeps the modules in one code section |
| `assembly_units` | `False` | every generated `.s` file is an assembly unit of its own: the equates, its own code section, and imports and exports found by identifier scan in its head (the cell walk's entry aliases in its module's file); `program.s` holds no module includes, and alignment pads are sized per file, from offsets in the file's own section; a file with aligned labels gets a 4-aligned section (`cnop 0,4` after its section line: vasm's code sections are 2-aligned), so the link keeps every residue. The port assembles the units apart (a cache per unit's text) and links them in module order, `program.s` last |
| `async_handler_table` | `True` | `False`: no `irq0_async_handler` in `program.s` |
| `compute_resume_reach` | `False` | every resume of a compute row joins its hook's flag liveness, also those its body reaches |
| `irq_huge_pointers` | `True` | `False`: in the footprint proof a segment plus a carry is no segment of its class |
| `irq_known_low_byte` | `True` | `False`: a known low byte under an unknown high one makes the word a range |

## The image model (`MODEL`)

Every model gives:

- **Module names:**
  - `ROOT`: the main program's module name;
  - `SCOPE`: the modules generated as 68020 code;
  - `X86_SCOPE`: the modules decoded and lifted;
  - `OUT_OF_SCOPE`;

  each a list or tuple of module names.
- **The installed program:**
  - `REF`: the directory of the installed program;
  - `module_path(name)`;
  - `image_file()`: the root's load image;
  - `mz(path)`: (load image, [(offset, segment)] relocations, (CS, IP));
  - `entry()`: the linear entry address, at load segment 0.
- **`Module` and `load_modules()`:** a module has `name`, `data` (the load image, unrelocated),
  `code_start`, `link_seg`, `fixups` (the image offsets of segment words), `link_lo`, `link_hi`,
  `to_link(off)` and `from_link(linear)`.
- **`code_ranges()`:** `CodeRange` objects with `name`, `module`, `lo`, `hi`, `base` and `has(off)`.
  A `base` of None means CS is the highest root code segment at or below the offset.
- **The trace corpus:** `runs()`, `executed(traces)` and `residency(path)`. They may be empty.

Further names:

- **With `overlays="stubs"`:** `overlays()`, whose objects have `stub`, `code`, `size` and
  `entries`; `STUBS` (the root offsets of the stub cells); `root_code_segs(image)`; and
  `ROOT_CODE_END`. `code_ranges` takes `ovls=`.
- **With `overlays="none"`:**
  - `root_code_segs(image)` is optional; without it the root has one code segment, the MZ
    entry's CS;
  - the root code ends at the end of the root's code ranges.
- **With call gates (rows in `irq-gates.csv`):** `driver_table(data)`, a driver's
  (function, offset) table.
- **With `overlays="thunks"`:** `MANAGER_SEG` (the manager's link paragraph), `OVL_AREA`
  (the overlay area's link linear range), `OVL_TABLE` (the root offset of the overlay
  descriptors), `segments(image)` (the overlay segments from the descriptors: index, file, link segment,
  file position, paragraphs, fixups, parent) and `thunks(image)` ([(root offset,
  descriptor index, target link segment, target offset)]).
- **With `overlays="plink"`:** `MANAGER` (the manager entry's link (segment, offset): `call
  far` to it, then the overlay's id word), `OVL_TABLE` (the root offset of the overlay
  records), `thunks(modules)` ([(root offset, target module, target module offset)]) and
  `link_owners(modules, linear)` (the modules whose link range holds a link linear
  address). Each `Module` also has `index` (its overlay record's index, -1 for the root)
  and `flags` (its record's flags word: the low 13 bits the parent's index plus 1).
- **With `cfg` from `lineage_b`:** `code_ranges` is not needed.

The image an EXEPACK'd program gives the translator is its unpacked image. The model
unpacks it; the translator never sees the packed file.

## Annotations

Each file is a CSV with a header row. A file that is missing is an empty table, except
for the required files below:

- `modules.csv` is always required;
- `irq-handlers.csv` is required with `interrupts="async"`.

Offsets are hex image offsets of the module, with or without `0x`. Other columns, such
as `reason` and `evidence`, are prose for the port. The translator reads only the
columns listed here. For `hle.csv`, `reason` and `oracle` are checked for presence, and
only their presence enters the inputs digest. Every `annotations/*.csv` file is an input
of every generated file.

### Program structure

| File | Columns read | Meaning |
|---|---|---|
| `modules.csv` | module, tag, driver_seg | every module in scope: its label tag (`TAG_OFFSET` labels), and a loaded driver's run-time paragraph above the load segment (empty: not a driver) |
| `entries.csv` | module, offset, reason | seeds of the descent: the start-up table, far pointers, functions after a RETF, driver entry tables. Reason `interrupt handler` marks a handler: each must be in `irq-handlers.csv` |
| `runtime.csv` | module, offset, seg_ip, name | seeds with their CS (`seg_ip` SSSS:IIII must match the offset). Name `ZeroDivision` is the guest's INT 00h handler, where a divide error continues |
| `indirect.csv` | module, offset, switch_targets, traced_targets | targets of indirect transfers: space-separated `MODULE+OFFSET`; `(isr)` after a target marks an interrupt handler the trace entered there. Unlisted sites stop (`rt_stop_unknown`). An indirect near call whose targets are all `noreturn.csv` routines has no fall-through |
| `noreturn.csv` | module, offset | routines a call never returns from: flow stops after a direct call of one, and after an indirect near call whose `indirect.csv` targets are all such routines |
| `jump-returns.csv` | module, offset | indirect near JMPs that are near returns through a saved IP |
| `push-calls.csv` | module, offset | direct near calls that push a continuation |
| `far-jumps.csv` | module, offset | RETFs that are far jumps (push seg/push off/retf) |
| `far-aliases.csv` | module, offset, cs | a far entry also reached under another CS: a second dispatch row |
| `frame-pops.csv` | module, offset | POPs, or an `add sp,imm` (imm at least 2), that discard the innermost call's return IP |
| `flags.csv` | module, save, restore | PUSHF/POPF pairs that only save and restore FLAGS |

### Self-modified code

| File | Columns read | Meaning |
|---|---|---|
| `self-modifying.csv` | module, first, last, kind, form, writers | regions written at run time. Kind `form` gives one row per cell form: hex bytes with `ww` and `bb` for word and byte operands, or `@OFFSET+LEN` for a template. A region whose longest form fills it is decoded behind an entry guard; any other is a cell walk. Kind `operand` is an immediate or displacement patched at run time; any other kind only lists the region for the CS-store check. `writers` (read by the footprint proof of both lineages) gives the store instructions that write the region, each `+OFFSET` in hex in the region's module, separated by spaces or slashes: an indexed code-segment store by one of them clears only the code-segment words the proof tracks in that region (any other clears them all). Empty when none |

### Display, devices and native code

| File | Columns read | Meaning |
|---|---|---|
| `vga-sites.csv` | module, offset | planar VGA (or EGA) memory sites: the device lowering. Mode 13h needs none |
| `frame-calls.csv` | module, offset | direct far calls into the routine that copies a finished frame to video memory |
| `driver-slots.csv` | module, slot | DS offsets of the far pointers the game's driver loader fills: calls through them are driver calls |
| `pointer.csv` | name, offset | the guest's pointer state, in the runtime's order (`emit.POINTER_NAMES`) |
| `ems-ds.csv` | module, first, last, kind | `ems="es-guard"` only. Kind `guard`: code whose DS accesses are guarded and whose exits check DS (a near RET returns inside it; no near call from outside enters it). Kind `restore`: one POP DS of the interrupted DS before a handler's far exit, which copies no pages (it must access nothing through DS before the exit) |
| `hle.csv` | module, first, last, service, args, reason, oracle, kind, end, resume, exits, entries, ports, start, sync, computes, syncs | native replacements (`rt_hle_SERVICE`) of the range first..last. Kind `hook` (the default) or `compute` (a proved native compute row; `translator/compute.py`). `computes` (with `exits`): callees of exit calls the native computes in place, atomic to the interrupt like the body (no call, interrupt, far jump, fault or sync point in them). `syncs` (compute rows): sync accesses in the row's root the owner admits, so they leave the sync set (the reference must be re-recorded); the proof refuses one that is not a sync access in the body. A compute row's loop heads leave the sync set, its callees' included. A callee's head that code outside the row also reaches (a call, jump or return site whose predecessor is outside the body) leaves too, because the reference tracer counts the row's own visits, which the native skips; those outside callers then do not poll there. `build/gen/compute-dropped.csv` lists the heads each row drops, for a host lockstep to defer the reference's interrupts there to the row's end; its column `shared` marks the heads outside callers reach, and gen reports their count |
| `guest-calls.csv` | name, module, offset, reason | a direct call site (`call` near, `callf`, or the near call of `push cs; call`) whose call a port's code runs from elsewhere: the entry `gc_NAME` (exported) pushes what the site pushes (CS for the far forms, then the return IP), calls the callee's generated label as the site does (a `frame-calls.csv` call's frame publish too), checks the return as the site's return check and stops by name on another (`rt_ret_mismatch`, never a redirect), then returns (`rts`). Called with the generated-code ABI live; it returns the guest registers the callee left, and of the flags only those live at the site's return. Refused: a `push-calls.csv` call, a call in overlay code, and any row under `ems="es-guard"`. The runtime's `rt_call_guest` (the DOS runtime's PORT.md, guest calls) calls one from C |

### Speed (profile-chosen; correctness never depends on them)

| File | Columns read | Meaning |
|---|---|---|
| `align.csv` | label, residue | a generated label aligned to a residue mod 4 |
| `outline.csv` | label | forward jccs whose fall-through range goes out of line |
| `seg-repeat.csv` | label | segment loads that usually repeat the value held |
| `ems-deferred.csv` | module, offset | `ems_write_bits` only: segment loads whose write bit leaves out their routine's returns (a load of the segment the caller passed, whose callers differ); the return sites they reach re-check the register where a store may follow |
| `bp-regions.csv` | module, writer | BP writes whose components get a guarded copy |

### The interrupt proof (`interrupts="async"`)

| File | Columns read | Meaning |
|---|---|---|
| `irq-handlers.csv` | module, offset, vector, kind | kind `hardware`: a handler the game installs for that vector (hex), which the proof covers. Kind `not-hardware`: an `entries.csv` interrupt handler no hardware interrupt enters (a trap, INT 00h) |
| `irq-ports.csv` | port, name, device, in | every port a handler may touch. The first word of `name` appears in the footprint rows. `device` non-empty: the writes reach a runtime device model (`rt_out8`). `in`: the byte the runtime's model answers, if fixed |
| `irq-ivt.csv` | first, last | vector table bytes (offsets in segment 0) a handler may access |
| `irq-stacks.csv` | class, first, top | a private stack a handler switches to (`mov ss,CLASS`; `mov sp,TOP`) |
| `irq-gates.csv` | module, offset, jump_module, jump_offset, drivers | a call gate into the listed drivers' function tables (function number in AX). Needs `drivers=True` |
| `irq-bounds.csv` | class, variable, width, lo, hi, (except) | bounds of handler-read variables. The optional `except` column names a sentinel the variable may hold instead (FFh for an idle channel whose bytes are otherwise 0..8): it must lie outside the bound. Next to it (FFh or FFFFh below `lo` 0, or `hi`+1) the proof takes the pair as one interval (FFh or 0..8: -1..8); apart from it (0 or 91FEh..93FFh) a load takes their hull. A compare-and-branch against the sentinel (`cmp`, or `or`/`test` R,R for 0) narrows the not-equal edge to `lo`..`hi`, in the compared register and in the memory it was just loaded from (a fact that then enters calls; apart, also for an indexed load whose every address takes the same row), and the monitor checks the sentinel or `lo`..`hi`. `variable` is `OFF` or `FIRST-LAST` (a table of bytes, or of words with `width` 16: `LAST` its last byte; a word load starting at an element takes the bound, and the monitor checks that alignment). `width` is 8, 16, `*` (a table extent) or `far` (a table of far pointers). The host monitor checks them at handler entry and return; a bound in an `irq-dead-stores.csv` span, at each listed read instead (it holds for every value but a listed store's) |
| `irq-segs.csv` | class, first, last, segment | words a handler loads as segments, and the segment class they hold (`none`: no handler access goes through it) |
| `irq-stale.csv` | site, width, lo, hi | a private-stack read of an earlier run's word at site `MODULE+OFFSET` |
| `irq-load-bounds.csv` | module, offset, lo, hi, reason | the value the handler instruction at `module`+`offset` loads from its one memory operand, a word or a byte by its operand size, lies in `lo`..`hi`: the proof takes that bound for the load, and the footprint gets a runtime row so the host monitor checks every execution of the site. For values a table or variable bound cannot give, such as a script's command word among its operands and pointers. A bound measured over some cases (the songs or scenes played) covers only those, which is why the monitor checks it. A listed site that is not a handler load (no instruction a handler runs, or none with exactly one memory load) is an error |
| `irq-entry-bounds.csv` | module, offset, register, lo, hi, step | at every handler execution of the instruction at `module`+`offset`, `register` (ax, bx, cx, dx, si, di or bp) holds a value of `lo`..`hi` with (value - `lo`) a multiple of `step` (default 1; `hi` - `lo` must be one too): an index whose bound comes from the code around it, which the proof cannot derive at that point. The proof takes the value's intersection with the bound there; a path on which no value of it lies in the bound ends there, and a runtime row names the site (`cuts a path`). The footprint gets an `entry` row per bound (class: the register; first, last; access: the step; where: the site): the host monitor's rule, which checks every execution and stops by name on any other value, never clamping. A listed site that is not a decoded instruction start a handler runs is an error. Canonical lineage only |
| `irq-dead-stores.csv` | module, offset, class, first, last, readers | a handler store of interrupted state that no reader takes while it holds that value (dead on every route, but dependent on where the interrupt lands). `first`, `last`: the span of `class` every store at the site must stay in. `readers`: the sites (`MODULE+OFFSET`, separated by spaces or slashes) that may read the span, each reading only bytes written after the listed store on every route. Any other handler read of the span, or a constant-address main-code read, is a footprint error. The footprint's `dead` rows name the span (lockstep masks it), its stores (`w`) and its readers (`r`); a host monitor fails any read of span bytes whose last writer is a listed store, which also covers indexed main-code reads. An `irq-bounds.csv` row in the span holds for every value but a listed store's: a listed reader's load takes it, and the monitor checks it at each listed read; a row meeting the span without lying in it is an error |
| `irq-sync.csv` | module, offset, class, first, last, access | main-code accesses that host runs found meeting the footprint: sync for that span |
| `irq-stops.csv` | module, offset | calls on a deferred interrupt-level path: the generated call stops |
| `irq-hooks.csv` | module, offset | indirect calls the handler reaches (both lineages; the canonical one: near indirect calls only): the footprint proof follows each to the targets the generated call dispatches to, its `indirect.csv` switch and traced targets (`(isr)` aside; a listed site without any stops generation; no cell walk of a self-modified region but a listed target's), and the generated call stops (`rt_stop_unknown`) on any other target. An unlisted indirect call in a handler is a footprint error |
| `irq-ds.csv` | module, offset | entries that return the caller's DS where the analysis cannot see it |

Segment classes: a load-relative link paragraph is four hex digits (`0020`); `abs:XXXX`
is an absolute paragraph; `[C:a-b]` is a runtime class.

### The second lineage (`lineage_b`)

Its proof covers one timer handler, the `entries.csv` row whose reason starts with
`INT 08h handler` (the INT 00h handler: reason `INT 00h`), and needs no
`irq-handlers.csv`. Its classes are the four-hex-digit link paragraphs of the root, `A`
and four digits for the driver's (at `DRVSEG`), `G`, `S`, `BDA`, `IVT`, `K` and `NULL`
(`port.irq_facts`). Besides the files above it reads `irq-ports.csv` (port, name,
device), `irq-bounds.csv`, `irq-sync.csv`, `irq-stops.csv`, `irq-hooks.csv` (above: near and far calls), `irq-ds.csv`, and:

| File | Columns read | Meaning |
|---|---|---|
| `irq-polls.csv` | module, offset | production poll points: where the production image takes a pending interrupt |
| `code-pointers.csv` | module, offset, kind, target, segment | far code the descent seeds: kind `pointer` a far pointer constant (its CS `segment`), any other a function after a RETF (`segment` its CS, or empty: the module's) |
| `ret-jumps.csv` | module, offset, target | near RETs that pop a continuation the routine pushed itself: the target's offset |
| `vram-ds.csv` | module, first, last, kind | kind `mark`, in `VRAM_MODULES` code only: code whose stores through DS mark display rows; elsewhere a DS load meeting the frame marks it whole |
| `ems-ds.csv` | module, first, last, kind | as above, and kind `keep`: code that keeps the DS guard's pages |
| `hle.csv` | as above | an exit followed by `+`: the native may also run past it (`compute.validate` `through`). `stops` (with a `+` exit): `MODULE+OFFSET` nodes the native never runs, because it stops at a run-through exit first; the admission walk ends there and they stay generated outside the body. Kind `device`: a compute row in a `FRAME_DRIVERS` module whose body may OUT to the device model (`compute.validate` `device`) |
| `runtime.csv` | module, offset, name | the INT 00h handler, when `entries.csv` has no `INT 00h` row: the row named `__cintDIV` |

### The project files the generator reads besides annotations

- `tests/audit.csv` (counter, expected, reason): the audited counters' expected maxima.
  A missing file expects 0 of each.
- The generator writes `build/gen`.
- It keeps the footprint proof's handler runs in `build/irq-cache` (`translator/irqcache.py`):
  a run is reused only when everything it reads is unchanged (the proof's code, the port's
  sources and model, the annotations the irq module reads on import and those the run
  itself read, the root image and the program's data). A table only the proof around the
  runs reads (a compute row's checks) does not rerun them; in lineage_b a run does not read
  `hle.csv`'s rows either (their hooks are added after it). `X86TR_IRQ_CACHE=0` turns it off. The handlers run in worker processes, within
  `$AMIGA_JOBS` (default: half the logical CPUs) and at nice 10 at least, beside the main
  analysis (`translator/jobs.py`); the result is the same as in one process.
