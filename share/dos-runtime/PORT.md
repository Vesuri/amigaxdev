# The DOS runtime's port interface: options, constants, tables and hooks

A port vendors this tree unedited as `src/runtime/` and gives its game's facts in its own
`src/port/`, on the include path before the tree (`-Isrc/port` for the C compiler and
vasm):

- `port_config.h`: the names, sizes, reference constants, options and tuning, as macros;
- `port_data.c`: the reference's snapshots as tables, in sections the modules include;
- `port_entry.i`: the assembler side for `rt_entry.s`.

`port.h` includes `port_config.h` and checks it: **every name is required**, and a missing
one fails the build with `#error`. A name marked *with X* is required only when option X is
1. There are no silent defaults: a port states every option, and a new port takes the
generic improvement where an option keeps an older variant for an existing port. The
`example-port/` directory is a complete `src/port/` for one profile (conventional memory
only, chained mode 13h, its own IRQ0 and INT 09h, the AdLib, the gameport counted with IF
set), with every measured value marked PLACEHOLDER. `scripts/test_dos_runtime.py` builds
the tree with it on the host.

The interface grows only through this file and `port.h` together.

## `port_config.h`

### Names

| Name | Meaning |
|---|---|
| `RT_PORT_TAG` | log tag: `RT_PORT_TAG "_STOP ..."`, `RT_PORT_TAG "_EXIT"` lines |
| `RT_PORT_EXE` | the executable EXECed at start, 8.3 upper case, in the game directory |
| `RT_PORT_DIR` | the game directory on C: (up to 8 characters): the launch path is `C:\RT_PORT_DIR\RT_PORT_EXE`, the platform's file root |
| `RT_PORT_MCB_NAME` | the program's MCB name, 8 bytes (a NUL-padded string literal) |

### Sizes

| Name | Meaning |
|---|---|
| `RT_GUEST_BYTES` | guest RAM: 1 MiB, plus the HMA with A20 on (`0x110000u`) |
| `RT_EMS` | option: 1 the EMS 4.0 driver (`ems.c`, INT 67h, the frame at E000h checked at segment loads); 0 none (INT 67h unsupported, guest accesses unchecked: faster) |
| `RT_EMS_PAGES` | *with RT_EMS*: logical 16 KiB pages, the reference's free count at the entry (at most 256) |
| `RT_EMS_STORE_PAGES` | *with RT_EMS_GUARDS or RT_EMS_MAP_COPY*: the store's pages, the first logical pages the game maps (mapping another stops) |

### The reference machine at the entry (measured)

| Name | Meaning |
|---|---|
| `RT_ENV_SEG`, `RT_ENV_PARAS` | the environment block and its MCB's size; that MCB is the first DOS gives programs (the chain starts there) |
| `RT_TOP_SEG` | the first segment past DOS memory (the PSP's memory top, the last MCB's end) |
| `RT_PARENT_PSP` | the shell's PSP (the PSP's parent, PSP+16h) |
| `RT_PSP_HANDLER_SEG` | the segment of the PSP's Ctrl-Break and critical-error handlers (PSP+10h, +14h): `RT_PARENT_PSP` when the shell EXECs the program; a loader between them (such as LOADFIX) is the parent while the handlers stay in the shell's segment |
| `RT_PSP_INT22_SEG`, `RT_PSP_INT22_OFF` | the PSP's terminate address |
| `RT_PSP_INT23_OFF`, `RT_PSP_INT24_OFF` | the PSP's Ctrl-Break and critical-error handlers, in `RT_PSP_HANDLER_SEG` |
| `RT_PSP_SAVED_SP`, `RT_PSP_SAVED_SS` | the shell's SS:SP in the PSP |
| `RT_EXEC_BP`, `RT_EXEC_FLAGS` | the EXEC register state the MZ header does not give |
| `RT_DOS_SDA` | the swappable data area (INT 21h AH=34h's): the current drive, DTA and PSP live there |
| `RT_MEDIA_SEG`, `RT_MEDIA_OFF`, `RT_MEDIA_BYTE` | drive C:'s media descriptor (AH=1Bh's DS:BX) |
| `RT_DRIVE_CLUSTER_SECTORS`, `RT_DRIVE_SECTOR_BYTES`, `RT_DRIVE_CLUSTERS` | drive C:'s allocation answers (AH=1Bh, AH=36h) |
| `RT_DRIVE_FREE_CLUSTERS` | *with RT_DOS_DISK_FREE*: AH=36h's free clusters |
| `RT_BIOS_MODEL` | *with RT_BIOS_CONFIG*: the model byte at F000:FFFE |
| `RT_BIOS_CONFIG_SEG` | *with RT_BIOS_CONFIG*: INT 15h AH=C0h's table segment (offset 0) |
| `RT_BIOS_INT08_SEG`, `RT_BIOS_INT08_OFF` | the BIOS IRQ0 handler: a game's chain to it (`jmp far` or `pushf; call far`) ticks the BIOS count once and returns |
| `RT_BIOS_INT15_OFF` | *with RT_KEY_INT15*: the BIOS INT 15h in F000h, for a keyboard intercept's chain |
| `RT_BIOS_INT09_INT15` | *with RT_KEY_INT15*: the BIOS INT 09h's return address from its INT 15h |
| `RT_BIOS_INT74_SEG`, `RT_BIOS_INT74_OFF` | the BIOS mouse IRQ 12 handler |
| `RT_EMS_DRIVER_SEG` | *with RT_EMS*: the EMS driver's segment (its name EMMXXXX0 at 000Ah) |
| `RT_IDLE_SEG`, `RT_IDLE_OFF`, `RT_IDLE_DEPTH`, `RT_IDLE_INT28_IP` | *with RT_KEY_IDLE*: DOS's console idle wait as the reference interrupts it (`input.c` rt_key_wait) |
| `RT_IRQ_SS`, `RT_IRQ_SP` | the private guest stack of interrupt handlers: backed, outside the compared RAM, unused by the reference (also `port_entry.i` `PORT_IRQ_STACK`) |
| `RT_PIC_MASK` | the master PIC's mask |
| `RT_PIC_MASK2` | *with RT_DEV_SLAVE_PIC*: the slave PIC's mask |
| `RT_UMB_MCB_OWNER`, `RT_UMB_MCB_PARAS`, `RT_UMB_MCB_NAME` | optional: the MCB at `RT_TOP_SEG` that links to upper memory (none when `RT_UMB_MCB_NAME` is undefined) |
| `RT_DOS_DEVICE_REFS_AT_START` | *with RT_DOS_DEVICE_REFS*: the device SFTs' reference counts at the entry, `{AUX, CON, PRN}` |

### Build variants

| Name | Meaning |
|---|---|
| `RT_SYNC` | defined for sync builds (host lockstep, replay, bench): interrupts only at poll points, no production keyboard drain, no ROM noise. The port maps its own build symbol to it |
| `RT_REPLAY` | defined for the diagnostic replay image (`video.c` rt_video_flush presents at once) |
| `RT_RESUME` | defined for a host lockstep build that saves and loads the runtime's state (`snapshot.c` `rt_snapshot_save`, `rt_snapshot_load`: each module's `rt_*_fields` as named fields in a versioned record); needs `RT_RESUME_TAG` (the record's 4-character tag) and `RT_RESUME_PORT_FIELDS` (the port's own `rt_*_fields`, each followed by a comma, after the runtime's; may be empty). A port without it filters `snapshot.c` out of its build |
| `RT_BIOS_ROM_NOISE_SEED` | optional: defined, production fills F000h from a seeded xorshift32 before the modelled BIOS bytes (a driver that samples ROM bytes) |

### Options

Each is 0 or 1; an option at 0 compiles to nothing.

| Option | 1 | 0 |
|---|---|---|
| `RT_INT02_IRET` | INT 02h is DOS's IRET | INT 02h unsupported |
| `RT_INT20_EXIT` | INT 20h terminates as AX=4C00h | INT 20h unsupported |
| `RT_DOS_GET_DRIVE` | INT 21h AH=19h: the current drive (C:) | unsupported |
| `RT_DOS_WRITE_STRING` | AH=09h to the console | unsupported |
| `RT_DOS_DISK_FREE` | AH=36h (`RT_DRIVE_FREE_CLUSTERS`) | unsupported |
| `RT_DOS_MAKE_DIR` | AH=39h (`plat_make_dir`) | unsupported |
| `RT_DOS_GET_DIR` | *needs RT_DOS_GAME_DIR*: AH=47h: `RT_PORT_DIR` and the current subdirectory | unsupported |
| `RT_DOS_FREE_MEM` | AH=49h: the block at ES freed, as DOSBox-X (no merge; AH=48h merges free neighbours); error 9 without a valid MCB | unsupported |
| `RT_DOS_EMM_DEVICE` | *needs RT_EMS*: EMMXXXX0 opens as a file (open, IOCTL 4400h/4407h, close) | a plain file name |
| `RT_DEV_KBC` | the keyboard controller at 60h/64h: the latched byte, the LED command (EDh and its byte, each answered FAh) | 60h/64h stop |
| `RT_IRQ1_GUEST` | *needs RT_DEV_KBC*: IRQ 1 to the program's own INT 09h, the event's byte latched in 60h first; a key waits while 60h holds an unread byte (the LED command's FAh), as the 8042 takes the keyboard's next byte only after the read | the BIOS INT 09h takes every key |
| `RT_DEV_PORT61` | port 61h: the acknowledge pulse (bit 7), bits 4-5 as written, bit 5 read set; the speaker bits (0, 1) stop | 61h stops |
| `RT_DEV_SLAVE_PIC` | the slave PIC's mask at A1h, a change stops | A1h stops |
| `RT_PIT_LATCHES` | PIT counter latches (control word access 0) and the reads of a latched count | a latch command stops |
| `RT_PIT_LATCH_ANY` | *needs RT_PIT_LATCHES*: counter latch reads of channels 0-2 (`plat_pit_count(ch)`) | a latch of channel 1 or 2 stops |
| `RT_PIT_UNLATCHED` | a counter read (channels 0-2) with no latch pending answers the next byte of the live count, `RT_PIT_LATCH_COUNT(ch)` (whatever count the platform holds; frozen while a gate is off), per the channel's access mode: lo, hi, or lo/hi by an 8254 read flip-flop per channel (lo first), apart from the write toggle, shared by latched and unlatched reads and reset by a control word. A pending latch's bytes win (taken after a live low byte, the latch answers its high byte, then its low); a second latch before they are read is ignored; a control word drops it. A channel never programmed reads lo/hi. Channel 2 with its gate on is refused where the gate is set: `RT_DEV_PORT61` stops on 61h bit 0, without it every 61h write stops | a read without a latch stops |
| `RT_OPL_ADLIB` | the OPL2 at the AdLib's 388h/389h | at the Sound Blaster's 228h/229h |
| `RT_DEV_OPL_TIMERS` | the OPL2 timers (register 4) and the status port at `RT_OPL_BASE` | the status port stops |
| `RT_DEV_DSP` | the Sound Blaster DSP at 22xh, 8237 channel 1, IRQ 7 | 22xh and the DMA ports stop |
| `RT_DSP_CARD` | *needs RT_DEV_DSP*, excludes `RT_DSP_OWED`: the DSP as a card's detection and a CT-VOICE driver's playback drive it: reset by bit 0 (the reset port reads FFh), 22Ah's output queue and last byte, E0h/E1h/E4h/E8h, E2h's DMA identification (`RT_PORT_DATA_DSP`), F2h's IRQ 7 (`plat_sb_irq`), D0h/D4h pause and continue (`plat_sb_pause`), a 14h replacing the block before it (`plat_sb_block`'s answer: the ends owed in `rt_sb_playing`), the 8237's address and count advanced, IRQ 7 latched while 21h masks it (`rt_irq7_unmasked`) and lowered by a 22Eh read (`rt_irq7_ack`), the card's OPL at 228h/229h for the detection's timer test | the base model: one block at a time (`plat_sb_block`, `plat_sb_halt`) |
| `RT_DSP_BUSY_ALTERNATE` | the DSP's write status (22Ch) busy on every second read, as a real card's alternates: a driver that waits for a busy read before a command does not run its wait out | as `plat_dsp_status` answers |
| `RT_DEV_GAMEPORT` | the gameport at 201h: a read count per axis after the trigger, FFh with no joystick | 201h stops |
| `RT_GAMEPORT_ABSENT` | excludes `RT_DEV_GAMEPORT`: no joystick fitted, 201h reads FFh (the axes never time out) and its trigger is ignored | 201h stops (or `RT_DEV_GAMEPORT`) |
| `RT_DEV_DAC` | the DAC's ports 3C7h-3C9h (`video.c`) and the input status at 3DAh (`plat_vga_status`) | they stop: INT 10h's DAC calls only |
| `RT_DAC_READS` | *with RT_DEV_DAC*: the DAC's reads, 3C7h's read index and 3C9h | the reads stop |
| `RT_DAC_WORD_OUT` | *needs RT_DEV_DAC*: a word written to 3C8h (`out dx, ax`): the index, then AH as the first component at 3C9h | the word stops |
| `RT_DAC_CHANGES` | *with RT_DEV_DAC*: a 3C9h write marks the DAC changed only when it changes the entry, so a rewritten palette neither rebuilds the platform's palette nor presents an unflipped screen | every write marks it |
| `RT_GAMEPORT_TICKED` | *needs RT_DEV_GAMEPORT*: a game counting with IF set and checking its tick: reads numbered (`rt_joystick_reads`), the read numbered `rt_joystick_tick_read` calls `plat_joystick_tick` | no numbering |
| `RT_FRAME_MOUSE_POLL` | INT 33h AX=3 ends a frame | no frame end at the poll |
| `RT_FRAME_CRTC_START` | a CRTC start write (a page flip) presents at once | the start only stored |
| `RT_VIDEO_PLANAR` | the planar VGA behind A0000h (`vga.c`; the translator's VGA device sites, `rt_ega_*`) | chained mode 13h in guest RAM: the graphics stores mark rows (`rt_vram_mark`), only the 32-pixel groups whose pixels changed since the last present are presented; the frame is VGA memory from byte CRTC start × 4 on, wrapping at 64 KiB (a start change shows every row at the next present; stores to window bytes FA00h-FFFFh are not marked, so a row showing them changes only with the start; `RT_CRTC_START_PLATFORM` below hands the start to the platform instead) |
| `RT_POINTER_SPRITE` | the hardware-sprite pointer (`pointer.c`, `rt_hle_pointer_tracked`, the translator's pointer annotation) | no guest pointer |
| `RT_DEV_VGA` | the VGA's registers (`vga.c`: the whitelist below, the CRTC start); needed by `RT_VIDEO_PLANAR` and `RT_FRAME_CRTC_START` | a VGA register port stops; `vga.c` compiles to nothing |
| `RT_DEV_EGA` | the EGA's mode 0Eh for a game's EGA version (`ega.c`: the planes, the sequencer and graphics controller; `rt_ega` set by the platform; `plat_present_ega`, `plat_palette_ega`; INT 33h positions without a cell; the mode set's DAC and attribute palette, AX=1002h, the present of page 0's marked bytes; the pointer's hires pixels); excludes `RT_DEV_VGA`, *needs RT_PRESENT_PATCH* (a port links `vga.c` or `ega.c`) | no EGA; `ega.c` compiles to nothing |
| `RT_PRESENT_WINDOW` | chained mode 13h presented from guest memory itself: the changed 32-pixel groups found against a copy, the window passed to `plat_present` (the platform converts from it), the pointer masked into guest memory and put back (`rt_pointer_unmask`); excludes `RT_VIDEO_PLANAR` | from the persistent guest-order frame |
| `RT_PRESENT_PATCH` | chained mode 13h presented from guest memory itself: the marked rows as they are (no compare, no copy), the view passed to `plat_present` with the masked pointer's box as a guest-order patch (`struct plat_patch`, a fourth argument; `rt_pointer_patch`); for a game that redraws most of the screen each frame, where the compare finds nearly every group changed. The view is byte-reversed: the shared Kalms adapter `KalmsC2PRectReversed.s` converts it directly, its output the normal kernel's bit for bit ([Kalms adapter](../kalms-c2p/README.md)). With `RT_PRESENT_PATCH_COMPARE 1` (a `port_config.h` constant, default 0; excludes `RT_POINTER_SPRITE`) mode 13h's marked groups are compared with a shadow of the view in its own order, no swap, and only the changed ones presented: for a game that rewrites unchanged pixels each frame (measure both). Excludes `RT_VIDEO_PLANAR` and `RT_PRESENT_WINDOW` | the frame or window above |
| `RT_PALETTE_ROWS` | a palette change (INT 10h AX=1012h, AX=1002h in mode 0Eh, the mode set) presents the rows stored before it first (`rt_palette_rows`), as a VGA shows video memory at a DAC change | the rows wait for the frame boundary, the palette shows at once |
| `RT_FRAME_DRAWN` | a mouse poll ends a frame only after a publication since the previous poll: a poll with nothing drawn returns at once and starts no field | every capped poll waits for a new field |
| `RT_VIDEO_IO_FLUSH` | `rt_video_flush` outside the replay: before the platform's field task stops (an I/O window) the DAC and the displayed page's changed groups are presented | only the replay flushes |
| `RT_VIDEO_QUERIES` | the launch's text-mode DAC (`rt_video_init`) and the BIOS queries AH=1Ah, AX=1009h (`RT_PORT_DATA_VIDEO`) and AX=1015h | the queries stop |
| `RT_VIDEO_CHAR_READ` | INT 10h AH=08h in text mode (the blank 0720h; text memory is not modelled) | unsupported |
| `RT_VIDEO_CURSOR_READ` | INT 10h AH=03h: DX the cursor of page BH (0450h), CX the shape (0460h), from the BIOS data area; a mode set leaves 0,0 and 0607h. Text output (AH=09h, the console) does not move it, so it matches the reference only where nothing printed moved the cursor, or it was homed | unsupported |
| `RT_VIDEO_ALT_SELECT` | INT 10h AH=12h BL=10h (the EGA information) | unsupported |
| `RT_IRQ_COUNTED` | the counted IRQ0 tick ring (`rt_irq_post`, `rt_irq_more`): a run of ticks during a long service takes two entries | the platform appends to `rt_irq_ring`, a full ring overwrites |
| `RT_DSP_OWED` | IRQ 7 counts the DSP block ends it owes (`rt_irq7_line`, the PIC's mask, 22Eh acknowledging, D0h halting a block, 226h, the block's rate from 40h) | one block at a time, its end stopping it |
| `RT_KEY_DRAIN_GUARD` | the production keyboard drain leaves keys to a program's own INT 09h (IRQ 1 delivers them) | the drain takes them |
| `RT_KEY_READS` | the guest's key reads: INT 16h AH=00h/01h (DOSBox-X's enhanced-key filter) and a console read that waits for a key (`rt_key_wait`) | INT 16h AH=02h only; a console read with no key buffered stops |
| `RT_KEY_IDLE` | *needs RT_KEY_READS*: the wait as DOS's idle loop (`rt_entry.s` `rt_idle`, the `RT_IDLE_*` measurement), AH=00h only after a key is buffered, AH=01h with IF set, `rt_key_polls` counting the polls | the older wait: production takes the platform's keys with IF set, a sync build stops, AH=00h waits through it |
| `RT_KEY_WAITS` | *needs RT_KEY_IDLE*: `rt_key_waits` counts console reads that waited for a key (a platform's key script paces on them) | no count |
| `RT_KEY_INT15` | the BIOS INT 09h as DOSBox-X's: each scan byte (an E0 event two) through INT 15h AH=4Fh, a guest keyboard intercept run there (`rt_key_hook`); `rt_keyboard_irq` and `rt_keyboard_drain` take the interrupted CS:IP | one call per event, no intercept, no CS:IP |
| `RT_MOUSE_SET_POSITION` | INT 33h AX=4: the position set, clamped to the range | AX=4 unsupported |
| `RT_MOUSE_SCALE` | AX=0Bh's motion scaled to `RT_MOUSE_FRAME_MS` of game time when the platform sets `rt_mouse_scale` | as counted |
| `RT_BENCH` | the frame bench (`rt_bench`, `rt_bench_watch`: `machine.c`, `ports.c`'s PIT reload, `rt_entry.s`; `RT_BENCH_*`) | no bench |
| `RT_PUSH_FRAME_SPAN` | a machine service's interrupt frame stored as one span when SP does not wrap (faster) | three word stores |
| `RT_INT67_FAST` | *needs RT_EMS and RT_KEY_INT15*: INT 67h with the reference driver's vector takes `rt_entry.s`'s short path (`rt_int67_c`: AX, BX and DX reloaded; `port_entry.i` `PORT_INT67_VECTOR`) | through `rt_int_c` |
| `RT_EMS_GUARDS` | *needs RT_EMS*: the lazy EMS frame and the translator's guards (ES, and DS in listed code; `ems.c`, `RT_EMS_STORE_PAGES`) | the frame checked at segment loads |
| `RT_EMS_MAP_COPY` | *needs RT_EMS and RT_EMS_STORE_PAGES, excludes RT_EMS_GUARDS*: a mapped page copied into the frame at its map and back out at its remap; the runtime's accessors check nothing | the frame checked at segment loads (or the guards) |
| `RT_EMS_V4_CALLS` | *needs RT_EMS*: INT 67h AH=50h (map several) and AH=53h (handle names) | they stop |
| `RT_EMS_MERGED_ALIASES` | *needs RT_EMS_GUARDS*: a page mapped at two frame pages is one memory, its live copies merged against the store at every map call (a byte written differently through two stops); a map writes a live page back at once, an EMS call at interrupt level stops (IRQ0's handler holds only the guard caches: `rt_ems_cache_hold`), an allocation that meets a page outside the store stops (`RT_EMS_PAGES` may exceed 256); no `rt_ems_sync` | two copies of an aliased page, owed write-backs, the interrupt hold (`rt_ems_irq_enter`/`leave`) |
| `RT_EMS_SAVE_MAP` | *excludes RT_EMS_MAP_COPY*: INT 67h AH=46h (version) and AH=47h/48h (the frame mappings saved and restored) | they stop |
| `RT_EMS_HANDLE_PAGES` | INT 67h AH=4Ch: a handle's page count | it stops |
| `RT_OPL_CAPTURE` | an OPL data write while `rt_sfx_capturing` goes to the port's `rt_sfx_write` (an effect capture that runs the game's driver) | no capture |
| `RT_DOS_DEVICE_REFS` | a close of a device handle counts down `RT_DOS_DEVICE_REFS_AT_START` and answers AL = the count before it (below 0 stops) | the close fails (error 6) |
| `RT_DOS_STAMP_SP` | a file's time stamp leaves PSP:2Eh at its nested frame's SP, as DOSBox-X's own AH=2Ah/2Ch calls | PSP:2Eh as the call saved it |
| `RT_DOS_DOT_PATHS` | *needs RT_DOS_CURRENT_DIR*: "." and ".." path components resolved (".." above the game directory stops) | either stops |
| `RT_DOS_READ_WORDS` | AH=3Fh stores the read bytes reversed four at a time (faster) | byte by byte |
| `RT_DOS_FIND_DIRS` | AH=4Eh/4Fh find directories (`plat_file_info`'s `attr`) for a search that asks for them | every match is a file |
| `RT_DOS_GAME_DIR` | the platform's file root is the game directory `C:\RT_PORT_DIR` (AH=3Bh; `RT_DOS_CURRENT_DIR`); another drive and an absolute path outside it stop; needed by `RT_DOS_CURRENT_DIR` and `RT_DOS_GET_DIR` | the drive and leading separators dropped, a path relative to the file root; AH=3Bh unsupported |
| `RT_DOS_CURRENT_DIR` | *needs RT_DOS_GAME_DIR*: a current directory (AH=3Bh to a directory with files, AH=47h answers it); "." or ".." components stop (or `RT_DOS_DOT_PATHS`) | the game directory always current: AH=3Bh only to it (else unsupported), AH=47h its name; components not checked; an absolute path's directory letters compared with bit 5 clear (a game directory of letters) |
| `RT_DOS_RESIZE_JOIN` | AH=4Ah also grows the block into a free last block after it; PSP:2 (the memory top) stays, as DOSBox-X's `DOS_ResizeMemory` | only the last block shrinks; the PSP's memory top follows it |
| `RT_DOS_GET_DTA` | AH=2Fh: the DTA in ES:BX | unsupported |
| `RT_DOS_BREAK_FLAG` | AH=33h AL=00h/01h: the Ctrl-Break flag (off at boot) | unsupported |
| `RT_DOS_EMM_INFO` | *with RT_DOS_EMM_DEVICE*: EMMXXXX0 found by its name in any directory; IOCTL 4400h on it answers C080h, 4401h-4406h unsupported | only the whole path EMMXXXX0; its handle serves 4407h and the close alone (anything else stops) |
| `RT_DOS_STATUS_FILES` | IOCTL 4407h (output status) of a file handle answers ready (AL=FFh), of no file error 6 | only EMMXXXX0's |
| `RT_DOS_EMM_HOLDS_SFT` | an open EMMXXXX0 holds its SFT entry (a file opened meanwhile takes another) | its entry counts as free |
| `RT_DOS_DIR_ENTRIES` | *excludes RT_DOS_FIND_DIRS*: AH=4Eh/4Fh find directories as DOSBox: the platform marks them (`plat_dir_names`' trailing `/`, `plat_file_info` answers 1), every search has "." and ".." (the game directory is a subdirectory), directories sort first and are found for a search with attribute 10h | every match is a file (or `RT_DOS_FIND_DIRS`) |
| `RT_DOS_LOAD_OVERLAY` | AX=4B03h loads the driver the build translated (the generated program's `driver_name`, at `driver_segment`) as DOSBox-X's overlay load; another file or segment stops | AH=4Bh unsupported |
| `RT_DOS_GET_DATE` | AH=2Ah: the cached calendar, AL the day of the week | unsupported |
| `RT_DOS_FREE_OWNED` | *needs RT_DOS_FREE_MEM*: AH=49h of a block the program does not own stops; the MCB is read at ES - 1 wherever ES lies | a segment at or below the first MCB is error 9; any owner's block freed |
| `RT_DOS_SELECT_DRIVE` | AH=0Eh: C: selected again (AL = 26 drives); another drive unsupported | unsupported |
| `RT_DOS_DRIVE_SDA` | *with RT_DOS_GET_DRIVE*: AH=19h reads the SDA's current drive | AH=19h answers C: |
| `RT_DOS_RAW_INPUT` | AH=07h, read as AH=08h | unsupported |
| `RT_STATICS_ALIGNED` | the runtime's statics of 4 bytes or more long-aligned (`runtime.h` `RT_ALIGNED`: m68k GCC aligns 32-bit data to 2, and a misaligned longword costs the 68020 a second bus cycle) | GCC's alignment |
| `RT_COMMAND_TAIL` | the launch passes arguments: the PSP's command tail is the port's `command_tail` (`RT_PORT_DATA_MACHINE`), adjusted at start by `RT_COMMAND_TAIL_HOOK`; FCBs 1 and 2 hold its first two arguments | an empty tail, blank FCBs |
| `RT_EXEC_WHOLE_PAGES` | the EXEC loads the MZ's whole pages, as DOSBox-X (the last-page count not applied: the bytes after the load module to the page's end are in RAM); the file must run to its last page's end: one that ends at the header's module length (its last page short) stops on a short read | the load module's exact size |
| `RT_EXEC_BUFFERED` | the EXEC reads the executable in two reads when a buffer for it is free (a platform read may be an OS switch, as under WHDLoad): the header, then the rest of the header and the image; without the buffer the image whole and the relocations in blocks of 64 | one read per relocation |
| `RT_EXEC_EXEPACK` | the root is an EXEPACK'd MZ (16- or 18-byte header): after the load the EXEC unpacks it natively (the fill and copy commands, the packed relocations), leaves the stub at the load segment plus `dest_len` as the stub leaves itself and enters at the real CS:IP with the stub's exit registers and FLAGS; the timing-dependent interrupt frame bytes below the stub's stack are not reproduced (a lockstep compare masks them); another header stops | the root entered at the MZ header's CS:IP |
| `RT_BIOS_DATA` | the BIOS data area from the port's `bda[]`, the shift state at 0417h too (00h unless listed) | only the text mode 3 and its 80 columns (449h, 44Ah), and NumLock on (0417h = 20h) |
| `RT_BIOS_CONFIG` | INT 15h AH=C0h with the port's `config_table` at `RT_BIOS_CONFIG_SEG`:0, and the model byte `RT_BIOS_MODEL` | INT 15h unsupported, no modelled byte in F000h |
| `RT_INT1A_TICKS` | INT 1Ah AH=00h: the BIOS tick count, the midnight flag read and cleared | unsupported |
| `RT_KEY_DRAIN_FIRST` | the production keyboard drain at a service's INT runs before its frame is pushed, and not inside a hardware interrupt's handler | after the frame (and the bench), whenever IF is set |
| `RT_IRQ_HOLD` | `rt_irq_hold`, which generated code sets around an instruction that meets handler-written memory in more than one access (the translator's interrupt-footprint proof), holds the tick | no such hold (a translation that emits none) |
| `RT_OVERLAYS_PLINK` | PLINK overlays (the translator's `overlays=plink`): a dispatch row's overlay is resident when its record at `overlay_table` (in the load module: `RT_OVERLAY_RECORD_BYTES` each, `RT_OVERLAY_RESIDENT`) says so | stub-managed overlays: `overlay_stubs`, `overlay_count`; a CS no static row has is the buffer segment in a stub's word 10h |
| `RT_FAR_RETURN_REDIRECT` | a far return to another site than its call's continues there through the far rows (an overlay manager redirects returns into an overlay), and a software interrupt's handler may return elsewhere | either stops (`rt_ret_mismatch_c`) |
| `RT_VRAM_STRAY_AT` | a video memory store outside a driver call names its generated code (`rt_vram_stray`'s offset from `rt_vram_mark`) | the stop has no site |
| `RT_SHORT_BRANCHES` | `rt_entry.s`'s branch to the effect capture encoded short (`bne.s`: the same behaviour, two bytes less) | a word branch |
| `RT_GUEST_VECTOR_TOP` | a vector is the guest's when it points between its PSP and `RT_TOP_SEG` (blocks it allocates and a driver it loads there included) | below the PSP's memory top (PSP:2) |
| `RT_ASYNC_HANDLER_TABLE` | the asynchronous IRQ0 runs only the INT 08h handler the generated program names (`irq0_async_handler`: the translator's `async_handler_table`, the handler its footprint proof covers; only the lineage_b emitter writes it, so a port needs `emit` in its `lineage_b` variant, or the link fails on an undefined `irq0_async_handler`); a tick for another guest handler waits for a poll point and is delivered there as any guest vector | any guest INT 08h handler runs asynchronously |
| `RT_IRQ0_BIOS_TICK` | `rt_irq0_bios_tick` for the platform's tick: with IVT 08h the reference BIOS's, the tick and the ticks posted before it counted at once under `rt_irq0_ready`'s conditions, as DOS counts them (a platform that calls it posts only the ticks it declines) | no such entry: every tick is posted |
| `RT_IRQ_POST_RAISES` | *needs RT_IRQ_COUNTED*: `rt_irq_post` raises the interrupt itself (`RT_RAISE_IRQ`) | the platform raises it after the post |
| `RT_SMC_WINDOW` | the self-modified code's cell caches dropped only for a segment in the generated program's window `smc_seg_lo`..`smc_seg_limit` (the translator's `smc_window`; only the lineage_b emitter writes `smc_seg_lo`, so a port needs `emit` in its `lineage_b` variant, or the link fails on an undefined `smc_seg_lo`) | every segment below `smc_seg_limit` |
| `RT_VRAM_WINDOW` | excludes `RT_VRAM_STRAY_AT` and `RT_VIDEO_PLANAR`: video stores marked through any segment whose 64 KiB window meets the frame (the translator's `vram_window`): `rt_vram_mark` takes the segment's distance from A0000h in a0, `rt_vram_mark_short` a 1- or 2-byte store's fast path, `rt_vram_ds` the DS or SS fallback that marks the whole frame (`video.c` `rt_vram_ds_on`, `rt_vram_ds_falls`); no driver call needed. *Needs RT_FRAME_MOUSE_POLL, RT_DEV_DAC, RT_PRESENT_WINDOW; excludes RT_POINTER_SPRITE, RT_FRAME_DRAWN, RT_FRAME_CRTC_START, RT_FRAME_UNFLIPPED_FIELDS, RT_PALETTE_ROWS*: `video.c`'s frames are the marked rows (`rt_video_publish` stops; no `rt_frame_cap`): the poll presents them if a blank is due, a blank if the poll's frame is ready or the game does not poll, else the DAC alone; the window present passes the marked rows as they are (no compare), the whole frame while DS or SS is at it; the DAC (ports, INT 10h block sets, the mode set) reaches the platform at the next present or blank; `rt_video_flush` (`RT_VIDEO_IO_FLUSH`) presents the rows or the DAC, in the replay too | a graphics driver's stores to A000h only; one outside its call stops; frames are its publications |

`RT_OPL_BASE` (`port.h`) is the OPL2's index port, 388h or 228h. `RT_FRAME_UNFLIPPED_FIELDS`
(a number) is the fields after a publication before a screen drawn without a flip (a fade)
is presented as it stands.

**The frame boundary** is the port's choice among: the graphics stores' publication at the
return of the outermost driver call or of the game's per-frame call (the translator's
`VRAM_MODULES` and its annotated frame calls bracket them with `rt_vdrv_depth` and
`rt_vdrv_return`); the mouse poll; the CRTC start. Stores to A000h outside such a call stop
(`rt_vram_stray`). With chained video and a frame built in conventional memory and copied
to A000h, the copy routine's module is the one in `VRAM_MODULES`.

**The VGA register whitelist** (`vga.c`, *with RT_DEV_VGA*): `RT_VGA_SEQ_MEMORY_OK(v)`,
`RT_VGA_GC_MODE_OK(v)`, `RT_VGA_GC_MISC_OK(v)`, `RT_VGA_CRTC_MAX_SCAN_OK(v)`,
`RT_VGA_CRTC_UNDERLINE_OK(v)`, `RT_VGA_CRTC_MODE_OK(v)`: each true for the values the game
writes; any other value stops. Chained video also stops on a memory mode without chain 4.

### Tuning (measured)

| Name | Meaning |
|---|---|
| `RT_BENCH_FRAME_TICKS`, `RT_BENCH_FRAME_SERVICES`, `RT_BENCH_POLLS`, `RT_BENCH_SPIN`, `RT_BENCH_WATCH` | *with RT_BENCH*: the frame bench (`runtime.h`) |
| `RT_MOUSE_FRAME_MS`, `RT_MOUSE_POINTER_FIELDS` | `rt_mouse_scale`'s frame time; the fields after a shown pointer with motion unscaled |
| `RT_POINTER_TRANSPARENT`, `RT_POINTER_FILL`, `RT_POINTER_X_LIMIT`, `RT_POINTER_Y_LIMIT` | *with RT_POINTER_SPRITE*: the guest pointer's transparent and fill colours, its tracker's motion clamps |

### Audio (`audio/`)

| Name | Meaning |
|---|---|
| `FM_EFFECT_TICK_NUM`, `FM_EFFECT_TICK_DEN` | output samples per tick of the game's sound driver, a fraction (`fm_paula.h`) |
| `FM_EFFECT_TAIL_TICKS` | the release tail after an effect's last write, in ticks |
| `FM_EFFECT_TICK_HZ` | the driver's tick rate (a double), for the envelopes' steps |
| `FM_EFFECT_FIXES` | option: 1 the effect render fixes (envelopes to the tick's middle and slow ones at the chip's timer, feedback at the chip's rate, per-tick tremolo and vibrato, the mix shifted by the channels written, the fade over a short tail, rounding; `FM_EFFECT_VERSION` 3), also `port_entry.i`'s macro for `fm_effect_run.s`; 0 the older render |
| `FM_STATICS_ALIGNED` | option: 1 the FM renderer's tables long-aligned |
| `FM_LEVEL_SHIFT` | the FM loops' output level: a voice's samples shifted right by it (5 full scale; 6 is 6 dB lower, below a speech channel) |
| `FM_RESERVE_SLOTS` | option: 1 `fm_field`'s mute mask reserves Paula voice v (v < 3) for a sample whenever it mutes one of OPL channels 3v..3v+2 (a driver whose effect slot v owns them); 0 the channels in bits 0-8 and the voices by `FM_RESERVE(v)` |
| `FILE_BUFFER_BYTES` | the read-ahead buffer per file handle (`file_buffer.h`); may be overridden with `-D` |
| `FILE_BUFFER_EOF_STOP` | option: 1 a fill stops at the end a short raw read found (no further raw read: another I/O window for 0 bytes), and a failed direct read leaves no end mark; 0 the older fill |
| `FM_LOOP_INDEX` | option: 1 `fm_paula.c`'s loop cache found through a hashed index of its keys (a bucket per key hash, the slots chained), 256 slots, a slot per pool page; 0 64 slots, a scan of every slot per lookup. Prefer 1: at 64 slots loops are evicted while their keys recur, and the renders were about twice as many on five games' music |
| `FM_EFFECT_ATTACK_END` | option (with `FM_EFFECT_FIXES`): 1 an effect's attack that ends within a tick's envelope step starts a slow decay at the chip's timer from 0, not decayed twice over the tick |
| `FM_EFFECT_SHORT_FADE` | option (with `FM_EFFECT_FIXES`): 1 a render that fell silent less than the fade's length before its end fades over what it has; 0 it is kept as rendered, the example's. Choose by the game's effect check: on one game 1 ended an effect while Nuked still sounded (its tail 34 dB under the peak) |
| `FM_EFFECT_CHIP_NUM`, `FM_EFFECT_CHIP_DEN` | optional: the chip samples per tick reduced (default 3 × `FM_EFFECT_TICK_NUM` / `FM_EFFECT_TICK_DEN`); an even numerator takes the tick's middle as tick × NUM + NUM / 2 |
| `FM_RHYTHM` | optional, default 0: 1 plays the OPL's rhythm-mode drums (BDh bit 5, `fm_drum_kit` and `tools/fm-drum-kit` below) for a game whose songs use them; 0 leaves them out of `fm_field` (about 350 68020 cycles a field less), channels 6-8 melodic whatever BDh says. Check a game's OPL traces for BDh writes with bit 5 set |
| `FM_DRUM_LEVEL_SHIFT` | optional, default 0: the rhythm drums' samples (a strike's, the kit's, drums struck together) shifted right by it as rendered, after their soft clip: 1 is 6 dB lower, as `FM_LEVEL_SHIFT` 6 is for the loops, and drums struck together then sum without clipping. The volume is unchanged |
| `FM_FIELD_LFO` | optional, default 1: `fm_field` applies the chip's LFOs at the field's middle (BDh's depths): the tremolo on the level of an operator with AM, the vibrato on the carrier's F-number (the loop's period). Against Nuked OPL the attacks' error went from 4.56 to 4.35 dB on a song with shallow LFOs on most notes, 8.5 to 7.8 dB on one with deep ones, unchanged on one using them little; 0 the levels and pitches without them |
| `SB_QUEUE` | option: 1 `sb_play.c` queues a block that comes at the same rate while one plays and latches it behind the last chunk (no restart); 0 a block replaces the playing one at once |
| `FILE_BUFFER_RELEASE` | option: 1 `file_buffer_release`: a handle's buffer synced and freed before a large allocation (the next fill allocates it again) |

`fm_field` takes `rt_opl_keyon` (`FM_KEYS` counts: the channels', and in rhythm mode the drums'
from BDh writes); a voice with `channel` `FM_DRUMS` plays the drums struck together as one
sample, once (its loop silent after the sound, the voice silenced before it would wrap), at
`rt_opl_keyon_at[FM_DRUMS]`'s tick like a channel's key-on. A copy of the counts takes all
`FM_KEYS` of them.

A game with rhythm-mode drums (`FM_RHYTHM` 1) renders its drum kit at startup: `tools/fm-drum-kit` replays OPL
traces of its songs (the DOS reference's `opl.csv`, `DOSREF_OPL=1`, one per song) through the
re-hoster and writes the drum sounds their strikes play as a C header (`NAME`, `NAME_COUNT`,
`NAME_BYTES`, the samples' store). The header is made from the game's music: generate it in the
build from the traces, never commit it. After each `fm_init` the platform calls
`fm_drum_kit(NAME, NAME_COUNT, store, NAME_BYTES)` with `store` in Chip RAM; a strike then plays
the kit's sample without a render. `fm_drum_misses` counts strikes of sounds the kit lacks, and
`fm_drum_renders` those of them rendered at the strike. A miss plays the kit's sound of the same
drum; a render happens when the kit has none of that drum (a slow 68020's render stalls the field
task for several fields). A few misses are normal (below); a render, or many misses, is a song
the traces missed: add its trace. The tool replays each trace at eight field phases: a strike whose
patch writes straddle the field's register copy plays a sound only some phases see.

`tools/fm-render` plays an `opl.csv` through the re-hoster and a modelled Paula into a WAV on
the host, on the Amiga's timeline (the game's timer, `-t` its rate; the field task `-g` ms after
the vertical blank): through `paula_out.c` at a delay (`-d`, steps `-s`), or as a port's own
backend did (`-l N`: a key-on's restart N ticks after its tick), and from another audio directory
(`-a`, a port's older copy), for a port's before and after. The WAV is made from the game's
music: keep it in the port's ignored `tmp/`.

`tools/fm-check` is the re-hoster's gate against Nuked OPL on a trace (`-k` the pinned DOSBox-X
checkout's `src/hardware`): per field, each voice's level within 3 dB of the channels it plays
(`fm_layers`: a unison group's members summed in power) on 95% of fields, its pitch within 10
cents on 99% of the checks (a channel the chip itself plays aperiodic left out). A port's own
checker comparing a voice with one channel fails unison voices by design: use this one.
AmigaXDev's `scripts/test_fm_oracles.py` checks the re-hoster's internals against independent
oracles (exact loop samples from the OPL ROMs' closed forms, synthesis phase, envelope
resolution, allocation contracts, loop-cache placement, low-note rate and NTSC), each with
planted defects; a port needs no copies of those unit tests.

A port with a runtime of its own vendors only this directory, at `src/audio/`, with
`python3 -m amigaxdev.dosaudio sync|verify` (as `amigaxdev.dosrt` does the whole tree; `dosrt sync`
refuses a `src/runtime/` the port wrote itself, as it refuses any destination with files and no
`VENDOR`), and gives
it a `port_config.h` holding the audio options above; the audio uses nothing else of the runtime.
Its runtime provides what `paula_out.c`'s calls take: an IRQ0 delivery count (`rt_irq0_runs`, and
for `po_tick` that count plus the ticks posted not yet delivered) and
per key-on source the count at its last key-on edge (`rt_opl_keyon_at`), and `FM_KEYS` key-on
counts with the rhythm drums' (a runtime that never sees rhythm mode may count only the channels'
but must pass `FM_KEYS` bytes).

`fm_field` takes the key-on edges once per field, so a platform that restarts every voice at
the field's start plays a driver's faster timer (a beat every 29 or 30 ticks of 145.6 Hz)
on field boundaries: beats of 10 or 11 fields, 20 ms of onset jitter. `rt_opl_keyon_at[ch]`
(`runtime.h`) holds `rt_irq0_runs` at channel ch's last key-on edge, and a platform whose
guest IRQ0 comes from its own timer interrupt (a CIA timer at the programmed rate) can start
the restart from the tick a fixed time after the key-on's. A runtime of its own records its
count of posted IRQ0 periods, whatever it calls it, at the point where it counts the edge.

#### Shared Paula backend (`audio/paula_out.c`)

`audio/paula_out.c` (`paula_out.h`) is the Paula backend that does this, and plays the rest of
the commands to match: every command plays a fixed number of fields after the field that made
it, so starts, steps, envelopes and key-offs keep one latency and notes keep their lengths. A
field's commands take effect at the vertical blank `delay` + 1 after the field task that made
them; a key-on's restart at its tick's time plus `delay` + 1.5 fields, from the first tick less
than half a tick before it (with a slow timer the tick nearest, so starts keep the timer's
rhythm when the latency is not a whole number of ticks) or other interrupt at or after it, in
one DMA-off wait for the restarts of that interrupt (Paula
idles only at a period's end: a busy wait of up to some 16 lines, at the interrupt's level).
A key-on's time is the tick its delivery was owed at (each tick's entry records `rt_irq0_owed()`,
the deliveries run and those posted not yet taken, and the beam's time), so a tick a service held
and the next tick ran starts its notes on the beat, not a tick late (a game polling a BIOS
service in a busy loop has most of its ticks held).
A restart without a key-on edge (a voice moved to another channel) or older than the ticks kept
starts at its field's vertical blank; one past its time when it comes starts at the next
interrupt, counted late; a newer command for the voice waits for a restart still waiting, and
the restart starts with the newest. With `fm_steps` the re-hoster's steps (`fm_voice.step`)
play a quarter field apart, from a restart's start or a command's vertical blank (the last one
held). Pass `steps` 0: performance comes first. Steps make the attacks' timbre smoother, but
at about twice the loop renders (each field's step loops capped at 4), on a 68030 two to three
times the field's audio work (some 4-13% of the frame); 1 stays available for a port that
has measured the headroom and its owner chose them. Voices the platform lends to samples (its effect player, `sb_play.c`) bypass the delay:
their commands take effect at the next vertical blank, and the FM commands made while a voice
was lent never play on it. The platform keeps the sample players, Chip RAM and the interrupts:

- `po_init(regs, silence, delay, steps)` before `fm_init` (it sets `fm_steps`, and `fm_keep`
  to `delay` + 1 so a loop outlives the fields it still plays in); `plat_paula_dma` and
  `plat_paula_wait` (a DMACON write, a wait in raster lines) are the platform's.
- `po_start()` / `po_stop()` when the platform takes Paula and gives it back.
- `po_field(v, lent, keyon, keyon_at)` after `fm_field` and the sample players, with the
  field's copies of `rt_opl_keyon` and `rt_opl_keyon_at`; `po_vblank()` at each vertical
  blank; `po_step(line)` from any other interrupt; all three with the tick held off. A
  vertical-blank or copper interrupt (level 3) runs below a level-6 CIA tick, so it masks the
  tick (`Disable()` or INTENA) around `po_vblank` and `po_step`, as the field task does around
  `po_field`.
- `po_tick(rt_irq0_owed(), line)` at each tick's entry, before that tick's IRQ0 delivery or post
  (a runtime of its own: its deliveries run plus its ticks posted not yet delivered); `line`
  is the beam's (VPOSR's V8 with VHPOSR's line), read as one longword at `0xdff004` (`>> 8 & 511`): two word reads with only VHPOSR read again when VPOSR changed keep the old V8, and give line 256 for line 0 at the field's end, a tick 256 lines ahead.
- `po_stats`: restarts on their time and the latest one came after it (lines), late, untimed,
  steps, and fields whose commands came after their vertical blank.

The delay must cover the lag from a key-on to the field task that sees it, measured (the field's
work runs late on a slow CPU): starts whose time has passed are late, and with `delay` 0 a
field task that finishes past the field's middle makes them late. Where `fm_field` runs from
the first poll point after the vertical blank (`rt_video_refresh`), main-thread work gives the
lag a long tail (one port: most within 7 ticks of 291.3 Hz, some past 63; another at 256 Hz on
a 68030: about 90% within 31 ms, about 95% within 39 ms): take the bulk and bound the check at
the measured ratio. Measure the delay under WHDLoad on the release's CPU, not only from a direct
start: one port's delay 0 was 2.5% late started directly and 12% under WHDLoad on a 68030
(delay 1: 0 and 0.3%). The restarts' timing, and the steps, need an interrupt at least every
quarter field: the game's timer, or `po_step` from a timer of the platform's own where the
game's is slower. That holds with steps 0 too: a restart's time (its tick plus `delay` + 1.5
fields) falls between a slow timer's ticks (one port at 65 Hz measured timed starts up to 180
lines late without them, 0 with `po_step` at the field's quarters). Check it with
`po_stats` against plants that start every note at the vertical blank, one field early, and
never (the host test `paulaout` catches the backend's own). `keyon_at` all `0xffffffff` makes
every restart untimed (it starts at its field's vertical blank): `key_time` compares the
delivery counts signed, and no kept tick is older than -1.

A port moving to this backend from its own drops its restart code: the DMA-off write, the wait
for Paula to idle (a VHPOSR poll) and the DMA-on write are `plat_paula_dma` and
`plat_paula_wait`, and an audit of them (a count, a timestamp) belongs there.

`amigaxdev.dosrt sync` keeps the files' executable mode, so a vendored tree's `tools/fm-render`,
`fm-check` and `fm-drum-kit` run directly (a tree synced before needs a sync again, or `bash`);
a port vendoring only `audio/` runs them from `~/.local/share/amiga/dos-runtime/tools`.

### The port's own declarations

`port_config.h` also declares the port data the runtime or the platform reads, such as a
high-level entry's switch (`extern uint8_t ...;`).

## `port_data.c`

Included by the modules at their place (`#define RT_PORT_DATA_<MODULE>`, then
`#include "port_data.c"`), so each table stays in its module's translation unit and order.
Compiled on its own it is empty. Every section is required (it may be empty).

| Section | Tables |
|---|---|
| `RT_PORT_DATA_MACHINE` (`machine.c`) | `static const char environment[]`: the strings, an empty one, the count word, the program path (and any residue); `static const struct { uint8_t vector; uint16_t seg, off; } vectors[]`: every non-null vector at the entry; `static const struct { uint16_t at; uint8_t n; uint8_t bytes[N]; } bda[]` (*with RT_BIOS_DATA*): the BDA's non-zero runs (N the longest); `static const uint8_t config_table[]` (*with RT_BIOS_CONFIG*): INT 15h AH=C0h's table; `static char command_tail[]` (*with RT_COMMAND_TAIL*, first): the launch's command tail, a space then single-character arguments one space apart, no CR |
| `RT_PORT_DATA_PORTS` (`ports.c`) | the high-level entries' switches, if any (may be empty) |
| `RT_PORT_DATA_PIT` (`ports.c`, after the PIT's state) | what `RT_PIT_LATCH_COUNT` uses, if anything (may be empty) |
| `RT_PORT_DATA_DSP` (`ports.c`, *with RT_DSP_CARD*) | `static const uint8_t e2_answer[N][2]`: per DSP E2h call in turn, the argument the driver sends and the byte the reference card writes by DMA (another argument, or a further call, stops) |
| `RT_PORT_DATA_VIDEO` (`video.c`) | `static uint8_t attr_palette[17]`: the attribute controller's palette registers and overscan at the launch (AX=1009h) |

## `port_entry.i`

Included first by `rt_entry.s`; only macros, so no symbol is created and the object keeps
its symbol order.

| Name | Meaning |
|---|---|
| `RT_EMS`, `RT_DEV_OPL_TIMERS`, `RT_DEV_DSP`, `RT_IRQ1_GUEST`, `RT_OPL_ADLIB`, `RT_VIDEO_PLANAR`, `RT_POINTER_SPRITE`, `RT_INT67_FAST`, `RT_EMS_GUARDS`, `RT_EMS_MAP_COPY`, `RT_OPL_CAPTURE`, `RT_DEV_EGA`, `RT_KEY_IDLE`, `RT_KEY_INT15`, `RT_FAR_RETURN_REDIRECT`, `RT_VRAM_STRAY_AT`, `RT_SHORT_BRANCHES`, `RT_BENCH`, `RT_DSP_CARD`, `RT_EMS_MERGED_ALIASES`, `RT_SMC_WINDOW`, `RT_VRAM_WINDOW`, `FM_EFFECT_FIXES` | an empty macro for each option that is 1 in `port_config.h`, tested with `ifmacrod` (`FM_EFFECT_FIXES` by `audio/fm_effect_run.s`); `python3 -m amigaxdev.dosrt lint PROJECT [--port DIR]` checks that the two agree |
| `RT_REPLAY` | an empty macro in the replay build |
| `PORT_IRQ_STACK` | defines the equates `IRQ_SS` and `IRQ_SP` (= `RT_IRQ_SS`, `RT_IRQ_SP`) |
| `PORT_HLE_XDEF`, `PORT_HLE_XREF`, `PORT_HLE_CODE` | the high-level entries (`rt_hle_<service>`): their `xdef`s, the port data they `xref`, their code; may be empty |
| `PORT_HLE_LATE_XDEF`, `PORT_HLE_EARLY_CODE` | optional: high-level entries' `xdef`s after the runtime's dispatch entries' (`rt_stop_unknown`), and their code right after `rt_fault` (a port whose symbol order has them there) |
| `PORT_HLE_CALL_XDEF`, `PORT_HLE_CALL_CODE` | optional: entries that run C around the guest state (the guest registers saved and restored), expanded after the pointer's |
| `PORT_ENTRY_TAIL` | optional: the port's native routines (sources it includes, with their own `xdef`s) after every runtime entry, in the generated code's ABI |
| `PORT_INT67_VECTOR` | *with RT_INT67_FAST*: the comparison of IVT 67h (`-$19F(a6)`) with the reference driver's vector (`cmpi.l`), for the short path |

## Hooks: the platform and the generated program

`platform.h` declares the platform (each port's host harness and Amiga layer). Beyond the
common core (files, calendar, timer rate, present, palette, service, log, exit), a part is
needed only with its option:

| Function | Needed with |
|---|---|
| `plat_make_dir` | `RT_DOS_MAKE_DIR` |
| `plat_pit_count` | any PIT latch read; with `RT_PIT_UNLATCHED` any PIT counter read |
| `plat_dsp_status` | `RT_DEV_DSP` or `RT_DEV_OPL_TIMERS` (the status port's timing) |
| `plat_sb_block`, `plat_sb_halt` | `RT_DEV_DSP` without `RT_DSP_CARD` |
| `plat_sb_block` (answering whether the block before it was dropped unposted), `plat_sb_pause`, `plat_sb_irq` | `RT_DSP_CARD` |
| `plat_joystick_tick` | `RT_GAMEPORT_TICKED`: a validation run posts IRQ0 (`rt_irq_post(8)`, `RT_RAISE_IRQ`) at the read the reference took it in and sets the next `rt_joystick_tick_read`; a free run leaves it 0 |
| `plat_mouse` | INT 33h |

Optional C hooks, defined in `port_config.h` (`port.h` gives the defaults):

| Macro | Meaning | Default |
|---|---|---|
| `RT_FILE_READ_HOOK(p, n)` | sees every block the runtime reads from the game's files (the executable's header, image and relocations, INT 21h AH=3Fh), in file order, before it reaches guest memory | nothing |
| `RT_PIT_LATCH_COUNT(ch)` | a latched PIT count; with `RT_PIT_UNLATCHED` also the count an unlatched read takes its byte from | `plat_pit_count(ch)` |
| `RT_COMMAND_TAIL_HOOK(t)` | *with RT_COMMAND_TAIL*: adjusts the port's `command_tail` `t` at start, before the PSP takes it (arguments from the platform's choices) | nothing |
| `RT_OVERLAY_RECORD_BYTES`, `RT_OVERLAY_RESIDENT(a)` | *with RT_OVERLAYS_PLINK*: the overlay records' size, and the resident flag of the record at linear `a` | 16 bytes; `rd16(a) & 8000h` (the flags word's bit 15) |
| `RT_OPL_STATUS_LOW` | *with RT_DEV_OPL_TIMERS*: the status port's low bits under the timer flags, as the reference's chip reads | `06h` (an OPL2); `00h` for an OPL3 |
| `RT_CRTC_START_PLATFORM` | 1, *needs RT_DEV_VGA; excludes RT_VIDEO_PLANAR, RT_PRESENT_WINDOW, RT_VRAM_WINDOW*: chained mode 13h's CRTC start shown by the platform. The frame (with `RT_PRESENT_PATCH` the view) stays VGA memory from byte 0; a start change marks no row but makes a present due, which calls `plat_crtc_start(start)` (`platform.h`) before its `plat_present`, then with no rectangles if no row changed; a start set back to the presented one before a present passes nothing. The platform shows the picture from byte start × 4 (for whole rows: from row start × 4 / 320, the display that many rows shorter) and stops by name on a start it cannot show. For a scroll or shake by whole rows, which would otherwise reconvert every row at each step | 0: the frame shifted to start × 4 (`RT_VIDEO_PLANAR`'s row above) |

`platform.h` includes `port.h`: with `RT_DOS_FIND_DIRS`, `plat_file_info` has an `attr`
field; with `RT_DOS_DIR_ENTRIES`, `plat_dir_names` ends a directory's name with `/` and
`plat_file_info` answers 1 for a directory.

The generated program gives `dispatch_table`, `dispatch_count`, `load_segment`,
`overlay_count` and `overlay_stubs` (with `RT_OVERLAYS_PLINK` `overlay_table` instead),
`smc_lo`, `smc_hi`, `smc_expose`, `smc_seg_limit` (with `RT_SMC_WINDOW` also `smc_seg_lo`, from the lineage_b emitter only),
with `RT_POINTER_SPRITE` `pointer_guest`, with `RT_DOS_LOAD_OVERLAY` `driver_name` and
`driver_segment`, and with `RT_ASYNC_HANDLER_TABLE` `irq0_async_handler` (CS, IP; the lineage_b emitter only).

### Guest calls from a port's code

A port's code may run a translated guest routine and get control back (drawing extra
frames between a game's own passes, say) through the translator's `guest-calls.csv`: each
row's entry `gc_NAME` runs the call at its site as the site runs it. There are two ways in:

- From C with `rt_r` and the state block current (an entry of `PORT_HLE_CALL_CODE`, which
  saves the guest registers into `rt_r`): `rt_call_guest(gc_NAME)` (`runtime.h`). The
  callee runs on the guest registers `rt_r` holds. Afterwards `rt_r` and the state block
  (flags, segments, IF) are as they were, its memory stores stay, and `G_IRQ` is re-armed
  from what is posted (`G_IF && rt_irq_pending`, as after a handler), so a tick posted in
  the call is not lost. Not with `RT_EMS_GUARDS` or `RT_EMS_MERGED_ALIASES` (the
  translator refuses the rows under `ems="es-guard"`); with another EMS model the
  caller's segments' pages are mapped again (`rt_ems_segments`).
- From assembly in the generated-code ABI (a `kind` `hook` service, guest registers live):
  `jsr gc_NAME`. It clobbers d6 and d7 and returns the callee's guest registers, with
  segment bases matching the state block's segments. The caller saves what it keeps: d0-d5
  and a1-a5, and the state block's 16 bytes (`1(a6)`..`16(a6)`, as `rt_irq_async` does). It
  then re-arms `G_IRQ` as `rt_call_guest` does, and saves `rt_r` if C reads it afterwards:
  any service the callee reaches overwrites it.

The rules for either way:

- **The callee's inputs.** It runs on the registers it is given, not the site's: each
  register it reads (DS, ES, BP, SI) must hold what the site gives it. Of the flags it
  leaves, only those live at the site's return are kept.
- **Stack.** The entry pushes the site's return (CS first for a far form) at SS:SP, so the
  guest stack below SP must be free. The callee's native frames add to the hook's 68k
  stack depth, one per guest call level plus the services it reaches.
- **Interrupts.** With `rt_irq_mask` at 0 (a hook that holds no service mask), ticks run in
  the call as in any generated code. Asynchronous IRQ0 saves and restores around it
  (`rt_irq_interrupt`); a sync build takes ticks at the callee's poll points, on the guest
  stack below SP. The callee is main code whose accesses the footprint proof covers as at
  its site, and the host IRQ monitor needs nothing more. But a handler run in the call sees
  what the hook wrote: an input the hook changed that a handler reads (an
  `irq-footprint.csv` row) needs ticks held across the call (`rt_irq_mask`), or must not be
  changed. A sync build that takes a tick in the call runs the handler where the reference
  never did, so a lockstep against a reference without the calls holds ticks across them.
- **Resume.** No resume is saved while a call runs (`rt_guest_calls`).
- **Under `ems="es-guard"`** the rows are refused; a port that calls a guest routine far
  itself pushes, as the return CS:IP its own code catches, a real return site of a root
  call in the program's code. A sentinel elsewhere (in the IRQ stack's segment, say) can
  reach code that inspects return addresses: an overlay manager's return stub took one for
  an overlay return, and then stopped on a trace flag its POPF or IRET set.

A behaviour the tree does not model stops (`rt_stop`, `rt_unsupported`): the port's
reference had an answer the runtime cannot give, which is a finding for this tree.
