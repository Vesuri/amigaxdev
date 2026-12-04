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

### The reference machine at the entry (measured)

| Name | Meaning |
|---|---|
| `RT_ENV_SEG`, `RT_ENV_PARAS` | the environment block and its MCB's size; that MCB is the first DOS gives programs (the chain starts there) |
| `RT_TOP_SEG` | the first segment past DOS memory (the PSP's memory top, the last MCB's end) |
| `RT_PARENT_PSP` | the shell's PSP |
| `RT_PSP_INT22_SEG`, `RT_PSP_INT22_OFF` | the PSP's terminate address |
| `RT_PSP_INT23_OFF`, `RT_PSP_INT24_OFF` | the PSP's Ctrl-Break and critical-error handlers, in the shell's segment |
| `RT_PSP_SAVED_SP`, `RT_PSP_SAVED_SS` | the shell's SS:SP in the PSP |
| `RT_EXEC_BP`, `RT_EXEC_FLAGS` | the EXEC register state the MZ header does not give |
| `RT_DOS_SDA` | the swappable data area (INT 21h AH=34h's): the current drive, DTA and PSP live there |
| `RT_MEDIA_SEG`, `RT_MEDIA_OFF`, `RT_MEDIA_BYTE` | drive C:'s media descriptor (AH=1Bh's DS:BX) |
| `RT_DRIVE_CLUSTER_SECTORS`, `RT_DRIVE_SECTOR_BYTES`, `RT_DRIVE_CLUSTERS` | drive C:'s allocation answers (AH=1Bh, AH=36h) |
| `RT_DRIVE_FREE_CLUSTERS` | *with RT_DOS_DISK_FREE*: AH=36h's free clusters |
| `RT_BIOS_MODEL` | the model byte at F000:FFFE |
| `RT_BIOS_CONFIG_SEG` | INT 15h AH=C0h's table segment (offset 0) |
| `RT_BIOS_INT08_SEG`, `RT_BIOS_INT08_OFF` | the BIOS IRQ0 handler: a game's chain to it (`jmp far` or `pushf; call far`) ticks the BIOS count once and returns |
| `RT_BIOS_INT15_OFF` | the BIOS INT 15h in F000h, for a keyboard intercept's chain |
| `RT_BIOS_INT09_INT15` | the BIOS INT 09h's return address from its INT 15h |
| `RT_BIOS_INT74_SEG`, `RT_BIOS_INT74_OFF` | the BIOS mouse IRQ 12 handler |
| `RT_EMS_DRIVER_SEG` | *with RT_EMS*: the EMS driver's segment (its name EMMXXXX0 at 000Ah) |
| `RT_IDLE_SEG`, `RT_IDLE_OFF`, `RT_IDLE_DEPTH`, `RT_IDLE_INT28_IP` | DOS's console idle wait as the reference interrupts it (`input.c` rt_key_wait) |
| `RT_IRQ_SS`, `RT_IRQ_SP` | the private guest stack of interrupt handlers: backed, outside the compared RAM, unused by the reference (also `port_entry.i` `PORT_IRQ_STACK`) |
| `RT_PIC_MASK` | the master PIC's mask |
| `RT_PIC_MASK2` | *with RT_DEV_SLAVE_PIC*: the slave PIC's mask |

### Build variants

| Name | Meaning |
|---|---|
| `RT_SYNC` | defined for sync builds (host lockstep, replay, bench): interrupts only at poll points, no production keyboard drain, no ROM noise. The port maps its own build symbol to it |
| `RT_REPLAY` | defined for the diagnostic replay image (`video.c` rt_video_flush presents at once) |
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
| `RT_DOS_GET_DIR` | AH=47h: `RT_PORT_DIR` and the current subdirectory | unsupported |
| `RT_DOS_FREE_MEM` | AH=49h: the block at ES freed, as DOSBox-X (no merge; AH=48h merges free neighbours); error 9 without a valid MCB | unsupported |
| `RT_DOS_EMM_DEVICE` | *needs RT_EMS*: EMMXXXX0 opens as a file (open, IOCTL 4400h/4407h, close) | a plain file name |
| `RT_DEV_KBC` | the keyboard controller at 60h/64h: the latched byte, the LED command (EDh and its byte, each answered FAh) | 60h/64h stop |
| `RT_IRQ1_GUEST` | *needs RT_DEV_KBC*: IRQ 1 to the program's own INT 09h, the event's byte latched in 60h first | the BIOS INT 09h takes every key |
| `RT_DEV_PORT61` | port 61h: the acknowledge pulse (bit 7), bits 4-5 as written, bit 5 read set; the speaker bits (0, 1) stop | 61h stops |
| `RT_DEV_SLAVE_PIC` | the slave PIC's mask at A1h, a change stops | A1h stops |
| `RT_PIT_LATCH_ANY` | counter latch reads of channels 0-2 (`plat_pit_count(ch)`) | a latch of channel 1 or 2 stops |
| `RT_OPL_ADLIB` | the OPL2 at the AdLib's 388h/389h | at the Sound Blaster's 228h/229h |
| `RT_DEV_OPL_TIMERS` | the OPL2 timers (register 4) and the status port at `RT_OPL_BASE` | the status port stops |
| `RT_DEV_DSP` | the Sound Blaster DSP at 22xh, 8237 channel 1, IRQ 7 | 22xh and the DMA ports stop |
| `RT_DEV_GAMEPORT` | the gameport at 201h: a read count per axis after the trigger, FFh with no joystick | 201h stops |
| `RT_GAMEPORT_TICKED` | *needs RT_DEV_GAMEPORT*: a game counting with IF set and checking its tick: reads numbered (`rt_joystick_reads`), the read numbered `rt_joystick_tick_read` calls `plat_joystick_tick` | no numbering |
| `RT_FRAME_MOUSE_POLL` | INT 33h AX=3 ends a frame | no frame end at the poll |
| `RT_FRAME_CRTC_START` | a CRTC start write (a page flip) presents at once | the start only stored |
| `RT_VIDEO_PLANAR` | the planar VGA behind A0000h (`vga.c`; the translator's VGA device sites, `rt_ega_*`) | chained mode 13h in guest RAM: the graphics stores mark rows (`rt_vram_mark`), only the 32-pixel groups whose pixels changed since the last present are presented; a CRTC start other than 0 stops |
| `RT_POINTER_SPRITE` | the hardware-sprite pointer (`pointer.c`, `rt_hle_pointer_tracked`, the translator's pointer annotation) | no guest pointer |

`RT_OPL_BASE` (`port.h`) is the OPL2's index port, 388h or 228h. `RT_FRAME_UNFLIPPED_FIELDS`
(a number) is the fields after a publication before a screen drawn without a flip (a fade)
is presented as it stands.

**The frame boundary** is the port's choice among: the graphics stores' publication at the
return of the outermost driver call or of the game's per-frame call (the translator's
`VRAM_MODULES` and its annotated frame calls bracket them with `rt_vdrv_depth` and
`rt_vdrv_return`); the mouse poll; the CRTC start. Stores to A000h outside such a call stop
(`rt_vram_stray`). With chained video and a frame built in conventional memory and copied
to A000h, the copy routine's module is the one in `VRAM_MODULES`.

**The VGA register whitelist** (`vga.c`): `RT_VGA_SEQ_MEMORY_OK(v)`,
`RT_VGA_GC_MODE_OK(v)`, `RT_VGA_GC_MISC_OK(v)`, `RT_VGA_CRTC_MAX_SCAN_OK(v)`,
`RT_VGA_CRTC_UNDERLINE_OK(v)`, `RT_VGA_CRTC_MODE_OK(v)`: each true for the values the game
writes; any other value stops. Chained video also stops on a memory mode without chain 4.

### Tuning (measured)

| Name | Meaning |
|---|---|
| `RT_BENCH_FRAME_TICKS`, `RT_BENCH_FRAME_SERVICES`, `RT_BENCH_POLLS`, `RT_BENCH_SPIN`, `RT_BENCH_WATCH` | the frame bench (`runtime.h`) |
| `RT_MOUSE_FRAME_MS`, `RT_MOUSE_POINTER_FIELDS` | `rt_mouse_scale`'s frame time; the fields after a shown pointer with motion unscaled |
| `RT_POINTER_TRANSPARENT`, `RT_POINTER_FILL`, `RT_POINTER_X_LIMIT`, `RT_POINTER_Y_LIMIT` | *with RT_POINTER_SPRITE*: the guest pointer's transparent and fill colours, its tracker's motion clamps |

### Audio (`audio/`)

| Name | Meaning |
|---|---|
| `FM_EFFECT_TICK_NUM`, `FM_EFFECT_TICK_DEN` | output samples per tick of the game's sound driver, a fraction (`fm_paula.h`) |
| `FM_EFFECT_TAIL_TICKS` | the release tail after an effect's last write, in ticks |
| `FILE_BUFFER_BYTES` | the read-ahead buffer per file handle (`file_buffer.h`); may be overridden with `-D` |

### The port's own declarations

`port_config.h` also declares the port data the runtime or the platform reads, such as a
high-level entry's switch (`extern uint8_t ...;`).

## `port_data.c`

Included by the modules at their place (`#define RT_PORT_DATA_<MODULE>`, then
`#include "port_data.c"`), so each table stays in its module's translation unit and order.
Compiled on its own it is empty. All three sections are required.

| Section | Tables |
|---|---|
| `RT_PORT_DATA_MACHINE` (`machine.c`) | `static const char environment[]`: the strings, an empty one, the count word, the program path (and any residue); `static const struct { uint8_t vector; uint16_t seg, off; } vectors[]`: every non-null vector at the entry; `static const struct { uint16_t at; uint8_t n; uint8_t bytes[5]; } bda[]`: the BDA's non-zero runs; `static const uint8_t config_table[]`: INT 15h AH=C0h's table |
| `RT_PORT_DATA_PORTS` (`ports.c`) | the high-level entries' switches, if any (may be empty) |
| `RT_PORT_DATA_VIDEO` (`video.c`) | `static uint8_t attr_palette[17]`: the attribute controller's palette registers and overscan at the launch (AX=1009h) |

## `port_entry.i`

Included first by `rt_entry.s`; only macros, so no symbol is created and the object keeps
its symbol order.

| Name | Meaning |
|---|---|
| `RT_EMS`, `RT_DEV_OPL_TIMERS`, `RT_DEV_DSP`, `RT_IRQ1_GUEST`, `RT_OPL_ADLIB`, `RT_VIDEO_PLANAR`, `RT_POINTER_SPRITE` | an empty macro for each option that is 1 in `port_config.h`, tested with `ifmacrod`; `scripts/lint_dos_runtime.py --port DIR` checks that the two agree |
| `RT_REPLAY` | an empty macro in the replay build |
| `PORT_IRQ_STACK` | defines the equates `IRQ_SS` and `IRQ_SP` (= `RT_IRQ_SS`, `RT_IRQ_SP`) |
| `PORT_HLE_XDEF`, `PORT_HLE_XREF`, `PORT_HLE_CODE` | the high-level entries (`rt_hle_<service>`): their `xdef`s, the port data they `xref`, their code; may be empty |

## Hooks: the platform and the generated program

`platform.h` declares the platform (each port's host harness and Amiga layer). Beyond the
common core (files, calendar, timer rate, present, palette, service, log, exit), a part is
needed only with its option:

| Function | Needed with |
|---|---|
| `plat_make_dir` | `RT_DOS_MAKE_DIR` |
| `plat_pit_count` | any PIT latch read |
| `plat_dsp_status` | `RT_DEV_DSP` or `RT_DEV_OPL_TIMERS` (the status port's timing) |
| `plat_sb_block`, `plat_sb_halt` | `RT_DEV_DSP` |
| `plat_joystick_tick` | `RT_GAMEPORT_TICKED`: a validation run posts IRQ0 (`rt_irq_post(8)`, `RT_RAISE_IRQ`) at the read the reference took it in and sets the next `rt_joystick_tick_read`; a free run leaves it 0 |
| `plat_mouse` | INT 33h |

The generated program gives `dispatch_table`, `dispatch_count`, `load_segment`,
`overlay_count`, `overlay_stubs`, `smc_lo`, `smc_hi`, `smc_expose`, and with
`RT_POINTER_SPRITE` `pointer_guest`.

A behaviour the tree does not model stops (`rt_stop`, `rt_unsupported`): the port's
reference had an answer the runtime cannot give, which is a finding for this tree.
