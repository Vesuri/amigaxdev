/* An example port's src/port/port_config.h (PORT.md): the profile of a real-mode game with
 * conventional memory only, its own IRQ0 at a reprogrammed PIT rate chaining the BIOS, its
 * own INT 09h, chained mode 13h built in conventional memory and copied to A000h, an AdLib
 * with its timers polled, and a gameport counted with IF set. No EMS, mouse, pointer or
 * Sound Blaster DSP.
 *
 * PLACEHOLDER marks every value a port measures in its own reference (its entry snapshot
 * and service log, docs/reference/dos-reference.md): the numbers here are DOSBox-X-like
 * values that let the tree compile with this profile, never a measurement. A port copies
 * this file and replaces each one; the options are the profile's choices. */
#ifndef PORT_CONFIG_H
#define PORT_CONFIG_H

#include <stdint.h>

/* Build variants: the port's Makefiles define PORT_SYNC (host, replay, bench) and
 * PORT_REPLAY (the diagnostic replay image); a real port uses its own names. */
#ifdef PORT_SYNC
#define RT_SYNC 1
#endif
#ifdef PORT_REPLAY
#define RT_REPLAY 1
#endif

/* -- names (PLACEHOLDER: the reference launch's) -- */
#define RT_PORT_TAG "EX"
#define RT_PORT_EXE "PROGRAM.EXE"
#define RT_PORT_DIR "GAMEDIR"
#define RT_PORT_MCB_NAME "PROGRAM\0"

/* -- sizes -- */
#define RT_GUEST_BYTES 0x110000u   /* 1 MiB + HMA (A20 on) */
#define RT_EMS 0                   /* conventional memory only: no EMS driver */

/* -- the reference machine at the entry (PLACEHOLDER, every one) -- */
#define RT_ENV_SEG 0x0800          /* PLACEHOLDER */
#define RT_ENV_PARAS 0x40          /* PLACEHOLDER */
#define RT_TOP_SEG 0x9fff          /* PLACEHOLDER */
#define RT_PARENT_PSP 0x0700       /* PLACEHOLDER */
/* the PSP's Ctrl-Break and critical-error handlers' segment: the shell's PSP when the shell
 * EXECs the program; under a loader (LOADFIX) the parent is the loader's PSP, this the shell's */
#define RT_PSP_HANDLER_SEG RT_PARENT_PSP
#define RT_PSP_INT22_SEG 0xf000    /* PLACEHOLDER */
#define RT_PSP_INT22_OFF 0xdac8    /* PLACEHOLDER */
#define RT_PSP_INT23_OFF 0x0128    /* PLACEHOLDER */
#define RT_PSP_INT24_OFF 0x0110    /* PLACEHOLDER */
#define RT_PSP_SAVED_SP 0x05e6     /* PLACEHOLDER */
#define RT_PSP_SAVED_SS 0x071b     /* PLACEHOLDER */
#define RT_EXEC_BP 0x091c          /* PLACEHOLDER */
#define RT_EXEC_FLAGS 0x7202       /* PLACEHOLDER */
#define RT_DOS_SDA 0x0a30u         /* PLACEHOLDER */
#define RT_MEDIA_SEG 0x0410        /* PLACEHOLDER */
#define RT_MEDIA_OFF 0x0059        /* PLACEHOLDER */
#define RT_MEDIA_BYTE 0xf8         /* PLACEHOLDER */
#define RT_DRIVE_CLUSTER_SECTORS 0x0040  /* PLACEHOLDER */
#define RT_DRIVE_SECTOR_BYTES 0x0200     /* PLACEHOLDER */
#define RT_DRIVE_CLUSTERS 0xffff         /* PLACEHOLDER */
#define RT_BIOS_MODEL 0xfc         /* PLACEHOLDER */
#define RT_BIOS_CONFIG_SEG 0xfc93  /* PLACEHOLDER */
#define RT_BIOS_INT08_SEG 0xf000   /* PLACEHOLDER: the game's chain target */
#define RT_BIOS_INT08_OFF 0xfea5   /* PLACEHOLDER */
#define RT_BIOS_INT15_OFF 0xcb80   /* PLACEHOLDER */
#define RT_BIOS_INT09_INT15 0xe98f /* PLACEHOLDER */
#define RT_BIOS_INT74_SEG 0xf000   /* PLACEHOLDER */
#define RT_BIOS_INT74_OFF 0xd000   /* PLACEHOLDER */
#define RT_IDLE_SEG 0xf000         /* PLACEHOLDER */
#define RT_IDLE_OFF 0xd106         /* PLACEHOLDER */
#define RT_IDLE_DEPTH 12           /* PLACEHOLDER */
#define RT_IDLE_INT28_IP 0xdaf2    /* PLACEHOLDER */
/* The IRQ handlers' private guest stack: backed, outside the compared RAM, unused by the
 * reference (PLACEHOLDER; also port_entry.i PORT_IRQ_STACK). */
#define RT_IRQ_SS 0xb000
#define RT_IRQ_SP 0x8000
#define RT_PIC_MASK 0xb8           /* PLACEHOLDER */

/* -- options: the profile -- */
#define RT_INT02_IRET 0
#define RT_INT20_EXIT 1            /* the exit through INT 20h */
#define RT_DOS_GET_DRIVE 1         /* AH=19h */
#define RT_DOS_WRITE_STRING 0
#define RT_DOS_DISK_FREE 0
#define RT_DOS_MAKE_DIR 0
#define RT_DOS_GET_DIR 1           /* AH=47h */
#define RT_DOS_FREE_MEM 1          /* AH=49h */
#define RT_DOS_EMM_DEVICE 0
#define RT_DEV_KBC 1               /* the LED command */
#define RT_IRQ1_GUEST 1            /* the game's own INT 09h reads 60h */
#define RT_DEV_PORT61 1            /* its acknowledge pulse */
#define RT_DEV_SLAVE_PIC 0
#define RT_PIT_LATCH_ANY 1         /* counter latch reads of channels 0 and 2 */
#define RT_OPL_ADLIB 1             /* the OPL2 at 388h/389h */
#define RT_DEV_OPL_TIMERS 1        /* the timers polled at the status port */
#define RT_DEV_DSP 0
#define RT_DEV_GAMEPORT 1
#define RT_GAMEPORT_TICKED 1       /* the reads counted with IF set and a tick check */
/* The frame: the copy to A000h (the port's annotated per-frame call) publishes it; no mouse
 * poll; a screen faded without a copy is shown after RT_FRAME_UNFLIPPED_FIELDS. */
#define RT_FRAME_MOUSE_POLL 0
#define RT_FRAME_CRTC_START 0
#define RT_FRAME_UNFLIPPED_FIELDS 50   /* PLACEHOLDER */
#define RT_VIDEO_PLANAR 0          /* chained mode 13h */
#define RT_POINTER_SPRITE 0
/* The ports' variants (port.h): the generic improvements, except the EMS ones (no EMS),
 * the window present (a frame) and the key wait counter. */
#define RT_DEV_VGA 1               /* the VGA registers (vga.c) */
#define RT_PRESENT_WINDOW 0
#define RT_FRAME_DRAWN 1
#define RT_VIDEO_IO_FLUSH 1
#define RT_VIDEO_QUERIES 1
#define RT_PRESENT_PATCH 0
#define RT_PALETTE_ROWS 1          /* rows stored before a palette change shown first */
#define RT_VIDEO_CHAR_READ 1
#define RT_VIDEO_CURSOR_READ 1        /* INT 10h AH=03h on the way out */
#define RT_VIDEO_ALT_SELECT 1
#define RT_IRQ_COUNTED 1
#define RT_DSP_OWED 1
#define RT_KEY_DRAIN_GUARD 1
#define RT_KEY_WAITS 0
#define RT_PUSH_FRAME_SPAN 1
#define RT_INT67_FAST 0
#define RT_EMS_GUARDS 0
#define RT_EMS_V4_CALLS 0
#define RT_EMS_MERGED_ALIASES 0
#define RT_EMS_SAVE_MAP 1
#define RT_EMS_HANDLE_PAGES 1
#define RT_OPL_CAPTURE 0
#define RT_DOS_DEVICE_REFS 1
#define RT_DOS_DEVICE_REFS_AT_START {2, 6, 2}   /* AUX, CON, PRN; PLACEHOLDER */
#define RT_DOS_STAMP_SP 1
#define RT_DOS_DOT_PATHS 1
#define RT_DOS_READ_WORDS 1
#define RT_DOS_FIND_DIRS 1
#define RT_DOS_GAME_DIR 1
#define RT_DOS_RESIZE_JOIN 1
#define RT_DOS_GET_DTA 1
#define RT_DOS_BREAK_FLAG 1
#define RT_DOS_EMM_INFO 1
#define RT_DOS_STATUS_FILES 1
#define RT_DOS_EMM_HOLDS_SFT 1
#define RT_DOS_CURRENT_DIR 1
#define RT_DOS_DIR_ENTRIES 0
#define RT_DOS_LOAD_OVERLAY 0
#define RT_DOS_GET_DATE 1
#define RT_DOS_FREE_OWNED 0
#define RT_DOS_SELECT_DRIVE 1
#define RT_DOS_DRIVE_SDA 1
#define RT_DOS_RAW_INPUT 1
#define RT_GUEST_VECTOR_TOP 0
#define RT_ASYNC_HANDLER_TABLE 0
#define RT_IRQ0_BIOS_TICK 1
#define RT_IRQ_POST_RAISES 1
#define RT_SMC_WINDOW 0
#define RT_VRAM_WINDOW 0
#define RT_COMMAND_TAIL 0
#define RT_EXEC_WHOLE_PAGES 1      /* whole pages: the file must run to its last page's end */
#define RT_EXEC_BUFFERED 1
#define RT_EXEC_EXEPACK 0          /* an MZ root; 1: an EXEPACK root, unpacked natively */
#define RT_BIOS_DATA 1
#define RT_BIOS_CONFIG 1
#define RT_INT1A_TICKS 1
#define RT_KEY_DRAIN_FIRST 1
#define RT_IRQ_HOLD 1
#define RT_OVERLAYS_PLINK 0
#define RT_FAR_RETURN_REDIRECT 1
#define RT_VRAM_STRAY_AT 1
#define RT_SHORT_BRANCHES 0
#define RT_PIT_LATCHES 1
#define RT_PIT_UNLATCHED 0         /* a counter read without a latch stops; 1: the live count */
#define RT_DEV_DAC 1
#define RT_DEV_EGA 0
#define RT_KEY_READS 1
#define RT_KEY_INT15 1
#define RT_MOUSE_SET_POSITION 1
#define RT_EMS_MAP_COPY 0
#define RT_STATICS_ALIGNED 1
#define RT_DSP_CARD 0
#define RT_DSP_BUSY_ALTERNATE 1
#define RT_GAMEPORT_ABSENT 0
#define RT_DAC_READS 1
#define RT_DAC_WORD_OUT 1
#define RT_DAC_CHANGES 1
#define RT_KEY_IDLE 1
#define RT_MOUSE_SCALE 1
#define RT_BENCH 1
/* The VGA registers the game writes (PLACEHOLDER: the mode set's values). */
#define RT_VGA_SEQ_MEMORY_OK(v) ((v) == 0x0e)
#define RT_VGA_GC_MODE_OK(v) ((v) == 0x40)
#define RT_VGA_GC_MISC_OK(v) ((v) == 0x05)
#define RT_VGA_CRTC_MAX_SCAN_OK(v) ((v) == 0x41)
#define RT_VGA_CRTC_UNDERLINE_OK(v) ((v) == 0x40)
#define RT_VGA_CRTC_MODE_OK(v) ((v) == 0xa3)

/* -- tuning (PLACEHOLDER, every one) -- */
#define RT_BENCH_FRAME_TICKS 8
#define RT_BENCH_FRAME_SERVICES 4
#define RT_BENCH_POLLS 1000
#define RT_BENCH_SPIN 8
#define RT_BENCH_WATCH 64
#define RT_MOUSE_FRAME_MS 300
#define RT_MOUSE_POINTER_FIELDS 25

/* -- audio (audio/; PLACEHOLDER) -- */
#define FM_EFFECT_TICK_NUM 16572u   /* FM_EFFECT_RATE / FM_EFFECT_TICK_HZ */
#define FM_EFFECT_TICK_DEN 60u
#define FM_EFFECT_TAIL_TICKS 30u
#define FM_EFFECT_TICK_HZ 60.0
#define FM_EFFECT_FIXES 1          /* the effect render fixes */
#define FM_STATICS_ALIGNED 1
#define FM_LEVEL_SHIFT 6
#define FM_RESERVE_SLOTS 0
#ifndef FILE_BUFFER_BYTES
#define FILE_BUFFER_BYTES 16384u
#endif
#define FILE_BUFFER_EOF_STOP 1
#define FILE_BUFFER_RELEASE 1
#define FM_LOOP_INDEX 1
#define FM_EFFECT_ATTACK_END 1
#define FM_EFFECT_SHORT_FADE 0
#define FM_RHYTHM 0                /* the songs use no rhythm-mode drums */
#define FM_DRUM_LEVEL_SHIFT 0      /* the drums at their rendered level (none here) */
#define SB_QUEUE 1

#endif
