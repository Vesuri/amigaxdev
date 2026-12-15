/* The machine the generated code runs on (DOS 5, the BIOS, EMS and the I/O ports as the
 * DOSBox-X reference presents them) and the rt_* entries of the generated-code ABI. The
 * game's facts and options come from the port (port.h); platform services (files, log,
 * exit) from platform.h. */
#ifndef RT_RUNTIME_H
#define RT_RUNTIME_H

#include <stdint.h>
#include "port.h"

/* A static the runtime declares long-aligned with RT_STATICS_ALIGNED (port.h): m68k GCC aligns
 * 32-bit data to 2, and a misaligned longword costs the 68020 a second bus cycle. */
#if RT_STATICS_ALIGNED
#define RT_ALIGNED __attribute__((aligned(4)))
#else
#define RT_ALIGNED
#endif

/* Guest registers in the order rt_entry.s stores them (d0-d5, a4, a5). */
struct rt_regs {
    uint16_t ax, cx, dx, bx, sp, bp, si, di;
};

extern struct rt_regs rt_r;
extern uint8_t *rt_guest;          /* a6: TOP, guest linear 0 (reversed); state block above */

/* RT_GUEST_BYTES (guest RAM) and RT_EMS_PAGES (EMS logical pages after it, ems.c) are the
 * port's (port_config.h); without RT_EMS there is no EMS store, and with RT_EMS_GUARDS or
 * RT_EMS_MAP_COPY the store holds only the first RT_EMS_STORE_PAGES. */
#define RT_STATE_BYTES 16u
#define RT_EMS_PAGE 0x4000u
#if RT_EMS && (RT_EMS_GUARDS || RT_EMS_MAP_COPY)
#define RT_EMS_BYTES (RT_EMS_STORE_PAGES * RT_EMS_PAGE)
#elif RT_EMS
#define RT_EMS_BYTES (RT_EMS_PAGES * RT_EMS_PAGE)
#else
#define RT_EMS_BYTES 0u
#endif

/* State block (the translator's state equates), native big-endian. */
#define G_CCR  (rt_guest[16])      /* C=CF V=OF Z=ZF N=SF */
#define G_PF   (rt_guest[14])
#define G_AF   (rt_guest[13])
#define G_DF   (rt_guest[12])
#define G_IF   (rt_guest[11])
#define G_TF   (rt_guest[10])
#define G_IRQ  (rt_guest[9])       /* poll points call rt_irq (RT_RAISE_IRQ, machine.c) */
#define G_FX   (*(uint16_t *)(rt_guest + 7))
#define G_ES   (*(uint16_t *)(rt_guest + 5))
#define G_SS   (*(uint16_t *)(rt_guest + 3))
#define G_DS   (*(uint16_t *)(rt_guest + 1))

#define CCR_C 1
#define CCR_Z 4

static inline uint32_t lin(uint16_t seg, uint16_t off) { return ((uint32_t)seg << 4) + off; }

/* Guest memory: the runtime reaches it only through these. It is reversed: the byte at
 * linear a lives at rt_guest - a. A span is the host bytes holding guest a..a+n-1 (in
 * reverse), for platform I/O and opaque page copies; rt_span_order puts a span in guest
 * order and back (the same call both ways). */
/* Self-modified regions: a store into one drops their cell caches. smc_lo..smc_hi: the
 * generated program's bounds, linear. */
extern const uint32_t smc_lo, smc_hi;
void smc_expose(void);
static inline void rt_wrote(uint32_t a, uint32_t n)
{
    if (n && a <= smc_hi && a + n - 1 >= smc_lo) {
        smc_expose();
    }
}
/* EMS frame pages are copied in on first access (ems.c): every runtime access that meets
 * the frame reports itself first (with RT_EMS_MAP_COPY the map copies them: no report). */
void rt_ems_touch(uint32_t a, uint32_t n);
void rt_ems_segments(void);
#if RT_EMS_GUARDS
void rt_ems_irq_enter(void);           /* around an interrupt's handler (ems.c) */
void rt_ems_irq_leave(void);
extern uint32_t rt_ems_irq_remaps;
void rt_ems_cache_clear(void);
void rt_ems_cache_restore(void);
#if RT_EMS_MERGED_ALIASES
void rt_ems_cache_hold(void);       /* around IRQ0's handler (ems.c) */
#endif
extern uint32_t rt_ems_ds_exits;   /* listed code left with DS at the frame (ems.c) */
#endif
void rt_ems_sync(void);
extern uint16_t rt_ems_mapped[4];
extern uint8_t rt_ems_live[4];
#if RT_EMS && !RT_EMS_MAP_COPY
static inline void rt_frame(uint32_t a, uint32_t n)
{
    if (n && a <= 0xeffffu && a + n > 0xe0000u) {
        rt_ems_touch(a, n);
    }
}
#else
static inline void rt_frame(uint32_t a, uint32_t n) { (void)a; (void)n; }
#endif
static inline uint8_t rd8(uint32_t a) { rt_frame(a, 1); return *(rt_guest - a); }
static inline void wr8(uint32_t a, uint8_t v) { rt_frame(a, 1); rt_wrote(a, 1); *(rt_guest - a) = v; }
/* A guest word or dword is a native one ending at the guest address, at any alignment
 * (the 68020's; gcc would split it into bytes). */
typedef uint16_t __attribute__((may_alias)) rt_u16;
typedef uint32_t __attribute__((may_alias)) rt_u32;
#ifdef __m68k__
static inline uint16_t rd16(uint32_t a)
{
    uint16_t v;
    rt_frame(a, 2);
    __asm__("move.w %1,%0" : "=d"(v) : "m"(*(const rt_u16 *)(rt_guest - a - 1)));
    return v;
}
static inline void wr16(uint32_t a, uint16_t v)
{
    rt_frame(a, 2);
    rt_wrote(a, 2);
    __asm__("move.w %1,%0" : "=m"(*(rt_u16 *)(rt_guest - a - 1)) : "d"(v));
}
static inline uint32_t rd32(uint32_t a)
{
    uint32_t v;
    rt_frame(a, 4);
    __asm__("move.l %1,%0" : "=d"(v) : "m"(*(const rt_u32 *)(rt_guest - a - 3)));
    return v;
}
static inline void wr32(uint32_t a, uint32_t v)
{
    rt_frame(a, 4);
    rt_wrote(a, 4);
    __asm__("move.l %1,%0" : "=m"(*(rt_u32 *)(rt_guest - a - 3)) : "d"(v));
}
#else
/* A host build (the unit tests, scripts/test_dos_runtime.py): the same bytes one by one. */
static inline uint16_t rd16(uint32_t a)
{
    rt_frame(a, 2);
    const uint8_t *p = rt_guest - a - 1;
    return (uint16_t)(p[0] << 8 | p[1]);
}
static inline void wr16(uint32_t a, uint16_t v)
{
    rt_frame(a, 2);
    rt_wrote(a, 2);
    uint8_t *p = rt_guest - a - 1;
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}
static inline uint32_t rd32(uint32_t a)
{
    return (uint32_t)rd16(a + 2) << 16 | rd16(a);
}
static inline void wr32(uint32_t a, uint32_t v)
{
    wr16(a, (uint16_t)v);
    wr16(a + 2, (uint16_t)(v >> 16));
}
#endif
/* A native word or dword stored at p, the lowest host byte of the guest's span (no frame
 * or write marks: the caller's); macros, so the store compiles as written in place. */
#ifdef __m68k__
#define RT_PUT16(p, v) (*(rt_u16 *)(p) = (v))
#define RT_PUT32(p, v) (*(rt_u32 *)(p) = (v))
#else
static inline void rt_put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static inline void rt_put32(uint8_t *p, uint32_t v)
{
    rt_put16(p, (uint16_t)(v >> 16));
    rt_put16(p + 2, (uint16_t)v);
}
#define RT_PUT16(p, v) rt_put16((p), (v))
#define RT_PUT32(p, v) rt_put32((p), (v))
#endif
static inline uint8_t *rt_span(uint32_t a, uint32_t n) { rt_frame(a, n); return rt_guest - a - n + 1; }
/* A span the runtime stores into. */
static inline uint8_t *rt_span_w(uint32_t a, uint32_t n) { rt_wrote(a, n); return rt_span(a, n); }
static inline void rt_span_order(uint8_t *span, uint32_t n)
{
    for (uint8_t *lo = span, *hi = span + n; hi - lo > 1; ) {
        uint8_t t = *lo;
        *lo++ = *--hi;
        *hi = t;
    }
}
static inline void rt_fill(uint32_t a, uint8_t v, uint32_t n)
{
    for (uint8_t *p = rt_span_w(a, n); n--; ) {
        *p++ = v;
    }
}

static inline void set_cf(int on) { G_CCR = on ? (G_CCR | CCR_C) : (G_CCR & ~CCR_C); }
static inline void set_zf(int on) { G_CCR = on ? (G_CCR | CCR_Z) : (G_CCR & ~CCR_Z); }
#define AL(r) ((uint8_t)(r))
#define AH(r) ((uint8_t)((r) >> 8))
#define SET_AL(r, v) ((r) = ((r) & 0xff00) | (uint8_t)(v))
#define SET_AH(r, v) ((r) = ((r) & 0x00ff) | (uint16_t)((uint8_t)(v)) << 8)

/* Generated program. */
struct rt_dispatch_row {
    uint16_t cs, ip, overlay, far;    /* far: a far transfer may enter */
    void *code;
};
extern const uint32_t dispatch_count;
extern const struct rt_dispatch_row dispatch_table[];
extern const uint32_t load_segment;
#if RT_OVERLAYS_PLINK
extern const uint32_t overlay_table;     /* the PLINK overlay records' offset in the load module */
#else
extern const uint32_t overlay_count;     /* overlays of an overlay manager */
extern const uint16_t overlay_stubs[];   /* each one's stub segment, id 1 first */
#endif
#if RT_ASYNC_HANDLER_TABLE
extern const uint16_t irq0_async_handler[2];  /* CS, IP: the proved INT 08h handler (machine.c) */
#endif
#if RT_DOS_LOAD_OVERLAY
extern const uint32_t driver_segment;  /* the driver the build translated (dos.c AX=4B03h) */
extern const char driver_name[];       /* its file's name */
#endif

/* machine.c */
uint16_t rt_flags_word(void);
void rt_set_flags_word(uint16_t f);
/* Machine model, the EXEC of the port's executable. `mem`: RT_GUEST_BYTES + RT_STATE_BYTES
 * + RT_EMS_BYTES (guest RAM reversed, the state block, the EMS store). */
void rt_start(uint8_t *mem);
extern uint16_t rt_entry_cs, rt_entry_ip;

/* services */
void rt_int21(uint16_t cs, uint16_t ip);
void rt_int10(void);
extern uint8_t rt_dac[768];      /* video.c: 6-bit R, G, B */
void rt_dac_out(uint16_t port, uint8_t v);  /* video.c: ports 3C7h-3C9h */
uint8_t rt_dac_in(void);
void rt_video_init(void);          /* video.c: the launch's text mode palette */
/* video.c: set to 1 (with RT_RAISE_IRQ) at each vertical blank by a platform without a
 * field task (rt_video_refresh at the next poll point; the host); a published frame's
 * changed rows are presented at the frame boundary the port selects (port.h), or outside
 * the graphics driver or when it returns while the game does not reach the boundary;
 * 2: due, the platform's per-blank work done */
extern volatile uint8_t rt_present_due;
void rt_video_refresh(void);
void rt_video_poll_refresh(void);   /* rt_video_refresh at a poll point (machine.c) */
void rt_video_frame(void);      /* the game's frame boundary (RT_FRAME_MOUSE_POLL) */
/* Pending rows shown (the diagnostic replay, RT_REPLAY); otherwise, before the platform
 * stops its field task (an Amiga I/O window), the DAC and the changed rows presented now,
 * as the VGA shows them at once (video.c). */
void rt_video_flush(void);
void rt_video_start(void);      /* vga.c: the CRTC start address written (a page flip) */
void rt_video_start_moved(void);    /* vga.c: the CRTC start changed (chained mode 13h) */
/* The graphics stores' marks (video.c): per row the changed columns [lo, hi) (hi 0: none)
 * over rows [top, bottom); pixels in mode 13h (rt_entry.s rt_vram_mark), bytes of page 0
 * in mode 0Eh (ega.c). A mark outside a driver call stops (rt_vram_stray). */
struct vram_row { uint16_t lo, hi; };
extern struct vram_row rt_vram_rows[200];
extern uint16_t rt_vram_top, rt_vram_bottom;
extern uint16_t rt_vram_flight_top, rt_vram_flight_bottom;   /* the last mark's rows */
extern uint16_t rt_vdrv_depth;
#if RT_VRAM_WINDOW
/* DS or SS at the frame outside the listed code: the whole frame marked at each present
 * (video.c); rt_vram_ds's counted fallbacks (rt_entry.s). */
extern volatile uint8_t rt_vram_ds_on;
extern uint32_t rt_vram_ds_falls;
#endif
#if RT_VRAM_STRAY_AT
void rt_vram_stray(uint32_t at) __attribute__((noreturn));
#else
void rt_vram_stray(void) __attribute__((noreturn));
#endif
/* The planar VGA (vga.c). rt_vga_planes: 4 x 64 KiB, plane p of offset a at 4a + p, as
 * DOSBox-X's VRAM (allocated long-aligned at the mode set); rt_vga_regs in the order a
 * port's host harness reads them. */
struct rt_vga_regs {
    uint8_t seq_index, map_mask, memory_mode, gc_index, set_reset, enable_set_reset,
            color_compare, data_rotate, read_map, mode, misc, color_dont_care, bit_mask;
    uint8_t crtc_index, max_scan, underline, mode_control, pad;
    uint16_t start;
    uint8_t latch[4];
};
extern uint8_t *rt_vga_planes;
/* A plane byte written since the last present (video.c rt_video_refresh). */
extern volatile uint8_t rt_vga_dirty;
/* A byte per 8 plane offsets written since rt_vga_rows last ran (vga.c). */
extern uint8_t rt_vga_blocks[];
struct plat_rect;
int32_t rt_vga_rows(uint8_t *out, struct plat_rect *rects, const uint16_t box[4]);
extern struct rt_vga_regs rt_vga_regs;
void rt_vga_mode(void);
int rt_vga_out(uint32_t port, uint32_t value, uint32_t width);
int rt_vga_in(uint32_t port);
void rt_vga_frame(uint8_t *out);
int rt_vga_displayable(void);
#if RT_DEV_EGA
/* The EGA's mode 0Eh (ega.c, RT_DEV_EGA). rt_ega: set by the platform before rt_start, the
 * game's EGA version runs (mode 0Eh). rt_ega_planes: 4 x 64 KiB, plane p at p << 16
 * (allocated at the mode set). rt_ega_regs: in the order a port's host harness reads them. */
struct rt_ega_regs {
    uint8_t seq_index, map_mask, gc_index, set_reset, enable_set_reset, color_compare,
            data_rotate, read_map, mode, misc, color_dont_care, bit_mask;
    uint8_t latch[4];
    uint8_t attr[16], overscan;
};
extern uint8_t rt_ega;
extern uint8_t *rt_ega_planes;
extern struct rt_ega_regs rt_ega_regs;
void rt_ega_mode(void);
int rt_ega_out(uint32_t port, uint32_t value, uint32_t width);
#endif
void rt_ega_read_c(uint32_t a, uint32_t n);
void rt_ega_write_c(uint32_t a, uint32_t n);
int rt_ega_string_c(uint32_t descriptor);
/* rt_frame_cap: the frame boundary returns at most once per field, so each frame takes at
 * least one field of mouse motion; the port's platform sets it or leaves it 0 (not with
 * RT_VRAM_WINDOW). */
extern volatile uint32_t rt_fields;
#if !RT_VRAM_WINDOW
extern uint8_t rt_frame_cap;
#endif
/* A production platform may set rt_mouse_scale: AX=0Bh motion is then scaled to a fixed
 * frame time (input.c, RT_MOUSE_FRAME_MS). Sync builds and the host leave it 0. */
extern uint8_t rt_mouse_scale;
/* Vertical mickeys per platform count (input.c): 2 as DOSBox-X, the reference; production
 * platforms with a real mouse set 1 (a PC driver's AX=0Bh counts are equal per inch on
 * both axes). */
extern uint8_t rt_mickeys_y;
/* Where a field task may interrupt the display path: empty; a test seam. */
#define RT_FIELD_POINT() ((void)0)
void rt_int67(void);
void rt_dos_init(void);
void rt_dos_close(void);
uint16_t rt_psp(void);

/* hardware interrupts (machine.c): the platform posts a vector (08h tick, 09h key make,
 * 89h key break) with rt_irq_post (RT_IRQ_COUNTED; otherwise into rt_irq_ring at
 * rt_irq_tail), then RT_RAISE_IRQ. While the guest has IF = 0, rt_irq
 * clears G_IRQ but keeps rt_irq_pending; every path that sets IF copies rt_irq_pending into
 * G_IRQ (sti, __set_flags, rt_set_flags_word), so G_IRQ is never set without
 * rt_irq_pending. */
#define RT_IRQ_RING 32
extern volatile uint8_t rt_irq_ring[RT_IRQ_RING];
/* Ticks during a long service: a tick posted while the newest entry is a tick the guest has
 * not reached yet (not the head) is counted onto it, so a run of ticks takes two entries and
 * every tick is delivered in order; the head's count is the takers' only (machine.c
 * irq_take), the newest entry's the poster's, so neither needs interrupts disabled. An entry
 * appended has its count 0. A post to a full ring is a stop at the next poll point.
 * Platforms post through rt_irq_post. (RT_IRQ_COUNTED) */
#if RT_IRQ_COUNTED
extern volatile uint16_t rt_irq_more[RT_IRQ_RING];
extern volatile uint32_t rt_irq_counted;    /* ticks counted onto an entry (fixtures) */
void rt_irq_post(uint8_t vector);
#endif
extern volatile uint8_t rt_irq_tail;
extern volatile uint8_t rt_irq_pending;
#define RT_RAISE_IRQ() (rt_irq_pending = 1, *(volatile uint8_t *)&G_IRQ = 1)
void rt_bios_int08(void);
void rt_bios_int15(void);       /* a guest INT 15h intercept's chain (machine.c) */
/* Asynchronous IRQ0: the platform's tick interrupt calls rt_irq_interrupt (rt_entry.s) when
 * rt_irq0_ready, else posts vector 08h; production then runs the posted ticks it may take
 * (rt_irq0_take). rt_irq0_running: a handler runs (either entry); rt_irq_mask: runtime
 * services in progress; rt_opl_pair: the main thread's OPL index/data pair is open;
 * rt_irq_hold: a generated non-atomic sync instruction runs. */
extern volatile uint8_t rt_irq0_running, rt_irq_mask, rt_opl_pair, rt_irq_hold, rt_irq_interrupting;
extern volatile uint8_t rt_key_hook_running;    /* machine.c rt_key_hook_enter/leave */
int rt_irq0_ready(void);
int rt_irq0_take(void);
uint32_t rt_irq0_owed(void);   /* deliveries run and posted: po_tick's count (machine.c) */
#if RT_IRQ0_BIOS_TICK
int rt_irq0_bios_tick(void);   /* production: the BIOS INT 08h at the platform's tick (port.h) */
#endif
void rt_irq_interrupt(void);
/* Production IRQ 7 at the end of a DSP block (machine.c, RT_DEV_DSP): run from the
 * platform's block timer as IRQ0's handler is (rt_irq7_interrupt). */
extern volatile uint32_t rt_irq7_runs;
int rt_irq7_ready(void);
void rt_irq7_interrupt(void);
/* The DSP's IRQ 7 line in production (DERIVED from DOSBox-X): raised by the platform's block
 * timer at the block's end, taken while the PIC leaves IRQ 7 unmasked, latched while it masks
 * it (a driver's stop may mask it under CLI and its next block start unmask it), lowered by
 * a 22Eh read (ports.c) or the delivery. Lockstep posts the reference's IRQ 7 instead.
 * (RT_DSP_OWED; otherwise a block's end is taken as the block stopping, rt_sb_playing 0) */
#if RT_DSP_OWED
extern volatile uint8_t rt_irq7_line;
#endif
/* Production IRQ 1 to the program's own INT 09h handler (machine.c, RT_IRQ1_GUEST): run
 * from the platform's tick as IRQ0's handler is (rt_irq1_interrupt). */
extern volatile uint32_t rt_irq1_runs;
int rt_irq1_ready(void);
void rt_irq1_interrupt(void);
int rt_key_pending(void);
#if RT_DSP_CARD
uint8_t rt_pic_masked(uint8_t irq);
/* The DSP's IRQ 7 with RT_DSP_CARD (machine.c; platform.h plat_sb_block, plat_sb_irq): posted
 * outside the tick ring by counting rt_irq7_tail, then RT_RAISE_IRQ, and taken at a poll
 * point after the ring (IRQ0 and IRQ1 are the PIC's higher priorities). As the reference's
 * DOSBox-X raises it (DERIVED: sblaster.cpp SB_RaiseIRQ, the 22Eh read; pic.cpp): a raise
 * latches at the PIC while 21h masks IRQ 7 and is taken once unmasked (ports.c, the 21h
 * write: rt_irq7_unmasked); reading 22Eh lowers it, dropping a raise not yet taken
 * (rt_irq7_ack): a block that ends during a driver's stop (IRQ 7 masked, then 22Eh read) is
 * never delivered. */
extern volatile uint8_t rt_irq7_tail;
void rt_irq7_ack(void);
void rt_irq7_unmasked(void);
#else
int rt_pic_masked(uint8_t irq);
#endif
void rt_irq_abort(void) __attribute__((noreturn));
/* IRQ0 entry (rt_entry.s rt_irq_async): the guest handler of IVT 08h runs on a private
 * guest stack, below a frame whose CS:IP is this sentinel (the port's RT_IRQ_SS:RT_IRQ_SP:
 * backed, outside the compared RAM, unused by the reference); the interrupted registers,
 * state block and rt_r are restored after it. */
extern uint8_t rt_irq_saved[RT_STATE_BYTES + sizeof(struct rt_regs)];

/* A guest call (machine.c rt_call_guest; the translator's guest-calls.csv entries): from C
 * with rt_r and the state block current; both are restored after it. rt_call_guest_regs
 * (rt_entry.s) only loads the guest registers and runs the entry. Not with RT_EMS_GUARDS
 * or RT_EMS_MERGED_ALIASES. */
extern volatile uint8_t rt_guest_calls;
void rt_call_guest(void (*entry)(void));
void rt_call_guest_regs(void (*entry)(void));

/* Frame bench: set by the platform at startup, never in release or fixture runs. PIT ticks
 * then follow guest progress instead of a timer, so every build does the same guest work:
 * - RT_BENCH_FRAME_TICKS per RT_BENCH_FRAME_SERVICES runtime services, spread over them;
 * - in a spin (RT_BENCH_SPIN or more consecutive visits with IF set to one loop-head poll
 *   point, other sync points not counted): one per RT_BENCH_POLLS such visits. Poll visits
 *   are watched from each service, PIT channel 0 reload or such tick, for at most
 *   RT_BENCH_WATCH visits outside spins and until a spin ends.
 * The counts are the port's (port_config.h), from its own measurements. */
extern uint8_t rt_bench;
void rt_bench_watch(void);

/* input.c: the platform appends keyboard events (PC set 1 scan code, bit 7 break,
 * RT_KEY_E0 for E0-prefixed keys), in sync builds (RT_SYNC: host, replay, bench) one per
 * 09h interrupt it posts; production posts none and rt_int_c drains them at service entry
 * with IF set */
#define RT_KEY_RING 16
#define RT_KEY_E0 0x100
extern volatile uint16_t rt_key_ring[RT_KEY_RING];
extern volatile uint8_t rt_key_tail;
void rt_input_init(void);
#if RT_KEY_INT15
void rt_keyboard_irq(uint16_t cs, uint16_t ip);
#if RT_INT67_FAST
uint32_t rt_keyboard_drain(uint16_t cs, uint16_t ip);
#else
void rt_keyboard_drain(uint16_t cs, uint16_t ip);
#endif
#else
/* Without the intercept (RT_KEY_INT15 0) no guest code runs for a key: no CS:IP. */
void rt_keyboard_irq(void);
void rt_keyboard_drain(void);
#endif
/* RT_IRQ1_GUEST: IRQ 1 to the program's own INT 09h handler, which reads port 60h: the next
 * event's byte latched in the keyboard controller first (ports.c) */
void rt_keyboard_latch(uint16_t cs, uint16_t ip);
void rt_kbc_latch(uint8_t v);
int rt_kbc_full(void);
/* The BIOS INT 09h's call of a guest INT 15h keyboard intercept (machine.c, rt_entry.s
 * rt_key_hook): the interrupted CS:IP and the scan code in, AL and CF out; the handler runs
 * as a hardware interrupt's (rt_irq0_running). */
extern uint16_t rt_hook_cs, rt_hook_ip;
extern uint8_t rt_hook_al, rt_hook_cf;
void rt_key_hook(void);
int rt_guest_vector(uint8_t vector);
int rt_key_available(void);
#if RT_KEY_READS
/* A read that waits for a key (input.c): returns with one buffered, or stops with `what`. */
void rt_key_wait(const char *what, uint8_t vector, uint16_t cs, uint16_t ip);
#endif
#if RT_KEY_IDLE
extern volatile uint32_t rt_key_polls;   /* input.c: the guest's keyboard polls */
#if RT_KEY_WAITS
extern volatile uint32_t rt_key_waits;   /* input.c: console reads that waited for a key */
#endif
/* rt_idle (rt_entry.s): one replayed interrupt of the reference's DOS idle wait at
 * RT_IDLE_SEG:RT_IDLE_OFF, RT_IDLE_DEPTH bytes below the INT 21h caller's SP (DOSBox-X's
 * INT 21h and INT 28h frames, the port's measurement); 1 if one was posted. */
int rt_idle(void);
extern uint16_t rt_idle_cs, rt_idle_ip;
extern uint8_t rt_idle_posted;
#endif
uint16_t rt_key_take(void);
void rt_int16(void);
void rt_int33(void);

/* ports.c */
extern volatile uint32_t rt_irq0_runs, rt_irq0_bios;  /* machine.c: IRQ0 deliveries */
extern uint32_t rt_pit_divisor;    /* channel 0 reload, 1..65536 */
extern uint8_t rt_opl[256];         /* AdLib registers as written (rt_entry.s rt_out8) */
extern uint8_t rt_opl_index;
/* Key-on edges, wrapping (the FM re-hoster's FM_KEYS counts): 0-8 per channel; in rhythm mode
 * 9 any drum's, 10 + b drum bit b's (BDh bits 0-4 rising) */
extern uint8_t rt_opl_keyon[15];
/* Per channel, and 9 the drums: rt_irq0_runs at its last key-on edge (rt_entry.s), the guest
 * timer tick a platform can place the restart at within the next field (a timer faster than the
 * field keeps its rhythm); not in the snapshot. */
extern uint32_t rt_opl_keyon_at[10];
#if RT_OPL_CAPTURE
/* The port's effect capture (RT_OPL_CAPTURE): while rt_sfx_capturing, rt_out8 passes each OPL
 * data write to rt_sfx_write (index register, value) instead of the register file. */
extern volatile uint8_t rt_sfx_capturing;
void rt_sfx_write(uint32_t reg, uint32_t value);
#endif
extern uint16_t rt_deliver_cs, rt_deliver_ip;
extern void *rt_deliver_code;
extern uint8_t rt_sb_playing;       /* ports.c: block ends owed, raised or not; each IRQ 7 takes one */
extern uint8_t rt_sb_speaker;       /* ports.c: DSP D1h on, D3h off (Paula speech volume) */
#if RT_DSP_CARD
extern uint8_t rt_sb_f2;            /* ports.c: DSP F2h raised IRQ 7; its delivery clears it */
extern uint8_t rt_sb_paused;        /* ports.c: DSP D0h paused, D4h continued */
#endif
/* Gameport (port 201h, RT_DEV_GAMEPORT), set by the platform before rt_start: 0 answers as
 * an absent joystick; 1 is stick A, whose axis one-shots time out after rt_joystick_axis[]
 * (X, Y) reads following the trigger and whose buttons are rt_joystick_buttons (bit 0
 * button 1, bit 1 button 2). */
extern uint8_t rt_joystick;
extern volatile uint16_t rt_joystick_axis[2];
extern volatile uint8_t rt_joystick_buttons;
/* RT_GAMEPORT_TICKED: the 201h reads numbered from 1 over the run; the read numbered
 * rt_joystick_tick_read (0: none) calls plat_joystick_tick (platform.h) first. */
extern volatile uint32_t rt_joystick_reads, rt_joystick_tick_read;

/* Hardware-sprite pointer (pointer.c). At each present, shown: the guest's pointer was
 * complete in VGA memory and is masked out of the frame; then its top-left pixel (position
 * + hotspot), size, shape (image offset in the guest's data segment, pixels RT_POINTER_SIZE
 * per row, RT_POINTER_TRANSPARENT transparent), its colour besides RT_POINTER_FILL and its
 * hotspot. The masked box (ends exclusive; y1 0: none) is presented from VGA memory again at
 * the next present (video.c). */
#define RT_POINTER_SIZE 16
struct rt_pointer {
    uint8_t shown, w, h, other;
    int16_t x, y;
    uint16_t image;
    uint16_t masked_x0, masked_y0, masked_x1, masked_y1;
    uint8_t pixels[RT_POINTER_SIZE * RT_POINTER_SIZE];
    int8_t hot_x, hot_y;
};
extern struct rt_pointer rt_pointer;
extern uint32_t rt_pointer_field;    /* rt_fields at the last present with `shown` */
extern uint16_t rt_pointer_ds;       /* the guest's data segment, from the tracker's exit (HLE pointer_tracked); 0 before */
extern uint8_t rt_pointer_sprite;    /* set by a platform that shows the pointer as sprites */
#if RT_PRESENT_WINDOW
void rt_pointer_mask(void);     /* into video memory, put back by rt_pointer_unmask */
void rt_pointer_unmask(void);
#else
void rt_pointer_mask(uint8_t *frame);  /* with RT_PRESENT_PATCH: masked into frame in mode 0Eh only */
#endif
#if RT_PRESENT_PATCH
/* Mode 13h: the masked pixels into a guest-order box at (x0, y0), stride bytes a row. */
void rt_pointer_patch(uint8_t *box, int16_t x0, int16_t y0, uint16_t stride);
#endif
/* Lead (pointer.c): AX=0Bh's motion (input.c), the tracker's exit (HLE pointer_tracked;
 * rt_pointer_predicted: valid, x, y the lead predicted for it, for a host harness), and at
 * the vertical blank the guest position with the motion it has not applied, `dx`, `dy` the
 * platform's counts not yet taken by INT 33h. */
extern int16_t rt_mickey_x, rt_mickey_y;
extern int16_t rt_pointer_predicted[3];
void rt_pointer_open(void);
void rt_pointer_close(void);
void rt_pointer_read(int16_t mx, int16_t my);
void rt_pointer_tracked(void);
void rt_pointer_lead(int32_t dx, int32_t dy, int16_t *x, int16_t *y);
/* At each vertical blank, `shown` of the frame on display: the sprites' visibility, which
 * follows it once it has held at two blanks in a row (a field). */
uint8_t rt_pointer_visible(uint8_t shown);

#ifdef RT_RESUME
/* Host lockstep resume (snapshot.c, RT_RESUME): the runtime's state by field. Each module
 * names its fields to `f`, saving or loading; with `saving` it returns non-zero where its
 * state cannot be saved (RT_UNSAVED_*). Not saved: caches the load leaves empty (rt_lookup's,
 * the cell walk's) and pointers the new image keeps (rt_guest, rt_deliver_code). The port's
 * own modules' functions follow the runtime's (port.h RT_RESUME_PORT_FIELDS). */
typedef void rt_field_fn(void *ctx, const char *name, volatile void *field, uint32_t bytes);
#define RT_UNSAVED_SEARCH 1     /* a directory search is open */
#define RT_UNSAVED_STOP 2       /* a stop raised at interrupt level is pending */
#define RT_UNSAVED_HANDLER 3    /* an IRQ0 handler or a runtime service runs */
#define RT_UNSAVED_CAPTURE 4    /* an effect capture runs */
#define RT_UNSAVED_IRQ7 5       /* an IRQ 7 is posted, not yet taken */
int rt_machine_fields(rt_field_fn *f, void *ctx, int saving);
int rt_dos_fields(rt_field_fn *f, void *ctx, int saving);
int rt_ems_fields(rt_field_fn *f, void *ctx, int saving);
int rt_input_fields(rt_field_fn *f, void *ctx, int saving);
int rt_ports_fields(rt_field_fn *f, void *ctx, int saving);
int rt_video_fields(rt_field_fn *f, void *ctx, int saving);
#if RT_OPL_CAPTURE
int rt_sfx_fields(rt_field_fn *f, void *ctx, int saving);   /* the port's effect capture */
#endif
/* The fields into out[room]: the bytes used; 0 when they do not fit, else -RT_UNSAVED_* (as
 * uint32_t) when the state cannot be saved. */
uint32_t rt_snapshot_save(uint8_t *out, uint32_t room);
/* Back from in[bytes] (rt_snapshot_save's): 0, else the 1-based index of the first field
 * whose name or size differs from this runtime's (or that is missing), or -1 for another
 * version. */
int32_t rt_snapshot_load(const uint8_t *in, uint32_t bytes);
#endif

/* stop: report and halt, never resumes */
void rt_stop(const char *what, uint32_t a, uint32_t b) __attribute__((noreturn));
void rt_unsupported(const char *what, uint16_t vector, uint16_t cs, uint16_t ip) __attribute__((noreturn));
void rt_log(const char *s);
void rt_log_hex(const char *label, uint32_t v);

#endif
