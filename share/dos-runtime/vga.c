/* VGA memory and registers for unchained mode 13h (RT_VIDEO_PLANAR): four 64 KiB planes
 * behind A0000h-AFFFFh, as DOSBox-X's src/hardware/vga_memory.cpp (the reference) addresses
 * and stores them (plane p of offset a at byte 4a + p, so a row of unchained pixels is a
 * run of bytes in order, and the planes are DOSBox-X's VRAM byte for byte): chained
 * (sequencer memory mode bit 3, the BIOS mode set's 0Eh) byte a is plane a & 3 at offset
 * a & ~3, no latch; unchained (06h) byte a is offset a in the planes the map mask selects,
 * every read loading the four latches and answering the read map's plane, every write
 * through the graphics controller's write mode 0 (set/reset, rotate, function, bit mask; a
 * bit mask 00h copies the latches). Registers: sequencer 02h and 04h; graphics 04h, 05h,
 * 06h and 08h; CRTC 09h, 0Ch/0Dh (the start address, a page flip), 14h and 17h, each with
 * the values the port's whitelist allows (port.h RT_VGA_*_OK). Any other register or value
 * stops.
 *
 * Generated code reaches the model through rt_entry.s rt_ega_* at the video memory sites
 * the reference traced (the translator's VGA device lowering): an operand's guest RAM bytes
 * are the bounce (a read puts the model's byte there, a write takes the byte the
 * instruction stored), string instructions run here element by element. A word is two byte
 * accesses, low first, as DOSBox-X's.
 *
 * Without RT_VIDEO_PLANAR (chained mode 13h in guest RAM, video.c) only the registers are
 * here: the same whitelist, the memory mode kept chained (bit 3; unchained stops), the CRTC
 * start; the mode set's register values. Without RT_DEV_VGA nothing is here: the VGA's
 * registers are not modelled (ports.c stops on them). */
#include "runtime.h"
#include "platform.h"

#if RT_DEV_VGA

#define VGA_BASE 0xa0000u
#define VGA_WINDOW 0x10000u

#if RT_VIDEO_PLANAR
__attribute__((aligned(4))) uint8_t *rt_vga_planes;
#endif
__attribute__((aligned(4))) struct rt_vga_regs rt_vga_regs;   /* latch[] long-aligned */
/* A port's native routines may read the sequencer index as the struct's first byte. */
_Static_assert(__builtin_offsetof(struct rt_vga_regs, seq_index) == 0, "seq_index first");
#if RT_VIDEO_PLANAR
volatile uint8_t rt_vga_dirty;
/* A byte per 8 plane offsets (32 pixels of an unchained row) written since
 * rt_vga_rows last ran; rt_vga_rows converts every row while `rows_valid` is 0
 * (the mode set, chained memory, a start not a multiple of 8, a new start). */
__attribute__((aligned(4))) uint8_t rt_vga_blocks[VGA_WINDOW / 8];
static uint8_t rows_valid;
static uint16_t rows_start;

static inline int in_window(uint32_t a)
{
    return a - VGA_BASE < VGA_WINDOW;
}

/* Byte a chained is plane a & 3 at offset a & ~3, byte (a & ~3) << 2 | (a & 3). */
#define CHAINED(a) rt_vga_planes[((uint32_t)(a) & ~3u) << 2 | ((a) & 3)]

/* An offset's four plane bytes as one long, plane 0 the most significant. */
#define CELL(off) (((uint32_t *)rt_vga_planes)[off])

static inline uint32_t latches(void)
{
    uint32_t l;
    __builtin_memcpy(&l, rt_vga_regs.latch, 4);
    return l;
}

/* Bit p of a plane mask as plane p's byte of a cell. */
static const uint32_t expand[16] = {
    0x00000000, 0xff000000, 0x00ff0000, 0xffff0000, 0x0000ff00, 0xff00ff00, 0x00ffff00, 0xffffff00,
    0x000000ff, 0xff0000ff, 0x00ff00ff, 0xffff00ff, 0x0000ffff, 0xff00ffff, 0x00ffffff, 0xffffffff,
};

/* The write logic's register-derived longs, set wherever a register they
 * read is written (derive). */
static struct {
    uint32_t planes, mask, esr, set_reset;
    uint8_t function, count;
} wr;

static inline int chained(void)
{
    return rt_vga_regs.memory_mode & 8;
}

/* rt_entry.s rt_ega_string's own STOSB and MOVSB to A000h: while unchained
 * with the write logic a plain store (no set/reset, rotation or function,
 * bit mask FFh), the byte to rt_vga_fast_planes of the offset's cell. */
uint8_t rt_vga_fast;
uint32_t rt_vga_fast_planes;
/* The translator's inline single MOVSB/STOSB to A000h:
 * while rt_vga_fast with exactly one plane selected, rt_vga_planes plus that
 * plane's byte in a cell (0-3), so offset a's byte is at 4a past it; else 0,
 * as before the mode set (no planes). */
uint8_t *rt_vga_plane1;

static void derive(void)
{
    struct rt_vga_regs *g = &rt_vga_regs;
    wr.planes = expand[g->map_mask & 15];
    wr.mask = g->bit_mask * 0x01010101u;
    wr.esr = expand[g->enable_set_reset & 15];
    wr.set_reset = expand[g->set_reset & 15] & wr.esr;
    wr.function = (uint8_t)(g->data_rotate >> 3 & 3);
    wr.count = g->data_rotate & 7;
    rt_vga_fast = !chained() && wr.mask == ~0u && !wr.esr && !wr.function && !wr.count;
    rt_vga_fast_planes = wr.planes;
    static const uint8_t one[16] = {0x80, 0, 1, 0x80, 2, 0x80, 0x80, 0x80,
                                    3, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80};
    uint8_t plane = one[g->map_mask & 15];
    rt_vga_plane1 = rt_vga_fast && rt_vga_planes && plane < 4 ? rt_vga_planes + plane : 0;
}

static uint8_t vga_read(uint32_t off)
{
    struct rt_vga_regs *g = &rt_vga_regs;
    if (chained()) {
        return CHAINED(off);
    }
    uint32_t cell = CELL(off);
    __builtin_memcpy(g->latch, &cell, 4);
    if (!(g->mode & 8)) {
        return g->latch[g->read_map & 3];
    }
    uint8_t differ = 0;      /* read mode 1: 1 where every cared plane equals colour compare */
    for (int p = 0; p < 4; ++p) {
        if (g->color_dont_care >> p & 1) {
            differ |= (uint8_t)(g->latch[p] ^ (g->color_compare >> p & 1 ? 0xff : 0));
        }
    }
    return (uint8_t)~differ;
}

/* Write mode 0 for the four planes at once: every step is per bit, so a
 * plane's byte of the cell is that plane's write. */
static inline uint32_t alu(uint32_t d, uint32_t latch, uint8_t function, uint32_t mask)
{
    switch (function) {
    case 0: return (d & mask) | (latch & ~mask);
    case 1: return (d | ~mask) & latch;
    case 2: return (d & mask) | latch;
    default: return (d & mask) ^ latch;
    }
}

static inline __attribute__((always_inline)) void vga_write(uint32_t off, uint8_t v)
{
    rt_vga_dirty = 1;
    rt_vga_blocks[off >> 3] = 1;
    if (chained()) {
        CHAINED(off) = v;
        return;
    }
    uint8_t rotated = (uint8_t)(v >> wr.count | v << ((8 - wr.count) & 7));
    uint32_t d = (rotated * 0x01010101u & ~wr.esr) | wr.set_reset;
    uint32_t r = alu(d, latches(), wr.function, wr.mask);
    CELL(off) = (CELL(off) & ~wr.planes) | (r & wr.planes);
}

/* rt_ega_read8/16 (rt_entry.s): the n bytes from linear `a`; those in the
 * window hold the model's read afterwards. */
void rt_ega_read_c(uint32_t a, uint32_t n)
{
    for (; n; --n, ++a) {
        if (in_window(a)) {
            *(rt_guest - a) = vga_read(a - VGA_BASE);
        }
    }
}

/* rt_ega_write8/16: the bytes the instruction stored at `a`, through the
 * model's write logic. */
void rt_ega_write_c(uint32_t a, uint32_t n)
{
    for (; n; --n, ++a) {
        if (in_window(a)) {
            vga_write(a - VGA_BASE, *(rt_guest - a));
        }
    }
}

static inline __attribute__((always_inline)) uint8_t get(uint32_t a)
{
    return in_window(a) ? vga_read(a - VGA_BASE) : rd8(a);
}

static inline __attribute__((always_inline)) void put(uint32_t a, uint8_t v)
{
    if (in_window(a)) {
        vga_write(a - VGA_BASE, v);
    } else {
        wr8(a, v);
    }
}

enum { OP_MOVS, OP_STOS, OP_LODS, OP_CMPS, OP_SCAS };

/* Whether offsets in segment `seg` reach the window: 1 every one (A000h),
 * 0 none (the segment's 64 KiB wholly outside it), -1 it depends. */
static int segment_reach(uint16_t seg)
{
    uint32_t base = (uint32_t)seg << 4;
    if (base == VGA_BASE) {
        return 1;
    }
    return base + 0xffffu < VGA_BASE || base >= VGA_BASE + VGA_WINDOW ? 0 : -1;
}

/* rt_ega_string: d = op | width << 8 | rep << 16 | source segment << 24
 * (the translator's EGA_STRING; 0-3 DS, ES, SS, CS). 0: no element
 * reaches the window (the instruction then runs as lowered); else it ran,
 * the registers in rt_r. */
int rt_ega_string_c(uint32_t d)
{
    uint8_t op = (uint8_t)d, w = (uint8_t)(d >> 8), rep = (uint8_t)(d >> 16), seg = (uint8_t)(d >> 24);
    uint16_t n = rep ? rt_r.cx : 1;
    int src = op == OP_MOVS || op == OP_LODS || op == OP_CMPS, dst = op != OP_LODS;
    uint16_t sseg = seg == 0 ? G_DS : seg == 1 ? G_ES : seg == 2 ? G_SS : 0;
    int16_t step = (int16_t)(G_DF ? -w : w);
    int s_reach = src ? segment_reach(sseg) : 0, d_reach = dst ? segment_reach(G_ES) : 0;
    int reaches = n && (s_reach > 0 || d_reach > 0);
    if (!reaches && (s_reach < 0 || d_reach < 0)) {
        for (uint16_t k = 0, si = rt_r.si, di = rt_r.di; k < n && !reaches; ++k) {
            for (uint8_t b = 0; b < w; ++b) {
                reaches |= (src && in_window(lin(sseg, (uint16_t)(si + b)))) ||
                           (dst && in_window(lin(G_ES, (uint16_t)(di + b))));
            }
            si = (uint16_t)(si + step);
            di = (uint16_t)(di + step);
        }
    }
    if (!reaches) {
        return 0;
    }
    if (seg == 3 || op == OP_CMPS || op == OP_SCAS) {
        rt_stop("VGA string instruction outside the surface (op, descriptor)", op, d);
    }
    if (w == 1) {
        /* Bytes: the same elements in the same order, the bases hoisted. */
        uint32_t sbase = (uint32_t)sseg << 4, dbase = (uint32_t)G_ES << 4;
        uint16_t si = rt_r.si, di = rt_r.di;
        uint8_t al = (uint8_t)rt_r.ax;
        switch (op) {
        case OP_STOS:
            for (; n; --n, di = (uint16_t)(di + step)) {
                put(dbase + di, al);
            }
            break;
        case OP_MOVS:
            for (; n; --n, si = (uint16_t)(si + step), di = (uint16_t)(di + step)) {
                put(dbase + di, get(sbase + si));
            }
            break;
        default:        /* OP_LODS */
            for (; n; --n, si = (uint16_t)(si + step)) {
                al = get(sbase + si);
            }
            rt_r.ax = (uint16_t)((rt_r.ax & 0xff00) | al);
            break;
        }
        rt_r.si = src ? si : rt_r.si;
        rt_r.di = dst ? di : rt_r.di;
        if (rep) {
            rt_r.cx = 0;
        }
        return 1;
    }
    for (; n; --n) {
        uint8_t v[2];
        for (uint8_t b = 0; b < w; ++b) {
            v[b] = op == OP_STOS ? (uint8_t)(rt_r.ax >> (8 * b)) : get(lin(sseg, (uint16_t)(rt_r.si + b)));
        }
        if (op == OP_LODS) {
            rt_r.ax = w == 1 ? (uint16_t)((rt_r.ax & 0xff00) | v[0]) : (uint16_t)(v[1] << 8 | v[0]);
        } else {
            for (uint8_t b = 0; b < w; ++b) {
                put(lin(G_ES, (uint16_t)(rt_r.di + b)), v[b]);
            }
        }
        if (src) {
            rt_r.si = (uint16_t)(rt_r.si + step);
        }
        if (dst) {
            rt_r.di = (uint16_t)(rt_r.di + step);
        }
    }
    if (rep) {
        rt_r.cx = 0;
    }
    return 1;
}

#endif

/* Sequencer (3C4h/3C5h), graphics controller (3CEh/3CFh) and CRTC (3D4h/3D5h). */
#if RT_VIDEO_PLANAR
#define DERIVE() derive()
#define SEQ_MEMORY_OK(v) RT_VGA_SEQ_MEMORY_OK(v)
#else
/* Chained: no write logic to derive, and the memory stays chained (chain 4). */
#define DERIVE() ((void)0)
#define SEQ_MEMORY_OK(v) (RT_VGA_SEQ_MEMORY_OK(v) && ((v) & 8))
#endif
static void sequencer(uint8_t v)
{
    struct rt_vga_regs *g = &rt_vga_regs;
    if (g->seq_index == 2 && !(v & 0xf0)) {
        g->map_mask = v;
        DERIVE();
    } else if (g->seq_index == 4 && SEQ_MEMORY_OK(v)) {
        g->memory_mode = v;
        DERIVE();
    } else {
        rt_stop("VGA sequencer register outside the surface (index, value)", g->seq_index, v);
    }
}

static void graphics(uint8_t v)
{
    struct rt_vga_regs *g = &rt_vga_regs;
    switch (g->gc_index) {
    case 4:
        if (v <= 3) {
            g->read_map = v;
            return;
        }
        break;
    case 5:
        if (RT_VGA_GC_MODE_OK(v)) {
            g->mode = v;
            return;
        }
        break;
    case 6:
        if (RT_VGA_GC_MISC_OK(v)) {
            g->misc = v;
            return;
        }
        break;
    case 8:
        g->bit_mask = v;
        DERIVE();
        return;
    }
    rt_stop("VGA graphics register outside the surface (index, value)", g->gc_index, v);
}

/* The CRTC start; in chained mode 13h a change moves the shown frame (video.c). */
static void start_write(uint16_t start)
{
#if !RT_VIDEO_PLANAR
    if (start != rt_vga_regs.start) {
        rt_vga_regs.start = start;
        rt_video_start_moved();
        return;
    }
#endif
    rt_vga_regs.start = start;
}

static void crtc(uint8_t v)
{
    struct rt_vga_regs *g = &rt_vga_regs;
    switch (g->crtc_index) {
    case 0x09: if (RT_VGA_CRTC_MAX_SCAN_OK(v)) { g->max_scan = v; return; } break;
    case 0x0c: start_write((uint16_t)((g->start & 0x00ff) | v << 8)); return;
#if RT_FRAME_CRTC_START
    case 0x0d: start_write((uint16_t)((g->start & 0xff00) | v)); rt_video_start(); return;
#else
    case 0x0d: start_write((uint16_t)((g->start & 0xff00) | v)); return;
#endif
    case 0x14: if (RT_VGA_CRTC_UNDERLINE_OK(v)) { g->underline = v; return; } break;
    case 0x17: if (RT_VGA_CRTC_MODE_OK(v)) { g->mode_control = v; return; } break;
    }
    rt_stop("VGA CRTC register outside the surface (index, value)", g->crtc_index, v);
}

/* 1 if `port` is the model's; a word out is the index, then the data. */
int rt_vga_out(uint32_t port, uint32_t value, uint32_t width)
{
    struct rt_vga_regs *g = &rt_vga_regs;
    uint8_t v = (uint8_t)value, hi = (uint8_t)(value >> 8);
    switch (port) {
    case 0x3c4: g->seq_index = v; if (width == 16) sequencer(hi); return 1;
    case 0x3ce: g->gc_index = v; if (width == 16) graphics(hi); return 1;
    case 0x3d4: g->crtc_index = v; if (width == 16) crtc(hi); return 1;
    case 0x3c5: if (width == 8) { sequencer(v); return 1; } break;
    case 0x3cf: if (width == 8) { graphics(v); return 1; } break;
    case 0x3d5: if (width == 8) { crtc(v); return 1; } break;
    }
    return 0;
}

/* The data registers a game reads back (read-modify-writes); -1 for another
 * port or register. */
int rt_vga_in(uint32_t port)
{
    struct rt_vga_regs *g = &rt_vga_regs;
    switch (port) {
    case 0x3c5: if (g->seq_index == 4) return g->memory_mode; break;
    case 0x3cf:
        if (g->gc_index == 5) return g->mode;
        if (g->gc_index == 6) return g->misc;
        break;
    case 0x3d5:
        if (g->crtc_index == 0x09) return g->max_scan;
        if (g->crtc_index == 0x14) return g->underline;
        if (g->crtc_index == 0x17) return g->mode_control;
        break;
    default:
        return -1;
    }
    rt_stop("VGA register read outside the surface (port, index)", port,
            port == 0x3c5 ? g->seq_index : port == 0x3cf ? g->gc_index : g->crtc_index);
}

#if RT_VIDEO_PLANAR
/* The display state rt_vga_frame converts: chained, or unchained in byte
 * mode (a mode switch may pass through unchained memory with the BIOS's
 * doubleword CRTC between its writes). */
int rt_vga_displayable(void)
{
    return chained() || (rt_vga_regs.underline == 0x00 && rt_vga_regs.mode_control == 0xe3);
}

/* The displayed page as 320x200 chunky pixels (`out` long-aligned): chained,
 * byte y * 320 + x; unchained (byte mode, CRTC 14h 00h, 17h E3h), plane x & 3
 * at start + y * 80 + x / 4 (the offset register 28h as the mode set leaves
 * it), wrapping at 64 KiB. */
void rt_vga_frame(uint8_t *out)
{
    struct rt_vga_regs *g = &rt_vga_regs;
    if (chained()) {
        for (uint32_t a = 0; a < 64000; ++a) {
            out[a] = CHAINED(a);
        }
        return;
    }
    if (g->underline != 0x00 || g->mode_control != 0xe3) {
        rt_stop("VGA unchained display outside byte mode (14h, 17h)", g->underline, g->mode_control);
    }
    /* Four pixels a plane offset: one aligned long per offset, in order. */
    const uint32_t *planes = (const uint32_t *)rt_vga_planes;
    uint32_t *to = (uint32_t *)out;
    for (uint32_t y = 0; y < 200; ++y) {
        uint32_t row = (uint32_t)(g->start + y * 80u) & 0xffff;
        if (row <= 0x10000u - 80) {
            const uint32_t *from = planes + row;
            for (uint32_t x = 0; x < 80; ++x) {
                *to++ = *from++;
            }
        } else {
            for (uint32_t x = 0; x < 80; ++x) {
                *to++ = planes[(row + x) & 0xffff];
            }
        }
    }
}

/* The displayed page into `out` as rt_vga_frame converts it, only the 32-pixel
 * groups of rows written since the last call (rt_vga_blocks, then cleared) and
 * those of the box x0, y0, x1, y1 (ends exclusive; the pointer drawn into `out`
 * at the last present); every row when the marks cannot place a row. The
 * converted groups as rectangles in `rects` (200), rows with equal columns
 * merged; their count. */
int32_t rt_vga_rows(uint8_t *out, struct plat_rect *rects, const uint16_t box[4])
{
    struct rt_vga_regs *g = &rt_vga_regs;
    uint32_t *marks = (uint32_t *)rt_vga_blocks;
    if (chained() || (g->start & 7) || !rows_valid || g->start != rows_start) {
        rt_vga_frame(out);
        for (uint32_t k = 0; k < VGA_WINDOW / 32; ++k) {
            marks[k] = 0;
        }
        rows_valid = !chained() && !(g->start & 7);
        rows_start = g->start;
        rects[0] = (struct plat_rect){0, 0, 320, 200};
        return 1;
    }
    const uint32_t *planes = (const uint32_t *)rt_vga_planes;
    uint32_t *to = (uint32_t *)out;
    uint16_t box_lo = box[0] >> 5, box_hi = (uint16_t)((box[2] + 31) >> 5);
    int32_t n = 0;
    for (uint32_t y = 0; y < 200; ++y, to += 80) {
        uint32_t row = (uint32_t)(g->start + y * 80u) & 0xffff;
        uint16_t lo = 10, hi = 0;
        for (uint16_t k = 0; k < 10; ++k) {
            if (rt_vga_blocks[((row >> 3) + k) & (VGA_WINDOW / 8 - 1)]) {
                lo = lo < k ? lo : k;
                hi = (uint16_t)(k + 1);
            }
        }
        if (y >= box[1] && y < box[3] && box_lo < box_hi) {
            lo = lo < box_lo ? lo : box_lo;
            hi = hi > box_hi ? hi : box_hi;
        }
        if (lo >= hi) {
            continue;
        }
        for (uint32_t x = lo * 8u; x < hi * 8u; ++x) {
            to[x] = planes[(row + x) & 0xffff];
        }
        uint16_t x0 = (uint16_t)(lo * 32), x1 = (uint16_t)(hi * 32);
        if (n && rects[n - 1].y1 == y && rects[n - 1].x0 == x0 && rects[n - 1].x1 == x1) {
            rects[n - 1].y1 = (uint16_t)(y + 1);
        } else {
            rects[n++] = (struct plat_rect){x0, (uint16_t)y, x1, (uint16_t)(y + 1)};
        }
    }
    for (uint32_t k = 0; k < VGA_WINDOW / 32; ++k) {
        marks[k] = 0;
    }
    return n;
}

/* INT 10h AX=0013h: the planes cleared, the registers as DOSBox-X's mode set
 * leaves them (chained, map mask 0Fh, graphics mode 40h, misc 05h, bit mask
 * FFh, CRTC 09h 41h, 14h 40h, 17h A3h, start 0; MEASURED: a game's
 * read-modify-writes after it); the latches as they were. */
void rt_vga_mode(void)
{
    if (!rt_vga_planes) {
        rt_vga_planes = plat_alloc(4 * VGA_WINDOW);
        if (!rt_vga_planes) {
            rt_stop("no memory for the VGA planes", 4 * VGA_WINDOW, 0);
        }
    }
    for (uint32_t k = 0; k < VGA_WINDOW; ++k) {
        ((uint32_t *)rt_vga_planes)[k] = 0;
    }
    rows_valid = 0;
    struct rt_vga_regs *g = &rt_vga_regs;
    g->map_mask = 0x0f;
    g->memory_mode = 0x0e;
    g->set_reset = g->enable_set_reset = g->color_compare = g->data_rotate = 0;
    g->read_map = 0;
    g->mode = 0x40;
    g->misc = 0x05;
    g->color_dont_care = 0x0f;
    g->bit_mask = 0xff;
    g->max_scan = 0x41;
    g->underline = 0x40;
    g->mode_control = 0xa3;
    g->start = 0;
    derive();
}
#else
/* INT 10h AX=0013h, chained: the registers as DOSBox-X's mode set leaves them (as the
 * planar model's); video memory is guest RAM, cleared by the mode set (video.c). */
void rt_vga_mode(void)
{
    struct rt_vga_regs *g = &rt_vga_regs;
    g->map_mask = 0x0f;
    g->memory_mode = 0x0e;
    g->set_reset = g->enable_set_reset = g->color_compare = g->data_rotate = 0;
    g->read_map = 0;
    g->mode = 0x40;
    g->misc = 0x05;
    g->color_dont_care = 0x0f;
    g->bit_mask = 0xff;
    g->max_scan = 0x41;
    g->underline = 0x40;
    g->mode_control = 0xa3;
    g->start = 0;
}
#endif
#endif
