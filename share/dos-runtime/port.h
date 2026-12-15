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
 *   that run C around the guest state, expanded after the pointer's, and PORT_ENTRY_TAIL,
 *   the port's native routines (included sources) after every entry, and PORT_HLE_LATE_XDEF
 *   and PORT_HLE_EARLY_CODE, high-level entries' xdefs after the dispatch entries' and their
 *   code right after rt_fault (a port whose symbol order has them there); with RT_INT67_FAST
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
 * RT_PARENT_PSP                 the shell's PSP (the PSP's parent, PSP+16h)
 * RT_PSP_HANDLER_SEG            the segment of the PSP's Ctrl-Break and critical-error
 *                               handlers (PSP+10h, +14h): the shell's, RT_PARENT_PSP, when
 *                               the shell EXECs the program; a loader between them (such as
 *                               LOADFIX) is the parent while the handlers stay the shell's
 * RT_PSP_INT22_SEG, _OFF        the PSP's terminate address
 * RT_PSP_INT23_OFF, _INT24_OFF  the PSP's Ctrl-Break and critical-error handlers (in
 *                               RT_PSP_HANDLER_SEG)
 * RT_PSP_SAVED_SP, _SS          the shell's SS:SP in the PSP
 * RT_EXEC_BP, RT_EXEC_FLAGS     the EXEC register state not given by the MZ header
 * RT_DOS_SDA                    the DOS swappable data area (INT 21h AH=34h's)
 * RT_MEDIA_SEG, _OFF, _BYTE     drive C:'s media descriptor (INT 21h AH=1Bh's DS:BX)
 * RT_DRIVE_CLUSTER_SECTORS, RT_DRIVE_SECTOR_BYTES, RT_DRIVE_CLUSTERS
 *                               drive C:'s allocation answers (AH=1Bh, AH=36h)
 * RT_BIOS_MODEL                 with RT_BIOS_CONFIG: the BIOS model byte at F000:FFFE
 * RT_BIOS_CONFIG_SEG            with RT_BIOS_CONFIG: INT 15h AH=C0h's configuration table
 *                               segment (offset 0)
 * RT_BIOS_INT08_SEG, _OFF       the BIOS IRQ0 handler (its vector)
 * RT_BIOS_INT15_OFF             with RT_KEY_INT15: the BIOS INT 15h at F000h (its vector)
 * RT_BIOS_INT09_INT15           with RT_KEY_INT15: the BIOS INT 09h's return address from
 *                               its INT 15h
 * RT_BIOS_INT74_SEG, _OFF       the BIOS mouse IRQ 12 handler (its vector)
 * RT_EMS_DRIVER_SEG             with RT_EMS: the EMS driver's segment (its name at
 *                               offset 0Ah)
 * RT_IDLE_SEG, _OFF, _DEPTH, RT_IDLE_INT28_IP
 *                               with RT_KEY_IDLE: DOS's console idle wait (input.c
 *                               rt_key_wait)
 * RT_IRQ_SS, RT_IRQ_SP          the private guest stack of interrupt handlers (also in
 *                               port_entry.i as IRQ_SS, IRQ_SP)
 * RT_PIC_MASK                   the master PIC's mask
 * RT_UMB_MCB_OWNER, _PARAS, _NAME  optional: the MCB at RT_TOP_SEG linking to upper
 *                               memory (none when RT_UMB_MCB_NAME is undefined) */
#if !defined(RT_ENV_SEG) || !defined(RT_ENV_PARAS) || !defined(RT_TOP_SEG) || \
    !defined(RT_PARENT_PSP) || !defined(RT_PSP_HANDLER_SEG) || !defined(RT_PSP_INT22_SEG) || \
    !defined(RT_PSP_INT22_OFF) || !defined(RT_PSP_INT23_OFF) || \
    !defined(RT_PSP_INT24_OFF) || !defined(RT_PSP_SAVED_SP) || \
    !defined(RT_PSP_SAVED_SS) || !defined(RT_EXEC_BP) || \
    !defined(RT_EXEC_FLAGS) || !defined(RT_DOS_SDA) || \
    !defined(RT_MEDIA_SEG) || !defined(RT_MEDIA_OFF) || \
    !defined(RT_MEDIA_BYTE) || !defined(RT_DRIVE_CLUSTER_SECTORS) || \
    !defined(RT_DRIVE_SECTOR_BYTES) || !defined(RT_DRIVE_CLUSTERS) || \
    !defined(RT_BIOS_INT08_SEG) || !defined(RT_BIOS_INT08_OFF) || \
    !defined(RT_BIOS_INT74_SEG) || !defined(RT_BIOS_INT74_OFF) || \
    !defined(RT_IRQ_SS) || !defined(RT_IRQ_SP) || !defined(RT_PIC_MASK)
#error "port_config.h: a reference machine constant is missing (port.h lists them)"
#endif

/* -- port_data.c sections ---------------------------------------------------------------
 * RT_PORT_DATA_MACHINE (machine.c):
 *   static char command_tail[]        with RT_COMMAND_TAIL: the launch's command tail (a
 *                                     string literal: a space, then the arguments, single
 *                                     characters one space apart; no CR), before the
 *                                     environment
 *   static const char environment[]   the environment block: the strings, an empty one,
 *                                     the count word and the program path (and any residue
 *                                     the reference leaves after it)
 *   static const struct { uint8_t vector; uint16_t seg, off; } vectors[]
 *                                     every non-null interrupt vector at the entry
 *   static const struct { uint16_t at; uint8_t n; uint8_t bytes[N]; } bda[]
 *                                     with RT_BIOS_DATA: the BIOS data area's non-zero runs
 *                                     at the entry (N: the longest run)
 *   static const uint8_t config_table[]  with RT_BIOS_CONFIG: INT 15h AH=C0h's table (at
 *                                     RT_BIOS_CONFIG_SEG:0)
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
 * RT_RESUME              defined for a host lockstep build that saves and loads the runtime's
 *                        state (snapshot.c rt_snapshot_save, rt_snapshot_load; each module's
 *                        rt_*_fields); needs RT_RESUME_TAG (the record's 4-character tag) and
 *                        RT_RESUME_PORT_FIELDS (the port's own rt_*_fields functions, each
 *                        followed by a comma, after the runtime's; may be empty)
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
 * RT_PIT_LATCHES         PIT counter latches (control word access 0) and the counter reads
 *                        of a latched count; otherwise a latch command stops
 * RT_PIT_LATCH_ANY       counter latch reads on PIT channels 0-2 (otherwise channel 0 only;
 *                        a latch of another stops; needs RT_PIT_LATCHES)
 * RT_PIT_UNLATCHED       a counter read of channel 0-2 with no latch pending answers the
 *                        next byte of the live count (RT_PIT_LATCH_COUNT(ch), the
 *                        platform's held count: frozen while a gate is off) per the
 *                        channel's access mode; an 8254 read flip-flop per channel (lo
 *                        first) shared by latched and unlatched reads, reset by a control
 *                        word; a pending latch's bytes win, a second latch before they are
 *                        read is ignored, a control word drops it; a channel never
 *                        programmed reads lo/hi. Channel 2 with its gate on (61h bit 0) is
 *                        refused where the gate is set: RT_DEV_PORT61 stops on bit 0 and
 *                        without it every 61h write stops. Otherwise a read without a latch
 *                        stops
 * RT_OPL_ADLIB           the OPL2 at the AdLib's 388h/389h (otherwise the Sound Blaster's
 *                        228h/229h); RT_OPL_BASE is the index port
 * RT_DEV_OPL_TIMERS      the OPL2 timers and the status port (RT_OPL_BASE)
 * RT_DEV_DSP             the Sound Blaster DSP at 22xh, 8237 channel 1, IRQ 7
 * RT_DSP_CARD            the DSP as a card's detection and a CT-VOICE driver's playback drive
 *                        it: reset by bit 0 (the reset port reads FFh), 22Ah's output queue and
 *                        last byte, E0h/E1h/E4h/E8h, E2h's DMA identification bytes (the
 *                        port's measured answers are the reference card's), F2h's IRQ 7
 *                        (platform.h plat_sb_irq), D0h/D4h pause and continue (plat_sb_pause),
 *                        a 14h replacing the block before it (plat_sb_block's answer, the block
 *                        ends owed in rt_sb_playing), the 8237's address and count advanced,
 *                        IRQ 7 latched while 21h masks it (machine.c rt_irq7_unmasked) and
 *                        lowered by a 22Eh read (rt_irq7_ack), and the card's OPL at 228h/229h
 *                        for the detection's timer test; needs RT_DEV_DSP, excludes
 *                        RT_DSP_OWED
 * RT_DSP_BUSY_ALTERNATE  the DSP's write status (22Ch) busy on every second read, as a real
 *                        card's alternates: a driver that waits for a busy read before a
 *                        command (CT-VOICE's pause) does not run its wait out
 * RT_DEV_GAMEPORT        the gameport at 201h (otherwise 201h stops)
 * RT_GAMEPORT_ABSENT     no joystick fitted: 201h reads FFh (the axes never time out) and its
 *                        trigger is ignored; excludes RT_DEV_GAMEPORT
 * RT_DEV_DAC             the DAC's ports 3C8h/3C9h and the input status at 3DAh (video.c,
 *                        platform.h plat_vga_status); otherwise they stop (INT 10h's DAC
 *                        calls only)
 * RT_DAC_READS           with RT_DEV_DAC: the DAC's reads, 3C7h's read index and 3C9h
 * RT_DAC_WORD_OUT        a word written to 3C8h (`out dx, ax`): the index, then AH as the first
 *                        component at 3C9h; otherwise the word stops; needs RT_DEV_DAC
 * RT_DAC_CHANGES         with RT_DEV_DAC: a 3C9h write marks the DAC changed only when it
 *                        changes the entry (a rewrite of a palette neither rebuilds the
 *                        platform's palette nor presents an unflipped screen); otherwise
 *                        every write marks it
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
 * RT_DEV_EGA             the EGA's mode 0Eh for a game's EGA version (ega.c: the planes, the
 *                        sequencer and graphics controller; rt_ega set by the platform;
 *                        video.c's mode set, attribute palette (AX=1002h) and planar
 *                        present, pointer.c's hires pixels); excludes RT_DEV_VGA (a port
 *                        links vga.c or ega.c); needs RT_PRESENT_PATCH
 * RT_PRESENT_WINDOW      chained mode 13h presented from guest memory itself: the changed
 *                        32-pixel groups found against a copy, the window passed to
 *                        plat_present (the platform converts from it), the pointer masked
 *                        into guest memory and put back (rt_pointer_unmask); otherwise
 *                        from the persistent guest-order frame
 * RT_PRESENT_PATCH       chained mode 13h presented from guest memory itself: the marked
 *                        rows as they are (no compare), the view passed to plat_present
 *                        with the masked pointer's box as a guest-order patch (platform.h
 *                        struct plat_patch, pointer.c rt_pointer_patch); excludes
 *                        RT_VIDEO_PLANAR and RT_PRESENT_WINDOW
 * RT_PALETTE_ROWS        a palette change (INT 10h AX=1012h, AX=1002h in mode 0Eh, the mode
 *                        set) presents the rows stored before it first (rt_palette_rows),
 *                        as a VGA shows video memory at a DAC change; otherwise the rows
 *                        wait for the frame boundary while the palette shows at once
 * RT_FRAME_DRAWN         a mouse poll ends a frame only after a publication since the
 *                        previous poll: a poll with nothing drawn returns at once
 *                        (rt_frame_cap) and starts no field
 * RT_VIDEO_IO_FLUSH      rt_video_flush outside the replay: before a platform's field task
 *                        stops (an I/O window), the DAC and the displayed page's changed
 *                        groups are presented
 * RT_VIDEO_QUERIES       the launch's text mode DAC (rt_video_init) and the BIOS queries
 *                        AH=1Ah, AX=1009h (RT_PORT_DATA_VIDEO) and AX=1015h
 * RT_VIDEO_CHAR_READ     INT 10h AH=08h in text mode (the blank 0720h: text memory is not
 *                        modelled)
 * RT_VIDEO_ALT_SELECT    INT 10h AH=12h BL=10h (the EGA information)
 * RT_VIDEO_CURSOR_READ   INT 10h AH=03h: the cursor position and shape from the BIOS data
 *                        area (a mode set's 0,0 and 0607h; text output does not move it)
 * RT_IRQ_COUNTED         the counted IRQ0 tick ring (rt_irq_post, rt_irq_more): a run of
 *                        ticks during a long service takes two entries; otherwise the
 *                        platform appends to rt_irq_ring and a full ring overwrites
 * RT_DSP_OWED            IRQ 7 counts the DSP block ends it owes (rt_irq7_line, the PIC's
 *                        mask, 22Eh acknowledging, D0h halting a block, 226h, the block's
 *                        rate from 40h); otherwise one block at a time, its end stopping it
 * RT_KEY_DRAIN_GUARD     the production keyboard drain leaves keys to a program's own INT
 *                        09h handler (IRQ 1 delivers them)
 * RT_KEY_READS           the guest's key reads: INT 16h AH=00h and 01h (DOSBox-X's enhanced
 *                        key filter) and a console read that waits for a key (rt_key_wait,
 *                        rt_entry.s rt_idle: the port's RT_IDLE_* measurement), rt_key_polls
 *                        counting the polls; otherwise INT 16h AH=02h only, and a console
 *                        read with no key buffered stops
 * RT_KEY_IDLE            with RT_KEY_READS: the wait as DOS's idle loop (rt_entry.s rt_idle,
 *                        RT_IDLE_*), AH=00h only after a key is buffered, AH=01h with IF set
 *                        and the polls counted; otherwise the older wait: production takes
 *                        the platform's keys with IF set, a sync build stops, and AH=00h waits
 *                        through it
 * RT_KEY_WAITS           rt_key_waits counts console reads that waited for a key (a
 *                        platform's key script paces on them; needs RT_KEY_IDLE)
 * RT_KEY_INT15           the BIOS INT 09h as DOSBox-X's: each scan byte (a combined E0 event
 *                        two) through INT 15h AH=4Fh, a guest keyboard intercept run there
 *                        (rt_key_hook; rt_keyboard_irq and _drain take the interrupted
 *                        CS:IP); otherwise one call per event, no intercept
 * RT_MOUSE_SET_POSITION  INT 33h AX=4 (the position set, clamped to the range)
 * RT_MOUSE_SCALE         AX=0Bh's motion scaled to RT_MOUSE_FRAME_MS of game time when the
 *                        platform sets rt_mouse_scale (input.c); otherwise as counted
 * RT_BENCH               the frame bench (rt_bench, rt_bench_watch: machine.c, ports.c's PIT
 *                        reload, rt_entry.s; RT_BENCH_*)
 * RT_PUSH_FRAME_SPAN     a machine service's interrupt frame stored as one span when SP
 *                        does not wrap
 * RT_INT67_FAST          INT 67h with the reference's driver vector takes rt_entry.s's
 *                        short path (rt_int67_c: AX, BX and DX reloaded); needs RT_EMS and
 *                        port_entry.i's PORT_INT67_VECTOR
 * RT_EMS_GUARDS          the EMS model with the lazy frame and the translator's guards (ES,
 *                        and DS in listed code; ems.c; RT_EMS_STORE_PAGES); otherwise the
 *                        frame checked at segment loads; needs RT_EMS
 * RT_EMS_MAP_COPY        the EMS model that copies a page into the frame at its map and back
 *                        out at its remap (no frame checks: the runtime's accessors report
 *                        nothing); the store holds RT_EMS_STORE_PAGES; needs RT_EMS,
 *                        excludes RT_EMS_GUARDS
 * RT_EMS_V4_CALLS        INT 67h AH=50h (map several) and AH=53h (handle names)
 * RT_EMS_MERGED_ALIASES  with RT_EMS_GUARDS: a page mapped at two frame pages is one memory,
 *                        its live copies merged against the store at every map call (a byte
 *                        written differently through two stops); a map writes a live page
 *                        back at once (no owed write-back), an EMS call at interrupt level
 *                        stops (no interrupt hold: IRQ0's handler holds the guard caches
 *                        alone, rt_ems_cache_hold), an allocation that meets a page outside
 *                        the store stops (RT_EMS_PAGES may exceed 256), no rt_ems_sync;
 *                        otherwise two copies, the owed write-backs and the interrupt hold
 * RT_EMS_SAVE_MAP        INT 67h AH=46h (version) and AH=47h/48h (save and restore the frame
 *                        mappings); excludes RT_EMS_MAP_COPY
 * RT_EMS_HANDLE_PAGES    INT 67h AH=4Ch (a handle's page count)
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
 * RT_DOS_GAME_DIR        the platform's file root is the game directory C:\RT_PORT_DIR (AH=3Bh,
 *                        RT_DOS_CURRENT_DIR): another drive and an absolute path outside it
 *                        stop; otherwise the drive and leading separators are dropped and a
 *                        path is relative to the file root
 * RT_DOS_CURRENT_DIR     with RT_DOS_GAME_DIR: a current directory (AH=3Bh to a directory
 *                        with files, AH=47h answers it), "." or ".." components stop (or
 *                        RT_DOS_DOT_PATHS); otherwise the game directory is always current
 *                        (AH=3Bh only to it, else unsupported), components are not checked
 *                        and the absolute path's directory letters are compared with bit 5
 *                        clear (a game directory of letters)
 * RT_DOS_RESIZE_JOIN     AH=4Ah also grows the block into a free last block after it, and
 *                        PSP:2 (the memory top) stays (DOSBox-X DOS_ResizeMemory); otherwise
 *                        only the last block shrinks, and the PSP's memory top follows it
 * RT_DOS_GET_DTA         AH=2Fh (the DTA in ES:BX)
 * RT_DOS_BREAK_FLAG      AH=33h AL=00h/01h (the Ctrl-Break flag, off at boot)
 * RT_DOS_EMM_INFO        with RT_DOS_EMM_DEVICE: EMMXXXX0 found by its name in any directory,
 *                        IOCTL 4400h on it answers C080h (4401h-4406h unsupported); otherwise
 *                        only the whole path EMMXXXX0, and its handle serves 4407h and the
 *                        close alone (anything else stops)
 * RT_DOS_STATUS_FILES    IOCTL 4407h (output status) of a file handle answers ready (AL=FFh),
 *                        of no file error 6; otherwise only EMMXXXX0's
 * RT_DOS_EMM_HOLDS_SFT   an open EMMXXXX0 holds its SFT entry (a file opened meanwhile takes
 *                        another); otherwise the entry counts as free
 * RT_DOS_DIR_ENTRIES     AH=4Eh/4Fh find directories as DOSBox does: the platform marks them
 *                        (platform.h plat_dir_names' trailing '/', plat_file_info's answer 1),
 *                        every search has "." and ".." (the game directory is a
 *                        subdirectory), directories sort first and are found for a search
 *                        with attribute 10h; excludes RT_DOS_FIND_DIRS
 * RT_DOS_LOAD_OVERLAY    AX=4B03h loads the driver the build translated (the generated
 *                        program's driver_name, at driver_segment) as DOSBox-X's overlay
 *                        load; another file or segment stops
 * RT_DOS_GET_DATE        AH=2Ah (the cached calendar, AL the day of the week)
 * RT_DOS_FREE_OWNED      with RT_DOS_FREE_MEM: AH=49h of a block the program does not own
 *                        stops, and the MCB is read at ES - 1 wherever ES lies; otherwise a
 *                        segment at or below the first MCB is error 9 and any owner is freed
 * RT_DOS_SELECT_DRIVE    AH=0Eh: C: selected again (AL = 26 drives), another drive unsupported
 * RT_DOS_DRIVE_SDA       with RT_DOS_GET_DRIVE: AH=19h reads the SDA's current drive;
 *                        otherwise it answers C:
 * RT_DOS_RAW_INPUT       AH=07h, read as AH=08h
 * RT_STATICS_ALIGNED     the runtime's statics of 4 bytes or more long-aligned (runtime.h
 *                        RT_ALIGNED: m68k GCC aligns 32-bit data to 2, and a misaligned
 *                        longword costs the 68020 a second bus cycle)
 * RT_COMMAND_TAIL        the launch passes arguments: the PSP's command tail is the port's
 *                        command_tail (RT_PORT_DATA_MACHINE), adjusted at start by
 *                        RT_COMMAND_TAIL_HOOK, and FCBs 1 and 2 hold its first two
 *                        arguments; otherwise an empty tail and blank FCBs
 * RT_EXEC_WHOLE_PAGES    the EXEC loads the MZ's whole pages, as DOSBox-X (the last-page
 *                        count not applied): the file must run to its last page's end (a
 *                        file ending at the header's module length, its last page short,
 *                        stops on a short read); otherwise the load module's exact size
 * RT_EXEC_BUFFERED       the EXEC reads the executable in two reads when a buffer for it is
 *                        free (the header, then the rest of the header and the image; a
 *                        platform read may be an OS switch), else the image whole and the
 *                        relocations in blocks of 64; otherwise one read per relocation
 * RT_EXEC_EXEPACK        the root is an EXEPACK'd MZ: after the load the EXEC unpacks it
 *                        natively and enters at its real CS:IP with the stub's exit state
 *                        (machine.c exepack: 16- or 18-byte header, anything else stops);
 *                        otherwise the root is entered at the MZ header's CS:IP
 * RT_BIOS_DATA           the BIOS data area from the port's bda[] (RT_PORT_DATA_MACHINE);
 *                        otherwise only the text mode 3 and its 80 columns (449h, 44Ah)
 * RT_BIOS_CONFIG         INT 15h AH=C0h with the port's config_table at
 *                        RT_BIOS_CONFIG_SEG:0, and the model byte RT_BIOS_MODEL; otherwise
 *                        INT 15h is unsupported and F000h holds no modelled byte
 * RT_INT1A_TICKS         INT 1Ah AH=00h (the BIOS tick count, the midnight flag cleared)
 * RT_KEY_DRAIN_FIRST     the production keyboard drain at a service's INT runs before its
 *                        frame is pushed and not inside a hardware interrupt's handler;
 *                        otherwise after the frame (and the bench), whenever IF is set
 * RT_IRQ_HOLD            rt_irq_hold, set by generated code around an instruction that meets
 *                        handler-written memory in more than one access (the translator's
 *                        interrupt-footprint proof), holds the tick; otherwise no such hold
 *                        (a translation that emits none)
 * RT_OVERLAYS_PLINK      PLINK overlays (the translator's overlays=plink): a dispatch row's
 *                        overlay is resident when its record at overlay_table (in the load
 *                        module; RT_OVERLAY_RECORD_BYTES, RT_OVERLAY_RESIDENT) says so; otherwise stub-managed
 *                        overlays (overlay_stubs, overlay_count: a CS no static row has is
 *                        the buffer segment of a stub's word 10h)
 * RT_FAR_RETURN_REDIRECT a far return to another site than its call's continues there through
 *                        the far rows (an overlay manager redirects returns into an overlay),
 *                        and a software interrupt's handler may return elsewhere; otherwise
 *                        either stops (rt_ret_mismatch_c)
 * RT_VRAM_STRAY_AT       a video memory store outside a driver call names its generated code
 *                        (video.c rt_vram_stray's offset from rt_vram_mark); otherwise the
 *                        stop has no site
 * RT_SHORT_BRANCHES      rt_entry.s's branch to the effect capture encoded short (bne.s; the
 *                        same behaviour, two bytes less)
 * RT_GUEST_VECTOR_TOP    a vector is the guest's when it points between its PSP and
 *                        RT_TOP_SEG (blocks it allocates, a driver it loads, included);
 *                        otherwise below the PSP's memory top (PSP:2)
 * RT_ASYNC_HANDLER_TABLE the asynchronous IRQ0 runs only the INT 08h handler the generated
 *                        program names (irq0_async_handler: the translator's
 *                        async_handler_table, the handler its footprint proof covers); a tick
 *                        for another guest handler waits for a poll point, which delivers it
 *                        as any guest vector; otherwise any guest INT 08h handler runs there
 * RT_IRQ0_BIOS_TICK      rt_irq0_bios_tick for the platform's tick: with IVT 08h the
 *                        reference BIOS's, the tick (and the ticks posted before it) counted at
 *                        once under rt_irq0_ready's conditions, as DOS counts them; a platform
 *                        that calls it posts only the ticks it declines
 * RT_IRQ_POST_RAISES     with RT_IRQ_COUNTED: rt_irq_post raises the interrupt itself
 *                        (RT_RAISE_IRQ: a platform needs no second step); otherwise the
 *                        platform raises it after the post
 * RT_SMC_WINDOW          the self-modified code's cell caches dropped only for a segment in
 *                        the generated program's window smc_seg_lo..smc_seg_limit (the
 *                        translator's smc_window); otherwise every segment below smc_seg_limit
 * RT_VRAM_WINDOW         video stores marked through any segment whose 64 KiB window meets the
 *                        frame (the translator's vram_window: rt_vram_mark takes the segment's
 *                        distance from A0000h in a0, rt_vram_mark_short a short store's fast
 *                        path, rt_vram_ds the DS or SS fallback that marks the whole frame;
 *                        video.c rt_vram_ds_on, rt_vram_ds_falls), no driver call needed;
 *                        video.c's frames are then the marked rows (rt_video_publish stops):
 *                        the poll presents them if a blank is due, a blank if the poll's
 *                        frame is ready or the game does not poll, else the DAC alone; the
 *                        window present passes the marked rows as they are (no compare), the
 *                        whole frame while DS or SS is at it; the DAC (ports, INT 10h block
 *                        sets, the mode set) reaches the platform at the next present or
 *                        blank; rt_video_flush (RT_VIDEO_IO_FLUSH) the rows or the DAC, in
 *                        the replay too. Needs RT_FRAME_MOUSE_POLL, RT_DEV_DAC and
 *                        RT_PRESENT_WINDOW; excludes RT_POINTER_SPRITE, RT_FRAME_DRAWN,
 *                        RT_FRAME_CRTC_START, RT_FRAME_UNFLIPPED_FIELDS and RT_PALETTE_ROWS
 *                        (no rt_frame_cap). Otherwise a graphics driver's stores to A000h
 *                        only (a store outside its call stops)
 * RT_EMS, RT_DEV_OPL_TIMERS, RT_DEV_DSP, RT_IRQ1_GUEST, RT_OPL_ADLIB, RT_VIDEO_PLANAR,
 * RT_POINTER_SPRITE, RT_INT67_FAST, RT_EMS_GUARDS, RT_EMS_MAP_COPY, RT_OPL_CAPTURE,
 * RT_DEV_EGA, RT_KEY_IDLE, RT_KEY_INT15, RT_FAR_RETURN_REDIRECT, RT_VRAM_STRAY_AT,
 * RT_SHORT_BRANCHES, RT_BENCH, RT_DSP_CARD, RT_EMS_MERGED_ALIASES, RT_SMC_WINDOW and
 * RT_VRAM_WINDOW are also port_entry.i's macros when 1 (rt_entry.s cannot read this
 * header): the two must agree (`python3 -m amigaxdev.dosrt lint PROJECT [--port DIR]` checks
 * them).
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
    !defined(RT_DOS_FIND_DIRS) || !defined(RT_PIT_LATCHES) || !defined(RT_DEV_DAC) || \
    !defined(RT_DEV_EGA) || !defined(RT_KEY_READS) || !defined(RT_KEY_INT15) || \
    !defined(RT_MOUSE_SET_POSITION) || !defined(RT_EMS_MAP_COPY) || !defined(RT_STATICS_ALIGNED) || \
    !defined(RT_DOS_GAME_DIR) || !defined(RT_DOS_RESIZE_JOIN) || !defined(RT_DOS_GET_DTA) || \
    !defined(RT_DOS_BREAK_FLAG) || !defined(RT_COMMAND_TAIL) || !defined(RT_EXEC_WHOLE_PAGES) || \
    !defined(RT_EXEC_BUFFERED) || !defined(RT_EXEC_EXEPACK) || !defined(RT_PIT_UNLATCHED) || !defined(RT_BIOS_DATA) || !defined(RT_BIOS_CONFIG) || \
    !defined(RT_INT1A_TICKS) || !defined(RT_KEY_DRAIN_FIRST) || !defined(RT_IRQ_HOLD) || \
    !defined(RT_OVERLAYS_PLINK) || !defined(RT_FAR_RETURN_REDIRECT) || !defined(RT_VRAM_STRAY_AT) || \
    !defined(RT_SHORT_BRANCHES) || !defined(RT_PRESENT_PATCH) || !defined(RT_PALETTE_ROWS) || \
    !defined(RT_VIDEO_CHAR_READ) || !defined(RT_VIDEO_ALT_SELECT) || !defined(RT_VIDEO_CURSOR_READ) || !defined(RT_DSP_CARD) || \
    !defined(RT_DSP_BUSY_ALTERNATE) || !defined(RT_GAMEPORT_ABSENT) || !defined(RT_DAC_READS) || \
    !defined(RT_DAC_WORD_OUT) || !defined(RT_KEY_IDLE) || !defined(RT_MOUSE_SCALE) || !defined(RT_BENCH) || \
    !defined(RT_EMS_MERGED_ALIASES) || !defined(RT_EMS_SAVE_MAP) || !defined(RT_EMS_HANDLE_PAGES) || \
    !defined(RT_DOS_EMM_INFO) || !defined(RT_DOS_STATUS_FILES) || !defined(RT_DOS_EMM_HOLDS_SFT) || \
    !defined(RT_DOS_CURRENT_DIR) || !defined(RT_DOS_DIR_ENTRIES) || !defined(RT_DOS_LOAD_OVERLAY) || \
    !defined(RT_DOS_GET_DATE) || !defined(RT_DOS_FREE_OWNED) || !defined(RT_DOS_SELECT_DRIVE) || \
    !defined(RT_DOS_DRIVE_SDA) || !defined(RT_DOS_RAW_INPUT) || !defined(RT_GUEST_VECTOR_TOP) || \
    !defined(RT_ASYNC_HANDLER_TABLE) || !defined(RT_IRQ0_BIOS_TICK) || !defined(RT_IRQ_POST_RAISES) || \
    !defined(RT_SMC_WINDOW) || !defined(RT_VRAM_WINDOW) || !defined(RT_DAC_CHANGES)
#error "port_config.h: an option is missing (port.h lists them)"
#endif
#if defined(RT_RESUME) && (!defined(RT_RESUME_TAG) || !defined(RT_RESUME_PORT_FIELDS))
#error "RT_RESUME needs RT_RESUME_TAG and RT_RESUME_PORT_FIELDS"
#endif
#if RT_DSP_CARD && (!RT_DEV_DSP || RT_DSP_OWED)
#error "RT_DSP_CARD needs RT_DEV_DSP and excludes RT_DSP_OWED"
#endif
#if RT_IRQ_POST_RAISES && !RT_IRQ_COUNTED
#error "RT_IRQ_POST_RAISES needs RT_IRQ_COUNTED"
#endif
#if RT_VRAM_WINDOW && (RT_VRAM_STRAY_AT || RT_VIDEO_PLANAR)
#error "RT_VRAM_WINDOW excludes RT_VRAM_STRAY_AT and RT_VIDEO_PLANAR"
#endif
#if RT_VRAM_WINDOW && (!RT_FRAME_MOUSE_POLL || !RT_DEV_DAC || !RT_PRESENT_WINDOW)
#error "RT_VRAM_WINDOW needs RT_FRAME_MOUSE_POLL, RT_DEV_DAC and RT_PRESENT_WINDOW"
#endif
#if RT_VRAM_WINDOW && (RT_POINTER_SPRITE || RT_FRAME_DRAWN || RT_FRAME_CRTC_START || \
                       RT_FRAME_UNFLIPPED_FIELDS || RT_PALETTE_ROWS)
#error "RT_VRAM_WINDOW excludes RT_POINTER_SPRITE, RT_FRAME_DRAWN, RT_FRAME_CRTC_START, RT_FRAME_UNFLIPPED_FIELDS and RT_PALETTE_ROWS"
#endif
#if RT_GAMEPORT_ABSENT && RT_DEV_GAMEPORT
#error "RT_GAMEPORT_ABSENT excludes RT_DEV_GAMEPORT"
#endif
#if RT_DAC_WORD_OUT && !RT_DEV_DAC
#error "RT_DAC_WORD_OUT needs RT_DEV_DAC"
#endif
#if RT_KEY_IDLE && !RT_KEY_READS
#error "RT_KEY_IDLE needs RT_KEY_READS"
#endif
#if RT_BIOS_CONFIG && (!defined(RT_BIOS_MODEL) || !defined(RT_BIOS_CONFIG_SEG))
#error "RT_BIOS_CONFIG needs RT_BIOS_MODEL and RT_BIOS_CONFIG_SEG"
#endif
#if RT_KEY_INT15 && (!defined(RT_BIOS_INT15_OFF) || !defined(RT_BIOS_INT09_INT15))
#error "RT_KEY_INT15 needs RT_BIOS_INT15_OFF and RT_BIOS_INT09_INT15"
#endif
#if RT_KEY_IDLE && (!defined(RT_IDLE_SEG) || !defined(RT_IDLE_OFF) || !defined(RT_IDLE_DEPTH) || \
                     !defined(RT_IDLE_INT28_IP))
#error "RT_KEY_IDLE needs RT_IDLE_SEG, RT_IDLE_OFF, RT_IDLE_DEPTH and RT_IDLE_INT28_IP"
#endif
#if (RT_DOS_DOT_PATHS || RT_DOS_GET_DIR || RT_DOS_CURRENT_DIR) && !RT_DOS_GAME_DIR
#error "RT_DOS_DOT_PATHS, RT_DOS_GET_DIR and RT_DOS_CURRENT_DIR need RT_DOS_GAME_DIR"
#endif
#if RT_DOS_DOT_PATHS && !RT_DOS_CURRENT_DIR
#error "RT_DOS_DOT_PATHS needs RT_DOS_CURRENT_DIR"
#endif
#if RT_DOS_DIR_ENTRIES && RT_DOS_FIND_DIRS
#error "RT_DOS_DIR_ENTRIES excludes RT_DOS_FIND_DIRS"
#endif
#if RT_DOS_FREE_OWNED && !RT_DOS_FREE_MEM
#error "RT_DOS_FREE_OWNED needs RT_DOS_FREE_MEM"
#endif
#if RT_EMS_MERGED_ALIASES && !RT_EMS_GUARDS
#error "RT_EMS_MERGED_ALIASES needs RT_EMS_GUARDS"
#endif
#if RT_EMS_SAVE_MAP && RT_EMS_MAP_COPY
#error "RT_EMS_SAVE_MAP excludes RT_EMS_MAP_COPY"
#endif
#if RT_DEV_EGA && (RT_DEV_VGA || !RT_PRESENT_PATCH)
#error "RT_DEV_EGA excludes RT_DEV_VGA and needs RT_PRESENT_PATCH"
#endif
#if RT_PRESENT_PATCH && (RT_VIDEO_PLANAR || RT_PRESENT_WINDOW)
#error "RT_PRESENT_PATCH excludes RT_VIDEO_PLANAR and RT_PRESENT_WINDOW"
#endif
#if RT_EMS_MAP_COPY && (!RT_EMS || RT_EMS_GUARDS || !defined(RT_EMS_STORE_PAGES))
#error "RT_EMS_MAP_COPY needs RT_EMS and RT_EMS_STORE_PAGES and excludes RT_EMS_GUARDS"
#endif
#if RT_PIT_LATCH_ANY && !RT_PIT_LATCHES
#error "RT_PIT_LATCH_ANY needs RT_PIT_LATCHES"
#endif
#if RT_KEY_WAITS && !RT_KEY_IDLE
#error "RT_KEY_WAITS needs RT_KEY_IDLE"
#endif
#if RT_INT67_FAST && !RT_KEY_INT15
#error "RT_INT67_FAST needs RT_KEY_INT15"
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
 * RT_BENCH_WATCH                with RT_BENCH: the frame bench (runtime.h)
 * RT_MOUSE_FRAME_MS, RT_MOUSE_POINTER_FIELDS
 *                               rt_mouse_scale's frame time, and the fields after a shown
 *                               pointer during which motion stays unscaled (input.c)
 * RT_POINTER_TRANSPARENT, RT_POINTER_FILL, RT_POINTER_X_LIMIT, RT_POINTER_Y_LIMIT
 *                               with RT_POINTER_SPRITE: the guest pointer's
 *                               transparent and fill colours and its tracker's motion
 *                               clamps (pointer.c) */
#if !defined(RT_MOUSE_FRAME_MS) || !defined(RT_MOUSE_POINTER_FIELDS)
#error "port_config.h: a tuning constant is missing (port.h lists them)"
#endif
#if RT_BENCH && (!defined(RT_BENCH_FRAME_TICKS) || !defined(RT_BENCH_FRAME_SERVICES) || \
                 !defined(RT_BENCH_POLLS) || !defined(RT_BENCH_SPIN) || !defined(RT_BENCH_WATCH))
#error "RT_BENCH needs RT_BENCH_FRAME_TICKS, _FRAME_SERVICES, _POLLS, _SPIN and _WATCH"
#endif
/* -- optional hooks ---------------------------------------------------------------------
 * RT_FILE_READ_HOOK(p, n)  sees every block the runtime reads from the game's files (the
 *                          executable's header, image and relocations, INT 21h AH=3Fh) in
 *                          file order, before it reaches guest memory (a port's effect
 *                          capture keys on the bytes); default: nothing
 * RT_PIT_LATCH_COUNT(ch)   a latched PIT count (with RT_PIT_UNLATCHED also the count an
 *                          unlatched read takes its byte from); default plat_pit_count(ch)
 *                          (a port's effect capture may answer its own)
 * RT_COMMAND_TAIL_HOOK(t)  with RT_COMMAND_TAIL: adjusts the port's command_tail t at start,
 *                          before the PSP takes it (arguments from the platform's choices);
 *                          default: nothing
 * RT_OVERLAY_RECORD_BYTES, RT_OVERLAY_RESIDENT(a)
 *                          with RT_OVERLAYS_PLINK: the overlay records' size and the resident
 *                          flag of the record at linear a; default 16 bytes, the flags word's
 *                          bit 15 (rd16(a) & 8000h)
 * RT_OPL_STATUS_LOW        with RT_DEV_OPL_TIMERS: the status port's bits 0-6 under the
 *                          timer flags; default 06h (an OPL2), 00h for an OPL3
 * RT_CRTC_START_PLATFORM   1 (with RT_DEV_VGA, chained mode 13h presented from the frame or,
 *                          with RT_PRESENT_PATCH, the view): the CRTC start goes to the
 *                          platform (platform.h plat_crtc_start) with the next present, the
 *                          frame staying VGA memory from byte 0 (no row reconverted); default
 *                          0, the frame shown from start * 4
 * RT_PRESENT_PATCH_COMPARE 1 (with RT_PRESENT_PATCH, without RT_POINTER_SPRITE): mode 13h's
 *                          marked groups compared with a shadow of the view in its own
 *                          byte-reversed order (no swap), only the changed ones presented
 *                          and copied; for a game that rewrites unchanged pixels each frame.
 *                          Default 0, every marked group */
#ifndef RT_FILE_READ_HOOK
#define RT_FILE_READ_HOOK(p, n) ((void)0)
#endif
#ifndef RT_PIT_LATCH_COUNT
#define RT_PIT_LATCH_COUNT(ch) plat_pit_count(ch)
#endif
#ifndef RT_COMMAND_TAIL_HOOK
#define RT_COMMAND_TAIL_HOOK(t) ((void)0)
#endif
#ifndef RT_OVERLAY_RECORD_BYTES
#define RT_OVERLAY_RECORD_BYTES 16u
#endif
#ifndef RT_OVERLAY_RESIDENT
#define RT_OVERLAY_RESIDENT(a) (rd16(a) & 0x8000)
#endif
#ifndef RT_OPL_STATUS_LOW
#define RT_OPL_STATUS_LOW 0x06
#endif
#ifndef RT_CRTC_START_PLATFORM
#define RT_CRTC_START_PLATFORM 0
#endif
#ifndef RT_PRESENT_PATCH_COMPARE
#define RT_PRESENT_PATCH_COMPARE 0
#endif
#if RT_PRESENT_PATCH_COMPARE && (!RT_PRESENT_PATCH || RT_POINTER_SPRITE)
#error "RT_PRESENT_PATCH_COMPARE needs RT_PRESENT_PATCH and excludes RT_POINTER_SPRITE"
#endif
#if RT_CRTC_START_PLATFORM && (!RT_DEV_VGA || RT_VIDEO_PLANAR || RT_PRESENT_WINDOW || RT_VRAM_WINDOW)
#error "RT_CRTC_START_PLATFORM needs RT_DEV_VGA and excludes RT_VIDEO_PLANAR, RT_PRESENT_WINDOW and RT_VRAM_WINDOW"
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
 * FM_LEVEL_SHIFT                the FM loops' output level: a voice's samples shifted right
 *                               by it (5 full scale; 6 is 6 dB lower, below a speech channel)
 * FM_RESERVE_SLOTS              1: fm_field's mute mask reserves Paula voice v (v < 3) for a
 *                               sample whenever it mutes one of OPL channels 3v..3v+2 (a
 *                               driver whose effect slot v owns those channels); 0: the
 *                               channels in bits 0-8, the voices by FM_RESERVE(v)
 * FILE_BUFFER_BYTES             the read-ahead buffer per file handle (file_buffer.h)
 * FILE_BUFFER_EOF_STOP          1: a fill stops at the end a short raw read found (no further
 *                               raw read, which would open another I/O window for 0 bytes),
 *                               and a failed direct read clears the end mark
 * FILE_BUFFER_RELEASE           1: file_buffer_release, a handle's buffer freed before a large
 *                               allocation (a platform short of memory)
 * FM_LOOP_INDEX                 1: fm_paula.c's loop cache found through a hashed index of its
 *                               keys (a bucket per key hash, the slots chained), 256 slots, a
 *                               slot per pool page; 0: 64 slots, a scan of every slot per lookup
 *                               (about twice the renders: loops evicted while their keys recur)
 * FM_EFFECT_ATTACK_END          1 (with FM_EFFECT_FIXES): an effect's attack that ends within a
 *                               tick's envelope step starts a slow decay at the chip's timer
 *                               from 0, not decayed twice over the tick
 * FM_EFFECT_SHORT_FADE          1 (with FM_EFFECT_FIXES): a render that fell silent less than
 *                               the fade's length before its end fades over what it has; 0: it
 *                               is kept as rendered (the example's; by the game's effect check:
 *                               on one game 1 ended an effect while Nuked still sounded)
 * FM_EFFECT_CHIP_NUM, FM_EFFECT_CHIP_DEN  optional: the chip samples per tick reduced (default
 *                               3 * FM_EFFECT_TICK_NUM / FM_EFFECT_TICK_DEN); an even
 *                               numerator takes the tick's middle as tick * NUM + NUM / 2
 * FM_RHYTHM                     optional, default 0: 1 plays the OPL's rhythm-mode drums (BDh
 *                               bit 5; fm_drum_kit, tools/fm-drum-kit) for a game whose songs
 *                               use them; 0 leaves them out of fm_field (about 350 68020 cycles
 *                               a field less), channels 6-8 melodic whatever BDh says
 * FM_DRUM_LEVEL_SHIFT           optional, default 0: the rhythm drums' samples (a strike's,
 *                               the kit's, drums struck together) shifted right by it as
 *                               rendered: 1 is 6 dB lower, as FM_LEVEL_SHIFT 6 is for the loops
 * FM_FIELD_LFO                  optional, default 1: fm_field applies the chip's LFOs at the
 *                               field's middle (BDh's depths): the tremolo on the level of an
 *                               operator with AM, the vibrato on the carrier's F-number (the
 *                               loop's period)
 * SB_QUEUE                      1: sb_play.c queues a block that comes at the same rate while
 *                               one plays and latches it behind the last chunk (no restart);
 *                               0: a block replaces the playing one at once */

#endif
