/* The port interface: what the runtime takes from the port that vendors it. The tree holds
 * no game fact; a port gives them in its src/port/:
 *
 * - port_config.h (included here): the options, the sizes, the names and the reference
 *   machine's constants, as macros; the declarations of the port's own data the runtime or
 *   its platform layer reads (high-level entries' switches).
 * - port_data.c: the reference's snapshots as tables, in sections the runtime modules
 *   include at their place (#define RT_PORT_DATA_<MODULE>, then #include "port_data.c"), so
 *   each table stays in its module's translation unit and order. Compiled on its own it is
 *   empty.
 * - port_entry.i: the assembler side for rt_entry.s: the options it needs as empty macros
 *   (tested with ifmacrod), the private IRQ stack, and the high-level entries as the macros
 *   PORT_HLE_XDEF, PORT_HLE_XREF and PORT_HLE_CODE, expanded where the tree's own entries
 *   are declared and defined; optionally PORT_HLE_CALL_XDEF and PORT_HLE_CALL_CODE, entries
 *   that run C around the guest state, expanded after the pointer's; with RT_INT67_FAST
 *   PORT_INT67_VECTOR, the comparison of IVT 67h (-$19F(a6)) with the reference driver's
 *   vector (cmpi.l). Only macros: a symbol defined there would change the object.
 *
 * Every name below is required: a missing one fails the build here, never a silent default;
 * the optional hooks say what their absence means.
 * A hook the port leaves off stops at run time (rt_unsupported or rt_stop), as the reference
 * surface would have no answer for it. The interface grows only through the contract doc. */
#ifndef RT_PORT_H
#define RT_PORT_H

#include "port_config.h"

/* -- names ------------------------------------------------------------------------------
 * RT_PORT_TAG       the log tag: RT_PORT_TAG "_STOP ...", RT_PORT_TAG "_EXIT" lines
 * RT_PORT_EXE       the executable EXECed at start, 8.3 upper case, in the game directory
 * RT_PORT_DIR       the game directory on drive C: (its root), upper case: the launch path
 *                   is C:\RT_PORT_DIR\RT_PORT_EXE
 * RT_PORT_MCB_NAME  the 8 bytes of the program's MCB name (NUL-padded string literal) */
#if !defined(RT_PORT_TAG) || !defined(RT_PORT_EXE) || !defined(RT_PORT_DIR) || !defined(RT_PORT_MCB_NAME)
#error "port_config.h: RT_PORT_TAG, RT_PORT_EXE, RT_PORT_DIR and RT_PORT_MCB_NAME are required"
#endif

/* -- sizes ------------------------------------------------------------------------------
 * RT_GUEST_BYTES  guest RAM (1 MiB, + the HMA with A20 on)
 * RT_EMS          1: the EMS 4.0 driver (ems.c, INT 67h, the frame at E000h); 0: none (no
 *                 driver, INT 67h unsupported, guest accesses unchecked)
 * RT_EMS_STORE_PAGES  with RT_EMS_GUARDS: the store's pages (the first logical pages the
 *                 game maps; mapping another stops)
 * RT_EMS_PAGES    with RT_EMS: EMS logical pages (16 KiB), the reference's free count at
 *                 the entry */
#if !defined(RT_GUEST_BYTES) || !defined(RT_EMS)
#error "port_config.h: RT_GUEST_BYTES and RT_EMS are required"
#endif
#if RT_EMS && (!defined(RT_EMS_PAGES) || !defined(RT_EMS_DRIVER_SEG))
#error "RT_EMS needs RT_EMS_PAGES and RT_EMS_DRIVER_SEG"
#endif

/* -- the reference machine at the entry (MEASURED by the port in its reference) ---------
 * RT_ENV_SEG, RT_ENV_PARAS      the environment block and its MCB's size; its MCB is the
 *                               first one DOS gives programs
 * RT_TOP_SEG                    the first segment past DOS memory
 * RT_PARENT_PSP                 the shell's PSP
 * RT_PSP_INT22_SEG, _OFF        the PSP's terminate address
 * RT_PSP_INT23_OFF, _INT24_OFF  the PSP's Ctrl-Break and critical-error handlers (in the
 *                               shell's segment)
 * RT_PSP_SAVED_SP, _SS          the shell's SS:SP in the PSP
 * RT_EXEC_BP, RT_EXEC_FLAGS     the EXEC register state not given by the MZ header
 * RT_DOS_SDA                    the DOS swappable data area (INT 21h AH=34h's)
 * RT_MEDIA_SEG, _OFF, _BYTE     drive C:'s media descriptor (INT 21h AH=1Bh's DS:BX)
 * RT_DRIVE_CLUSTER_SECTORS, RT_DRIVE_SECTOR_BYTES, RT_DRIVE_CLUSTERS
 *                               drive C:'s allocation answers (AH=1Bh, AH=36h)
 * RT_BIOS_MODEL                 the BIOS model byte at F000:FFFE
 * RT_BIOS_CONFIG_SEG            INT 15h AH=C0h's configuration table segment (offset 0)
 * RT_BIOS_INT08_SEG, _OFF       the BIOS IRQ0 handler (its vector)
 * RT_BIOS_INT15_OFF             the BIOS INT 15h at F000h (its vector)
 * RT_BIOS_INT09_INT15           the BIOS INT 09h's return address from its INT 15h
 * RT_BIOS_INT74_SEG, _OFF       the BIOS mouse IRQ 12 handler (its vector)
 * RT_EMS_DRIVER_SEG             with RT_EMS: the EMS driver's segment (its name at
 *                               offset 0Ah)
 * RT_IDLE_SEG, _OFF, _DEPTH, RT_IDLE_INT28_IP
 *                               DOS's console idle wait (input.c rt_key_wait)
 * RT_IRQ_SS, RT_IRQ_SP          the private guest stack of interrupt handlers (also in
 *                               port_entry.i as IRQ_SS, IRQ_SP)
 * RT_PIC_MASK                   the master PIC's mask
 * RT_UMB_MCB_OWNER, _PARAS, _NAME  optional: the MCB at RT_TOP_SEG linking to upper
 *                               memory (none when RT_UMB_MCB_NAME is undefined) */
#if !defined(RT_ENV_SEG) || !defined(RT_ENV_PARAS) || !defined(RT_TOP_SEG) || \
    !defined(RT_PARENT_PSP) || !defined(RT_PSP_INT22_SEG) || \
    !defined(RT_PSP_INT22_OFF) || !defined(RT_PSP_INT23_OFF) || \
    !defined(RT_PSP_INT24_OFF) || !defined(RT_PSP_SAVED_SP) || \
    !defined(RT_PSP_SAVED_SS) || !defined(RT_EXEC_BP) || \
    !defined(RT_EXEC_FLAGS) || !defined(RT_DOS_SDA) || \
    !defined(RT_MEDIA_SEG) || !defined(RT_MEDIA_OFF) || \
    !defined(RT_MEDIA_BYTE) || !defined(RT_DRIVE_CLUSTER_SECTORS) || \
    !defined(RT_DRIVE_SECTOR_BYTES) || !defined(RT_DRIVE_CLUSTERS) || \
    !defined(RT_BIOS_MODEL) || !defined(RT_BIOS_CONFIG_SEG) || \
    !defined(RT_BIOS_INT08_SEG) || !defined(RT_BIOS_INT08_OFF) || \
    !defined(RT_BIOS_INT15_OFF) || \
    !defined(RT_BIOS_INT09_INT15) || !defined(RT_BIOS_INT74_SEG) || \
    !defined(RT_BIOS_INT74_OFF) || \
    !defined(RT_IDLE_SEG) || !defined(RT_IDLE_OFF) || \
    !defined(RT_IDLE_DEPTH) || !defined(RT_IDLE_INT28_IP) || \
    !defined(RT_IRQ_SS) || !defined(RT_IRQ_SP) || !defined(RT_PIC_MASK)
#error "port_config.h: a reference machine constant is missing (port.h lists them)"
#endif

/* -- port_data.c sections ---------------------------------------------------------------
 * RT_PORT_DATA_MACHINE (machine.c):
 *   static const char environment[]   the environment block: the strings, an empty one,
 *                                     the count word and the program path (and any residue
 *                                     the reference leaves after it)
 *   static const struct { uint8_t vector; uint16_t seg, off; } vectors[]
 *                                     every non-null interrupt vector at the entry
 *   static const struct { uint16_t at; uint8_t n; uint8_t bytes[N]; } bda[]
 *                                     the BIOS data area's non-zero runs at the entry (N:
 *                                     the longest run)
 *   static const uint8_t config_table[]  INT 15h AH=C0h's table (at RT_BIOS_CONFIG_SEG:0)
 * RT_PORT_DATA_PORTS (ports.c): the port's high-level entries' switches, if any
 * RT_PORT_DATA_PIT (ports.c, after the PIT's state): what RT_PIT_LATCH_COUNT uses, if
 *   anything
 * RT_PORT_DATA_VIDEO (video.c):
 *   static uint8_t attr_palette[17]   the attribute controller's palette registers and
 *                                     overscan at the launch (AX=1009h) */

/* -- options (each 0 or 1; an unselected one compiles to nothing) ------------------------
 * RT_SYNC                defined by the port for sync builds (lockstep, replay, bench):
 *                        interrupts at poll points only, no production keyboard drain
 * RT_REPLAY              defined for the diagnostic replay image (video.c rt_video_flush)
 * RT_BIOS_ROM_NOISE_SEED defined: production fills F000h with seeded xorshift32 noise
 *                        before the modelled BIOS bytes (a driver that samples ROM bytes)
 * RT_INT02_IRET          INT 02h is DOS's IRET (a keyboard handler raises it)
 * RT_INT20_EXIT          INT 20h terminates as INT 21h AX=4C00h
 * RT_DOS_GET_DRIVE       INT 21h AH=19h (the current drive, C:)
 * RT_DOS_WRITE_STRING    INT 21h AH=09h
 * RT_DOS_DISK_FREE       INT 21h AH=36h (RT_DRIVE_FREE_CLUSTERS)
 * RT_DOS_MAKE_DIR        INT 21h AH=39h (platform plat_make_dir)
 * RT_DOS_GET_DIR         INT 21h AH=47h
 * RT_DOS_FREE_MEM        INT 21h AH=49h (the block at ES freed, as DOSBox-X: no merge)
 * RT_DOS_EMM_DEVICE      the EMS driver's device EMMXXXX0 opens as a file (open, IOCTL
 *                        4400h and 4407h, close; needs RT_EMS)
 * RT_DEV_KBC             the keyboard controller at 60h/64h (LED command, the latched byte)
 * RT_IRQ1_GUEST          IRQ 1 to the program's own INT 09h through the controller (needs
 *                        RT_DEV_KBC); otherwise the BIOS INT 09h takes every key
 * RT_DEV_PORT61          port 61h (acknowledge pulse; the speaker gate stops)
 * RT_DEV_SLAVE_PIC       the slave PIC's mask at A1h (RT_PIC_MASK2; a change stops)
 * RT_PIT_LATCH_ANY       counter latch reads on PIT channels 0-2 (otherwise channel 0 only;
 *                        a latch of another stops)
 * RT_OPL_ADLIB           the OPL2 at the AdLib's 388h/389h (otherwise the Sound Blaster's
 *                        228h/229h); RT_OPL_BASE is the index port
 * RT_DEV_OPL_TIMERS      the OPL2 timers and the status port (RT_OPL_BASE)
 * RT_DEV_DSP             the Sound Blaster DSP at 22xh, 8237 channel 1, IRQ 7
 * RT_DEV_GAMEPORT        the gameport at 201h (otherwise 201h stops)
 * RT_GAMEPORT_TICKED     a game counting 201h reads with IF set (needs RT_DEV_GAMEPORT):
 *                        every read is numbered (rt_joystick_reads, from 1), and the read
 *                        numbered rt_joystick_tick_read calls plat_joystick_tick, where a
 *                        validation run delivers IRQ0 at the read the reference took it in
 * RT_FRAME_MOUSE_POLL    the frame and present policy: INT 33h AX=3 ends a frame
 * RT_FRAME_CRTC_START    a CRTC start address write presents the page at once
 * RT_FRAME_UNFLIPPED_FIELDS  fields after a driver-call publication before a screen drawn
 *                        without a page flip is presented as it stands
 * RT_VIDEO_PLANAR        1: the planar VGA model behind A0000h (vga.c; the translator's VGA
 *                        device sites); 0: chained mode 13h in guest RAM, the changed rows
 *                        from the graphics stores' marks (rt_vram_mark) and only the
 *                        32-pixel groups whose pixels changed presented
 * RT_POINTER_SPRITE      the hardware-sprite pointer (pointer.c, rt_hle_pointer_tracked)
 * RT_DEV_VGA             the VGA's registers (vga.c: the whitelist, the CRTC start; needed
 *                        by RT_VIDEO_PLANAR); otherwise a VGA register port stops
 * RT_PRESENT_WINDOW      chained mode 13h presented from guest memory itself: the changed
 *                        32-pixel groups found against a copy, the window passed to
 *                        plat_present (the platform converts from it), the pointer masked
 *                        into guest memory and put back (rt_pointer_unmask); otherwise
 *                        from the persistent guest-order frame
 * RT_FRAME_DRAWN         a mouse poll ends a frame only after a publication since the
 *                        previous poll: a poll with nothing drawn returns at once
 *                        (rt_frame_cap) and starts no field
 * RT_VIDEO_IO_FLUSH      rt_video_flush outside the replay: before a platform's field task
 *                        stops (an I/O window), the DAC and the displayed page's changed
 *                        groups are presented
 * RT_VIDEO_QUERIES       the launch's text mode DAC (rt_video_init) and the BIOS queries
 *                        AH=1Ah, AX=1009h (RT_PORT_DATA_VIDEO) and AX=1015h
 * RT_IRQ_COUNTED         the counted IRQ0 tick ring (rt_irq_post, rt_irq_more): a run of
 *                        ticks during a long service takes two entries; otherwise the
 *                        platform appends to rt_irq_ring and a full ring overwrites
 * RT_DSP_OWED            IRQ 7 counts the DSP block ends it owes (rt_irq7_line, the PIC's
 *                        mask, 22Eh acknowledging, D0h halting a block, 226h, the block's
 *                        rate from 40h); otherwise one block at a time, its end stopping it
 * RT_KEY_DRAIN_GUARD     the production keyboard drain leaves keys to a program's own INT
 *                        09h handler (IRQ 1 delivers them)
 * RT_KEY_WAITS           rt_key_waits counts console reads that waited for a key (a
 *                        platform's key script paces on them)
 * RT_PUSH_FRAME_SPAN     a machine service's interrupt frame stored as one span when SP
 *                        does not wrap
 * RT_INT67_FAST          INT 67h with the reference's driver vector takes rt_entry.s's
 *                        short path (rt_int67_c: AX, BX and DX reloaded); needs RT_EMS and
 *                        port_entry.i's PORT_INT67_VECTOR
 * RT_EMS_GUARDS          the EMS model with the lazy frame and the translator's guards (ES,
 *                        and DS in listed code; ems.c; RT_EMS_STORE_PAGES); otherwise the
 *                        frame checked at segment loads; needs RT_EMS
 * RT_EMS_V4_CALLS        INT 67h AH=50h (map several) and AH=53h (handle names)
 * RT_OPL_CAPTURE         an OPL data write while rt_sfx_capturing goes to the port's
 *                        rt_sfx_write (a port's effect capture runs its game's driver)
 * RT_DOS_DEVICE_REFS     a close of a device handle (AUX, CON, PRN) counts down the
 *                        reference's counts RT_DOS_DEVICE_REFS_AT_START ({AUX, CON, PRN})
 *                        and answers AL = the count before it; otherwise it fails
 * RT_DOS_STAMP_SP        a file's time stamp stores the nested frame's SS:SP at PSP:2Eh, as
 *                        DOSBox-X's own INT 21h AH=2Ah/2Ch calls leave it
 * RT_DOS_DOT_PATHS       "." and ".." path components resolved (".." above the game
 *                        directory stops); otherwise either stops
 * RT_DOS_READ_WORDS      AH=3Fh stores the read bytes reversed four at a time
 * RT_DOS_FIND_DIRS       AH=4Eh/4Fh find directories (platform.h plat_file_info's attr)
 *                        for a search that asks for them; otherwise every match is a file
 * RT_EMS, RT_DEV_OPL_TIMERS, RT_DEV_DSP, RT_IRQ1_GUEST, RT_OPL_ADLIB, RT_VIDEO_PLANAR,
 * RT_POINTER_SPRITE, RT_INT67_FAST, RT_EMS_GUARDS and RT_OPL_CAPTURE are also
 * port_entry.i's macros when 1 (rt_entry.s cannot read this header): the two must agree
 * (scripts/lint_dos_runtime.py --port checks them).
 * The VGA register whitelist (vga.c, with RT_DEV_VGA): RT_VGA_SEQ_MEMORY_OK(v), RT_VGA_GC_MODE_OK(v),
 *   RT_VGA_GC_MISC_OK(v), RT_VGA_CRTC_MAX_SCAN_OK(v), RT_VGA_CRTC_UNDERLINE_OK(v),
 *   RT_VGA_CRTC_MODE_OK(v): the values the game writes; any other write stops. */
#if !defined(RT_INT02_IRET) || !defined(RT_DOS_WRITE_STRING) || !defined(RT_DOS_DISK_FREE) || \
    !defined(RT_DOS_MAKE_DIR) || !defined(RT_DOS_GET_DIR) || !defined(RT_DOS_EMM_DEVICE) || \
    !defined(RT_DEV_KBC) || !defined(RT_IRQ1_GUEST) || !defined(RT_DEV_PORT61) || \
    !defined(RT_DEV_SLAVE_PIC) || !defined(RT_DEV_OPL_TIMERS) || !defined(RT_DEV_DSP) || \
    !defined(RT_DEV_GAMEPORT) || !defined(RT_FRAME_MOUSE_POLL) || !defined(RT_FRAME_CRTC_START) || \
    !defined(RT_FRAME_UNFLIPPED_FIELDS) || !defined(RT_VIDEO_PLANAR) || !defined(RT_POINTER_SPRITE) || \
    !defined(RT_INT20_EXIT) || !defined(RT_DOS_GET_DRIVE) || !defined(RT_DOS_FREE_MEM) || \
    !defined(RT_PIT_LATCH_ANY) || !defined(RT_OPL_ADLIB) || !defined(RT_GAMEPORT_TICKED) || \
    !defined(RT_DEV_VGA) || !defined(RT_PRESENT_WINDOW) || !defined(RT_FRAME_DRAWN) || \
    !defined(RT_VIDEO_IO_FLUSH) || !defined(RT_VIDEO_QUERIES) || !defined(RT_IRQ_COUNTED) || \
    !defined(RT_DSP_OWED) || !defined(RT_KEY_DRAIN_GUARD) || !defined(RT_KEY_WAITS) || \
    !defined(RT_PUSH_FRAME_SPAN) || !defined(RT_INT67_FAST) || !defined(RT_EMS_GUARDS) || \
    !defined(RT_EMS_V4_CALLS) || !defined(RT_OPL_CAPTURE) || !defined(RT_DOS_DEVICE_REFS) || \
    !defined(RT_DOS_STAMP_SP) || !defined(RT_DOS_DOT_PATHS) || !defined(RT_DOS_READ_WORDS) || \
    !defined(RT_DOS_FIND_DIRS)
#error "port_config.h: an option is missing (port.h lists them)"
#endif
#if RT_VIDEO_PLANAR && (!RT_DEV_VGA || RT_PRESENT_WINDOW)
#error "RT_VIDEO_PLANAR needs RT_DEV_VGA and excludes RT_PRESENT_WINDOW"
#endif
#if (RT_INT67_FAST || RT_EMS_GUARDS || RT_EMS_V4_CALLS) && !RT_EMS
#error "RT_INT67_FAST, RT_EMS_GUARDS and RT_EMS_V4_CALLS need RT_EMS"
#endif
#if RT_EMS_GUARDS && !defined(RT_EMS_STORE_PAGES)
#error "RT_EMS_GUARDS needs RT_EMS_STORE_PAGES"
#endif
#if RT_DOS_DEVICE_REFS && !defined(RT_DOS_DEVICE_REFS_AT_START)
#error "RT_DOS_DEVICE_REFS needs RT_DOS_DEVICE_REFS_AT_START"
#endif
#if RT_FRAME_CRTC_START && !RT_DEV_VGA
#error "RT_FRAME_CRTC_START needs RT_DEV_VGA"
#endif
#if RT_IRQ1_GUEST && !RT_DEV_KBC
#error "RT_IRQ1_GUEST needs RT_DEV_KBC"
#endif
#if RT_DOS_DISK_FREE && !defined(RT_DRIVE_FREE_CLUSTERS)
#error "RT_DOS_DISK_FREE needs RT_DRIVE_FREE_CLUSTERS"
#endif
#if RT_DEV_SLAVE_PIC && !defined(RT_PIC_MASK2)
#error "RT_DEV_SLAVE_PIC needs RT_PIC_MASK2"
#endif
#if RT_DOS_EMM_DEVICE && !RT_EMS
#error "RT_DOS_EMM_DEVICE needs RT_EMS"
#endif
#if RT_GAMEPORT_TICKED && !RT_DEV_GAMEPORT
#error "RT_GAMEPORT_TICKED needs RT_DEV_GAMEPORT"
#endif
#if RT_DEV_VGA && (!defined(RT_VGA_SEQ_MEMORY_OK) || !defined(RT_VGA_GC_MODE_OK) || !defined(RT_VGA_GC_MISC_OK) || \
    !defined(RT_VGA_CRTC_MAX_SCAN_OK) || !defined(RT_VGA_CRTC_UNDERLINE_OK) || !defined(RT_VGA_CRTC_MODE_OK))
#error "port_config.h: the VGA register whitelist is missing (port.h lists it)"
#endif
#define RT_OPL_BASE (RT_OPL_ADLIB ? 0x388 : 0x228)

/* -- tuning (the port's measurements) ---------------------------------------------------
 * RT_BENCH_FRAME_TICKS, RT_BENCH_FRAME_SERVICES, RT_BENCH_POLLS, RT_BENCH_SPIN,
 * RT_BENCH_WATCH                the frame bench (runtime.h)
 * RT_MOUSE_FRAME_MS, RT_MOUSE_POINTER_FIELDS
 *                               rt_mouse_scale's frame time, and the fields after a shown
 *                               pointer during which motion stays unscaled (input.c)
 * RT_POINTER_TRANSPARENT, RT_POINTER_FILL, RT_POINTER_X_LIMIT, RT_POINTER_Y_LIMIT
 *                               with RT_POINTER_SPRITE: the guest pointer's
 *                               transparent and fill colours and its tracker's motion
 *                               clamps (pointer.c) */
#if !defined(RT_BENCH_FRAME_TICKS) || !defined(RT_BENCH_FRAME_SERVICES) || \
    !defined(RT_BENCH_POLLS) || !defined(RT_BENCH_SPIN) || \
    !defined(RT_BENCH_WATCH) || !defined(RT_MOUSE_FRAME_MS) || \
    !defined(RT_MOUSE_POINTER_FIELDS)
#error "port_config.h: a tuning constant is missing (port.h lists them)"
#endif
/* -- optional hooks ---------------------------------------------------------------------
 * RT_FILE_READ_HOOK(p, n)  sees every block the runtime reads from the game's files (the
 *                          executable's header, image and relocations, INT 21h AH=3Fh) in
 *                          file order, before it reaches guest memory (a port's effect
 *                          capture keys on the bytes); default: nothing
 * RT_PIT_LATCH_COUNT(ch)   a latched PIT count; default plat_pit_count(ch) (a port's effect
 *                          capture may answer its own) */
#ifndef RT_FILE_READ_HOOK
#define RT_FILE_READ_HOOK(p, n) ((void)0)
#endif
#ifndef RT_PIT_LATCH_COUNT
#define RT_PIT_LATCH_COUNT(ch) plat_pit_count(ch)
#endif

#if RT_POINTER_SPRITE && (!defined(RT_POINTER_TRANSPARENT) || !defined(RT_POINTER_FILL) || \
                          !defined(RT_POINTER_X_LIMIT) || !defined(RT_POINTER_Y_LIMIT))
#error "RT_POINTER_SPRITE needs RT_POINTER_TRANSPARENT, _FILL, _X_LIMIT and _Y_LIMIT"
#endif

/* -- audio modules (audio/: their headers include port_config.h and check these) --------
 * FM_EFFECT_TICK_NUM, FM_EFFECT_TICK_DEN  output samples (at FM_EFFECT_RATE) per tick of
 *                               the game's sound driver, as a fraction: a prerendered
 *                               effect's writes are applied at these ticks
 * FM_EFFECT_TICK_HZ             the driver's tick rate (a double), for the envelopes' steps
 * FM_EFFECT_TAIL_TICKS          the release tail after an effect's last write, in ticks
 * FM_EFFECT_FIXES               1: the effect render fixes (fm_paula.c fm_effect: envelopes
 *                               to the tick's middle and slow ones at the chip's timer,
 *                               feedback at the chip's rate, per-tick tremolo and vibrato,
 *                               the mix's shift by channels written, the fade and rounding;
 *                               FM_EFFECT_VERSION 3); also port_entry.i's macro when 1, for
 *                               fm_effect_run.s
 * FM_STATICS_ALIGNED            1: the FM renderer's state long-aligned
 * FILE_BUFFER_BYTES             the read-ahead buffer per file handle (file_buffer.h) */

#endif
