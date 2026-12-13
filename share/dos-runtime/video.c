/* INT 10h video BIOS as the reference machine answers it, the DAC, and the display: what
 * the guest drew reaches the platform at the frame boundaries the port selects (port.h
 * RT_FRAME_*):
 * - RT_FRAME_MOUSE_POLL: the game's mouse poll (INT 33h AX=3, once per pass of its loop,
 *   after the frame's drawing) ends a frame: it is presented there if a vertical blank is
 *   due, else at the next blank unless a driver call changed rows first (then the next
 *   poll's frame). Between polls nothing is shown, so an erase and redraw (two driver calls)
 *   never reach the screen apart. Before the first poll and once a second of IRQ0 ticks
 *   passes without one, a frame is published when the outermost driver call returns and
 *   presented at the first vertical blank after that while no driver call runs.
 *   With RT_VRAM_WINDOW there is no graphics driver: every store to the frame is marked
 *   (rt_vram_mark), and the marked rows are the frame: the poll presents them if a blank
 *   is due, else at the next blank; while the game does not poll (none within a second of
 *   IRQ0 ticks, or none yet), a blank presents the rows as they are. DS or SS left at the
 *   frame (rt_vram_ds) marks the whole frame at each present until one finds both off it.
 *   DAC changes, by INT 10h block sets, the mode set or ports 3C8h/3C9h, reach the
 *   platform at the next present or at a blank with no rows to show.
 * - RT_FRAME_CRTC_START: a CRTC start address write (a page flip) presents at once.
 * - Chained mode 13h (RT_VIDEO_PLANAR 0) shows VGA memory from byte CRTC start * 4 on,
 *   wrapping at 64 KiB; a start change shows every row at the next present. With
 *   RT_CRTC_START_PLATFORM the frame is VGA memory from byte 0 and the next present passes
 *   a changed start to plat_crtc_start (no row reconverted).
 * - A screen drawn or faded without a flip is shown at the boundary after a vertical blank,
 *   or as it stands at a vertical blank after a field with no boundary, unless a driver
 *   call published within RT_FRAME_UNFLIPPED_FIELDS fields.
 * The video memory model is the port's (port.h RT_VIDEO_PLANAR): the planar VGA (vga.c),
 * whose written groups are presented; or chained mode 13h in guest RAM, whose rows the
 * graphics stores mark (rt_vram_mark) and of which only the 32-pixel groups whose pixels
 * changed since the last present are presented (compared with the persistent frame); with
 * RT_PRESENT_PATCH the marked rows are presented as they are, from the view (guest memory
 * itself) with the masked pointer as a patch. With RT_DEV_EGA, the EGA's mode 0Eh: the
 * EGA model's planes (ega.c, whose stores mark page 0's bytes) and the attribute palette.
 * A platform that counts vertical blanks may cap the loop at one pass per field
 * (rt_frame_cap). DAC block sets reach the platform at once, as on the VGA (with
 * RT_PALETTE_ROWS after the rows stored before them, rt_palette_rows). The vertical
 * blank's work runs at a poll point or in the platform's field task (an interrupt); `busy`
 * keeps it off the main thread's display path. */
#include "runtime.h"
#include "platform.h"

RT_ALIGNED uint8_t rt_dac[768];            /* 6-bit R, G, B per entry */
#if !RT_VIDEO_PLANAR && !RT_PRESENT_WINDOW && !RT_PRESENT_PATCH
static uint8_t whole;           /* chained: the next present passes every marked group on */
#elif RT_PRESENT_PATCH_COMPARE
/* The view's last presented pixels in its own byte-reversed order (no swap), for the
 * compare: shadow long j is the view's long at view - 64000 + 4j. */
RT_ALIGNED static uint32_t shadow[16000];
static uint8_t shadow_whole;    /* the next present passes every marked group on */
#endif

/* IBM VGA BIOS default 256-colour palette, entries 0-247; mode 13h set leaves
 * 248-255 as they were (zero from power-on). Checked against the reference
 * DAC after the mode set. */
static const uint8_t default_palette[248 * 3] = {
    0x00,0x00,0x00,0x00,0x00,0x2a,0x00,0x2a,0x00,0x00,0x2a,0x2a,0x2a,0x00,0x00,0x2a,0x00,0x2a,0x2a,0x15,0x00,0x2a,0x2a,0x2a,
    0x15,0x15,0x15,0x15,0x15,0x3f,0x15,0x3f,0x15,0x15,0x3f,0x3f,0x3f,0x15,0x15,0x3f,0x15,0x3f,0x3f,0x3f,0x15,0x3f,0x3f,0x3f,
    0x00,0x00,0x00,0x05,0x05,0x05,0x08,0x08,0x08,0x0b,0x0b,0x0b,0x0e,0x0e,0x0e,0x11,0x11,0x11,0x14,0x14,0x14,0x18,0x18,0x18,
    0x1c,0x1c,0x1c,0x20,0x20,0x20,0x24,0x24,0x24,0x28,0x28,0x28,0x2d,0x2d,0x2d,0x32,0x32,0x32,0x38,0x38,0x38,0x3f,0x3f,0x3f,
    0x00,0x00,0x3f,0x10,0x00,0x3f,0x1f,0x00,0x3f,0x2f,0x00,0x3f,0x3f,0x00,0x3f,0x3f,0x00,0x2f,0x3f,0x00,0x1f,0x3f,0x00,0x10,
    0x3f,0x00,0x00,0x3f,0x10,0x00,0x3f,0x1f,0x00,0x3f,0x2f,0x00,0x3f,0x3f,0x00,0x2f,0x3f,0x00,0x1f,0x3f,0x00,0x10,0x3f,0x00,
    0x00,0x3f,0x00,0x00,0x3f,0x10,0x00,0x3f,0x1f,0x00,0x3f,0x2f,0x00,0x3f,0x3f,0x00,0x2f,0x3f,0x00,0x1f,0x3f,0x00,0x10,0x3f,
    0x1f,0x1f,0x3f,0x27,0x1f,0x3f,0x2f,0x1f,0x3f,0x37,0x1f,0x3f,0x3f,0x1f,0x3f,0x3f,0x1f,0x37,0x3f,0x1f,0x2f,0x3f,0x1f,0x27,
    0x3f,0x1f,0x1f,0x3f,0x27,0x1f,0x3f,0x2f,0x1f,0x3f,0x37,0x1f,0x3f,0x3f,0x1f,0x37,0x3f,0x1f,0x2f,0x3f,0x1f,0x27,0x3f,0x1f,
    0x1f,0x3f,0x1f,0x1f,0x3f,0x27,0x1f,0x3f,0x2f,0x1f,0x3f,0x37,0x1f,0x3f,0x3f,0x1f,0x37,0x3f,0x1f,0x2f,0x3f,0x1f,0x27,0x3f,
    0x2d,0x2d,0x3f,0x31,0x2d,0x3f,0x36,0x2d,0x3f,0x3a,0x2d,0x3f,0x3f,0x2d,0x3f,0x3f,0x2d,0x3a,0x3f,0x2d,0x36,0x3f,0x2d,0x31,
    0x3f,0x2d,0x2d,0x3f,0x31,0x2d,0x3f,0x36,0x2d,0x3f,0x3a,0x2d,0x3f,0x3f,0x2d,0x3a,0x3f,0x2d,0x36,0x3f,0x2d,0x31,0x3f,0x2d,
    0x2d,0x3f,0x2d,0x2d,0x3f,0x31,0x2d,0x3f,0x36,0x2d,0x3f,0x3a,0x2d,0x3f,0x3f,0x2d,0x3a,0x3f,0x2d,0x36,0x3f,0x2d,0x31,0x3f,
    0x00,0x00,0x1c,0x07,0x00,0x1c,0x0e,0x00,0x1c,0x15,0x00,0x1c,0x1c,0x00,0x1c,0x1c,0x00,0x15,0x1c,0x00,0x0e,0x1c,0x00,0x07,
    0x1c,0x00,0x00,0x1c,0x07,0x00,0x1c,0x0e,0x00,0x1c,0x15,0x00,0x1c,0x1c,0x00,0x15,0x1c,0x00,0x0e,0x1c,0x00,0x07,0x1c,0x00,
    0x00,0x1c,0x00,0x00,0x1c,0x07,0x00,0x1c,0x0e,0x00,0x1c,0x15,0x00,0x1c,0x1c,0x00,0x15,0x1c,0x00,0x0e,0x1c,0x00,0x07,0x1c,
    0x0e,0x0e,0x1c,0x11,0x0e,0x1c,0x15,0x0e,0x1c,0x18,0x0e,0x1c,0x1c,0x0e,0x1c,0x1c,0x0e,0x18,0x1c,0x0e,0x15,0x1c,0x0e,0x11,
    0x1c,0x0e,0x0e,0x1c,0x11,0x0e,0x1c,0x15,0x0e,0x1c,0x18,0x0e,0x1c,0x1c,0x0e,0x18,0x1c,0x0e,0x15,0x1c,0x0e,0x11,0x1c,0x0e,
    0x0e,0x1c,0x0e,0x0e,0x1c,0x11,0x0e,0x1c,0x15,0x0e,0x1c,0x18,0x0e,0x1c,0x1c,0x0e,0x18,0x1c,0x0e,0x15,0x1c,0x0e,0x11,0x1c,
    0x14,0x14,0x1c,0x16,0x14,0x1c,0x18,0x14,0x1c,0x1a,0x14,0x1c,0x1c,0x14,0x1c,0x1c,0x14,0x1a,0x1c,0x14,0x18,0x1c,0x14,0x16,
    0x1c,0x14,0x14,0x1c,0x16,0x14,0x1c,0x18,0x14,0x1c,0x1a,0x14,0x1c,0x1c,0x14,0x1a,0x1c,0x14,0x18,0x1c,0x14,0x16,0x1c,0x14,
    0x14,0x1c,0x14,0x14,0x1c,0x16,0x14,0x1c,0x18,0x14,0x1c,0x1a,0x14,0x1c,0x1c,0x14,0x1a,0x1c,0x14,0x18,0x1c,0x14,0x16,0x1c,
    0x00,0x00,0x10,0x04,0x00,0x10,0x08,0x00,0x10,0x0c,0x00,0x10,0x10,0x00,0x10,0x10,0x00,0x0c,0x10,0x00,0x08,0x10,0x00,0x04,
    0x10,0x00,0x00,0x10,0x04,0x00,0x10,0x08,0x00,0x10,0x0c,0x00,0x10,0x10,0x00,0x0c,0x10,0x00,0x08,0x10,0x00,0x04,0x10,0x00,
    0x00,0x10,0x00,0x00,0x10,0x04,0x00,0x10,0x08,0x00,0x10,0x0c,0x00,0x10,0x10,0x00,0x0c,0x10,0x00,0x08,0x10,0x00,0x04,0x10,
    0x08,0x08,0x10,0x0a,0x08,0x10,0x0c,0x08,0x10,0x0e,0x08,0x10,0x10,0x08,0x10,0x10,0x08,0x0e,0x10,0x08,0x0c,0x10,0x08,0x0a,
    0x10,0x08,0x08,0x10,0x0a,0x08,0x10,0x0c,0x08,0x10,0x0e,0x08,0x10,0x10,0x08,0x0e,0x10,0x08,0x0c,0x10,0x08,0x0a,0x10,0x08,
    0x08,0x10,0x08,0x08,0x10,0x0a,0x08,0x10,0x0c,0x08,0x10,0x0e,0x08,0x10,0x10,0x08,0x0e,0x10,0x08,0x0c,0x10,0x08,0x0a,0x10,
    0x0b,0x0b,0x10,0x0c,0x0b,0x10,0x0d,0x0b,0x10,0x0f,0x0b,0x10,0x10,0x0b,0x10,0x10,0x0b,0x0f,0x10,0x0b,0x0d,0x10,0x0b,0x0c,
    0x10,0x0b,0x0b,0x10,0x0c,0x0b,0x10,0x0d,0x0b,0x10,0x0f,0x0b,0x10,0x10,0x0b,0x0f,0x10,0x0b,0x0d,0x10,0x0b,0x0c,0x10,0x0b,
    0x0b,0x10,0x0b,0x0b,0x10,0x0c,0x0b,0x10,0x0d,0x0b,0x10,0x0f,0x0b,0x10,0x10,0x0b,0x0f,0x10,0x0b,0x0d,0x10,0x0b,0x0c,0x10,
};

/* BIOS data area */
#define BDA_MODE      0x449
#define BDA_COLUMNS   0x44a
#define BDA_PAGE_SIZE 0x44c
#define BDA_PAGE_OFF  0x44e
#define BDA_CURSOR    0x450
#define BDA_CURSOR_SHAPE 0x460
#define BDA_PAGE      0x462
#define BDA_ROWS      0x484
#define BDA_CHAR_H    0x485

static void bda_mode(uint8_t mode, uint16_t columns, uint16_t page_size, uint16_t char_h)
{
    wr8(BDA_MODE, mode);
    wr16(BDA_COLUMNS, columns);
    wr16(BDA_PAGE_SIZE, page_size);
    wr16(BDA_PAGE_OFF, 0);
    for (uint32_t a = BDA_CURSOR; a < BDA_CURSOR + 16; ++a) {
        wr8(a, 0);
    }
    wr8(BDA_PAGE, 0);
    wr8(BDA_ROWS, 24);
    wr16(BDA_CHAR_H, char_h);
#if RT_VIDEO_CURSOR_READ
    wr16(BDA_CURSOR_SHAPE, 0x0607);     /* the reference's mode set: lines 6-7 */
#endif
}

#if RT_DEV_EGA
/* Mode 0Eh's DAC entries 0-63 as the reference's mode set leaves them: the
 * CGA colours (bit 0 blue, 1 green, 2 red at 2Ah, bit 4 intensity 15h, bits
 * 3 and 5 ignored; colour 6 brown) for each attribute value; 64-255 as they
 * were (zero from power-on). */
static void ega_dac(void)
{
    for (int k = 0; k < 64; ++k) {
        uint8_t i = (k & 0x10) ? 0x15 : 0;
        rt_dac[k * 3] = (uint8_t)((k & 4 ? 0x2a : 0) + i);
        rt_dac[k * 3 + 1] = (uint8_t)((k & 0x17) == 6 ? 0x15 : (k & 2 ? 0x2a : 0) + i);
        rt_dac[k * 3 + 2] = (uint8_t)((k & 1 ? 0x2a : 0) + i);
    }
}

static int ega_mode(void)
{
    return rd8(BDA_MODE) == 0x0e;
}

/* Mode 0Eh: the 16 colours, each the DAC entry its attribute palette
 * register selects (attribute mode 09h, colour select 0). */
static void ega_palette(void)
{
    RT_ALIGNED static uint8_t colours[16 * 3];
    for (int k = 0; k < 16; ++k) {
        uint8_t c = rt_ega_regs.attr[k] & 0x3f;
        for (int g = 0; g < 3; ++g) {
            colours[k * 3 + g] = rt_dac[c * 3 + g];
        }
    }
    plat_palette_ega(colours);
}
#define EGA_MODE() ega_mode()
#else
#define EGA_MODE() 0
#endif

#if RT_VIDEO_QUERIES
/* The attribute controller's 16 palette registers and the overscan register
 * (AX=1009h) at the launch (port.h RT_PORT_DATA_VIDEO); mode 13h maps them one
 * to one. */
#define RT_PORT_DATA_VIDEO
#include "port_data.c"
#undef RT_PORT_DATA_VIDEO

/* The text mode DAC at launch: the 64 EGA colours, entry bits rgbRGB, 2Ah for a
 * primary bit and 15h for its secondary (as the reference's AX=1015h answers);
 * entries 64-255 zero (INFERRED; nothing reads them before mode 13h). */
void rt_video_init(void)
{
    for (int k = 0; k < 64; ++k) {
        rt_dac[k * 3 + 0] = (uint8_t)((k & 4 ? 0x2a : 0) + (k & 0x20 ? 0x15 : 0));
        rt_dac[k * 3 + 1] = (uint8_t)((k & 2 ? 0x2a : 0) + (k & 0x10 ? 0x15 : 0));
        rt_dac[k * 3 + 2] = (uint8_t)((k & 1 ? 0x2a : 0) + (k & 0x08 ? 0x15 : 0));
    }
}
#endif

static void set_mode(void)
{
#if RT_DEV_EGA
    if (AL(rt_r.ax) == 0x0e) {
        bda_mode(0x0e, 80, 0x4000, 8);
        rt_ega_mode();
        ega_dac();
        return;
    }
#endif
    if (AL(rt_r.ax) != 0x13) {
        rt_unsupported("video mode", 0x10, 0, 0);
    }
    bda_mode(0x13, 40, 0x2000, 8);
    for (uint32_t a = 0xa0000; a < 0xb0000; ++a) {
        wr8(a, 0);
    }
#if RT_DEV_VGA
    rt_vga_mode();
#endif
#if !RT_VIDEO_PLANAR && !RT_PRESENT_WINDOW && !RT_PRESENT_PATCH
    whole = 1;
#elif RT_PRESENT_PATCH_COMPARE
    shadow_whole = 1;
#endif
    for (int k = 0; k < 248 * 3; ++k) {
        rt_dac[k] = default_palette[k];
    }
#if RT_VIDEO_QUERIES
    for (int k = 0; k < 16; ++k) {
        attr_palette[k] = (uint8_t)k;
    }
    attr_palette[16] = 0;
#endif
}

/* Changed columns [lo, hi) per row (hi 0: none) over rows [top, bottom);
 * written by rt_vram_mark (rt_entry.s) and ega.c (runtime.h) */
RT_ALIGNED struct vram_row rt_vram_rows[200];
uint16_t rt_vram_top = 200, rt_vram_bottom = 0;
/* The rows of the last rt_vram_mark (rt_entry.s), whose store may not have happened yet. */
uint16_t rt_vram_flight_top = 200, rt_vram_flight_bottom = 0;
#if RT_VRAM_WINDOW
/* Video stores through DS (or SS) go unmarked where DS was loaded at the frame outside the
 * code the translator lists, or listed code was left with DS there (rt_vram_ds,
 * rt_entry.s): the whole frame is changed at each present until one finds DS and SS off
 * the frame. Counted. */
volatile uint8_t rt_vram_ds_on;
uint32_t rt_vram_ds_falls;
/* A harness's plant: ES unmarked as DS, so a present keeps the flag while either is at the
 * frame. */
uint8_t rt_vram_plant_es;

/* A segment whose 64 KiB window meets the frame A000:0000-F9FFh. */
static int at_frame(uint16_t seg)
{
    return seg >= 0x9001 && seg <= 0xaf9f;
}
#endif
uint16_t rt_vdrv_depth;          /* calls into the graphics driver in progress */
#if !RT_VRAM_WINDOW
static uint8_t published;        /* a driver call that changed rows has returned */
#endif
#if RT_FRAME_DRAWN
static uint8_t drawn;            /* ... since the last poll: the poll ends a drawn frame */
#endif
static uint8_t polled;           /* the game polls the mouse: frames end there */
#if RT_VRAM_WINDOW
static uint8_t dac_changed;      /* the DAC changed since the platform last saw it */
#endif
static uint8_t ready;            /* rows unchanged since the poll's frame */
RT_ALIGNED static uint32_t poll_irq0;       /* IRQ0 deliveries at the last poll */
volatile uint8_t rt_present_due;
RT_ALIGNED volatile uint32_t rt_fields;
#if !RT_VRAM_WINDOW
uint8_t rt_frame_cap;
RT_ALIGNED static uint32_t frame_field;     /* rt_fields when the last poll (RT_FRAME_DRAWN: drawn frame's) returned */
#endif
#if RT_FRAME_UNFLIPPED_FIELDS
#define PUBLISHED_FIELDS RT_FRAME_UNFLIPPED_FIELDS
static uint32_t publish_field;   /* rt_fields at the last publication (rt_video_publish) */
#endif
#if RT_DEV_DAC && !RT_VRAM_WINDOW
static uint8_t dac_index, dac_component;  /* rt_dac_out, rt_dac_in */
static uint8_t dac_changed;      /* port writes not yet shown (present) */
#endif
#if RT_DEV_DAC
#define DAC_CHANGED dac_changed
#else
#define DAC_CHANGED 0
#endif
static volatile uint8_t busy;    /* the main thread presents or sets the video mode or DAC */
#if RT_VIDEO_PLANAR || RT_PRESENT_PATCH || RT_VRAM_WINDOW
RT_ALIGNED static struct plat_rect rects[200];
#else
static struct plat_rect rects[1001];   /* up to 5 runs of groups a row, the pointer's box */
#endif
#if RT_PRESENT_WINDOW
#if !RT_VRAM_WINDOW
/* The pixels the last presents passed on, the longs as guest memory holds them, for the
 * compare; the platform converts from video memory itself (plat_present). */
static uint32_t raw[16000];
#endif
#elif RT_PRESENT_PATCH
#if RT_DEV_EGA
/* Mode 0Eh: the shown page's four planes, plane p at p * 16000. */
RT_ALIGNED static uint32_t frame[16000];
#endif
#if RT_POINTER_SPRITE
/* Mode 13h: the masked pointer's box (platform.h plat_patch), at most two
 * 32-pixel groups by RT_POINTER_SIZE rows, plus 32 bytes of C2P lookahead. */
RT_ALIGNED static uint32_t patch_pixels[RT_POINTER_SIZE * 64 / 4 + 8];
static struct plat_patch patch;
#endif
#else
/* Persistent guest-order pixels, plus 32 bytes of the C2P's lookahead. */
RT_ALIGNED static uint32_t frame[16000 + 8];
#endif

/* The display path's memory accesses stay inside busy (a compiler barrier on
 * each side). */
static inline void set_busy(uint8_t on)
{
    __asm__ volatile("" ::: "memory");
    busy = on;
    __asm__ volatile("" ::: "memory");
}

#if RT_VRAM_STRAY_AT
/* at: the store's generated code, as its return address less rt_vram_mark's
 * (rt_entry.s), so the stop names it in any build's map (production has no
 * guest IP). */
void rt_vram_stray(uint32_t at)
{
    rt_stop("video memory store outside a graphics driver call, rt_vram_mark+", at >> 16, at & 0xffff);
}
#else
void rt_vram_stray(void)
{
    rt_stop("video memory store outside a graphics driver call", 0, 0);
}
#endif

#if RT_DEV_DAC
/* VGA DAC ports: 3C8h the write index, 3C7h (RT_DAC_READS) the read index (component 0),
 * 3C9h the next component written or read, the index advancing after blue. Writes reach
 * the platform at the next present (the driver writes whole palettes component by
 * component); with RT_DAC_CHANGES only those that change an entry: a rewrite of an
 * entry's value is not a change, so it neither rebuilds the copper palettes nor presents
 * an unflipped screen. rt_dac_out is defined where each frame model's objects have it
 * (DAC_OUT_DEFINE): with RT_VRAM_WINDOW before the present, otherwise after
 * rt_video_frame. */
#if RT_DAC_READS
#define DAC_INDEX_PORT(port) ((port) == 0x3c8 || (port) == 0x3c7)
#else
#define DAC_INDEX_PORT(port) ((port) == 0x3c8)
#endif
#if RT_DAC_CHANGES
#define DAC_STORE(e, v) if (*(e) != ((v) & 0x3f)) { *(e) = (v) & 0x3f; dac_changed = 1; }
#else
#define DAC_STORE(e, v) *(e) = (v) & 0x3f; dac_changed = 1;
#endif
#define DAC_OUT_DEFINE                                          \
void rt_dac_out(uint16_t port, uint8_t v)                       \
{                                                               \
    if (DAC_INDEX_PORT(port)) {                                 \
        dac_index = v;                                          \
        dac_component = 0;                                      \
        return;                                                 \
    }                                                           \
    uint8_t *e = &rt_dac[dac_index * 3 + dac_component];        \
    DAC_STORE(e, v)                                             \
    if (++dac_component == 3) {                                 \
        dac_component = 0;                                      \
        ++dac_index;                                            \
    }                                                           \
}
#endif

#if RT_VRAM_WINDOW
/* rt_vdrv_return (rt_entry.s): no graphics driver brackets the stores. */
void rt_video_publish(void)
{
    rt_stop("graphics driver return", 0, 0);
}

/* The DAC's changes since the platform last saw them. */
static void palette(void)
{
    if (dac_changed) {
        dac_changed = 0;
        plat_palette(rt_dac);
    }
}

static uint8_t dac_index, dac_component;  /* rt_dac_out */
DAC_OUT_DEFINE
#endif

static void vram_all(void)
{
    for (int r = 0; r < 200; ++r) {
        rt_vram_rows[r].lo = 0;
#if RT_DEV_EGA
        rt_vram_rows[r].hi = ega_mode() ? 80 : 320;
#else
        rt_vram_rows[r].hi = 320;
#endif
    }
    rt_vram_top = 0;
    rt_vram_bottom = 200;
}

#if RT_VIDEO_PLANAR
/* The changed rows as rectangles of whole 32-pixel groups (the c2p's
 * unit), rows with equal columns merged; the marks are cleared. */
static void present_rows(void)
{
#if RT_DEV_DAC
    if (dac_changed) {
        dac_changed = 0;
        plat_palette(rt_dac);
    }
#endif
    int32_t n = 0;
    uint16_t box[4] = {0, 0, 0, 0};
#if RT_POINTER_SPRITE
    if (rt_pointer.masked_y1) {
        box[0] = rt_pointer.masked_x0;
        box[1] = rt_pointer.masked_y0;
        box[2] = rt_pointer.masked_x1;
        box[3] = rt_pointer.masked_y1;
    }
    /* The pointer masked at the last present: from VGA memory again (pointer.c). */
    for (uint16_t y = rt_pointer.masked_y0; y < rt_pointer.masked_y1; ++y) {
        struct vram_row *row = &rt_vram_rows[y];
        uint16_t lo = rt_pointer.masked_x0, hi = rt_pointer.masked_x1;
        row->lo = row->hi && row->lo < lo ? row->lo : lo;
        row->hi = row->hi > hi ? row->hi : hi;
    }
    if (rt_pointer.masked_y1) {
        rt_vram_top = rt_vram_top < rt_pointer.masked_y0 ? rt_vram_top : rt_pointer.masked_y0;
        rt_vram_bottom = rt_vram_bottom > rt_pointer.masked_y1 ? rt_vram_bottom : rt_pointer.masked_y1;
        rt_pointer.masked_y1 = 0;
    }
#endif
    for (int r = rt_vram_top; r < rt_vram_bottom; ++r) {
        RT_FIELD_POINT();
        struct vram_row *row = &rt_vram_rows[r];
        if (!row->hi) {
            continue;
        }
        uint16_t x0 = row->lo & ~31, x1 = (row->hi + 31) & ~31;
        row->hi = 0;
        if (n && rects[n - 1].y1 == r && rects[n - 1].x0 == x0 && rects[n - 1].x1 == x1) {
            rects[n - 1].y1 = (uint16_t)(r + 1);
        } else {
            rects[n++] = (struct plat_rect){x0, (uint16_t)r, x1, (uint16_t)(r + 1)};
        }
    }
    rt_vram_top = 200;
    rt_vram_bottom = 0;
    published = 0;
    ready = 0;
    rt_present_due = 0;
    if (rd8(BDA_MODE) == 0x13 && rt_vga_planes) {
        /* The displayed page's groups written since the last present and the
         * pointer's last box, from the VGA planes (vga.c rt_vga_rows). */
        rt_vga_dirty = 0;
        n = rt_vga_rows((uint8_t *)frame, rects, box);
#if RT_POINTER_SPRITE
        rt_pointer_mask((uint8_t *)frame);
#endif
        plat_present((const uint8_t *)frame, rects, n);
    }
}

#elif RT_VRAM_WINDOW
/* The changed rows as rectangles of whole 32-pixel groups (the c2p's unit), rows with
 * equal columns merged; the marks are cleared. The whole frame while DS or SS is at it
 * (rt_vram_ds_on). */
static void present_rows(void)
{
    int32_t n = 0;
    palette();
    if (rt_vram_ds_on) {
        vram_all();
    }
    for (int r = rt_vram_top; r < rt_vram_bottom; ++r) {
        RT_FIELD_POINT();
        struct vram_row *row = &rt_vram_rows[r];
        if (!row->hi) {
            continue;
        }
        uint16_t x0 = row->lo & ~31, x1 = (row->hi + 31) & ~31;
        row->hi = 0;
        if (n && rects[n - 1].y1 == r && rects[n - 1].x0 == x0 && rects[n - 1].x1 == x1) {
            rects[n - 1].y1 = (uint16_t)(r + 1);
        } else {
            rects[n++] = (struct plat_rect){x0, (uint16_t)r, x1, (uint16_t)(r + 1)};
        }
    }
    rt_vram_top = 200;
    rt_vram_bottom = 0;
    if (rt_vram_ds_on) {
        if (at_frame(G_DS) || at_frame(G_SS) || (rt_vram_plant_es && at_frame(G_ES))) {
            vram_all();
        } else {
            rt_vram_ds_on = 0;
        }
    }
    ready = 0;
    rt_present_due = 0;
    if (n && rd8(BDA_MODE) == 0x13) {
        /* The window as it is: guest memory is reversed (runtime.h), pixel o at the
         * window's first pixel's host address minus o. */
        plat_present(rt_span(0xa0000, 320u * 200u) + 320u * 200u - 1u, rects, n);
    }
}

#elif RT_PRESENT_WINDOW
/* Row r's 32-pixel blocks in [x0, x1) whose guest pixels differ from `raw`,
 * copied into it, as a mask of the row's blocks (bit k: x 32k). Guest memory
 * is reversed at a long-aligned TOP + 1 (runtime.h): the span's first long is
 * the row's last four pixels. */
static uint16_t changed_blocks(int r, uint16_t x0, uint16_t x1)
{
    uint32_t o = (uint32_t)r * 320u + x0;
    const uint32_t *s = (const uint32_t *)rt_span(0xa0000 + o, (uint32_t)(x1 - x0));
    uint32_t *h = raw + (o + x1 - x0) / 4;
    uint16_t mask = 0;
    for (int k = x1 / 32 - 1; k >= x0 / 32; --k, s += 8, h -= 8) {
        for (int i = 0; i < 8; ++i) {
            if (s[i] != h[-1 - i]) {
                for (; i < 8; ++i) {
                    h[-1 - i] = s[i];
                }
                mask |= (uint16_t)(1u << k);
            }
        }
    }
    return mask;
}

/* The marked rows' blocks that changed since the last present, as
 * rectangles of runs of changed blocks (the c2p's unit), rows with the same
 * blocks merged; the marks are cleared. Outside mode 13h nothing is shown. */
static void present_rows(void)
{
    int32_t n = 0, first = 0;
#if RT_POINTER_SPRITE
    /* The pointer masked at the last present: from VGA memory again (pointer.c). */
    for (uint16_t y = rt_pointer.masked_y0; y < rt_pointer.masked_y1; ++y) {
        struct vram_row *row = &rt_vram_rows[y];
        uint16_t lo = rt_pointer.masked_x0, hi = rt_pointer.masked_x1;
        row->lo = row->hi && row->lo < lo ? row->lo : lo;
        row->hi = row->hi > hi ? row->hi : hi;
    }
    if (rt_pointer.masked_y1) {
        rt_vram_top = rt_vram_top < rt_pointer.masked_y0 ? rt_vram_top : rt_pointer.masked_y0;
        rt_vram_bottom = rt_vram_bottom > rt_pointer.masked_y1 ? rt_vram_bottom : rt_pointer.masked_y1;
        rt_pointer.masked_y1 = 0;
    }
#endif
    int shown = rd8(BDA_MODE) == 0x13, last = -2;
#if RT_POINTER_SPRITE
    int marked = 0;
#endif
    uint16_t last_mask = 0;
    for (int r = rt_vram_top; r < rt_vram_bottom; ++r) {
        RT_FIELD_POINT();
        struct vram_row *row = &rt_vram_rows[r];
        if (!row->hi) {
            continue;
        }
        uint16_t x0 = row->lo & ~31, x1 = (row->hi + 31) & ~31;
        row->hi = 0;
#if RT_POINTER_SPRITE
        marked = shown;
#endif
        uint16_t mask = shown ? changed_blocks(r, x0, x1) : 0;
        if (!mask) {
            continue;
        }
        if (mask == last_mask && last == r - 1) {
            for (int32_t k = first; k < n; ++k) {
                rects[k].y1 = (uint16_t)(r + 1);
            }
        } else {
            first = n;
            for (uint16_t k = 0; k < 10;) {
                if (!(mask >> k & 1)) {
                    ++k;
                    continue;
                }
                uint16_t e = (uint16_t)(k + 1);
                while (e < 10 && (mask >> e & 1)) {
                    ++e;
                }
                rects[n++] = (struct plat_rect){(uint16_t)(k * 32), (uint16_t)r, (uint16_t)(e * 32), (uint16_t)(r + 1)};
                k = e;
            }
            last_mask = mask;
        }
        last = r;
    }
    rt_vram_top = 200;
    rt_vram_bottom = 0;
    published = 0;
    ready = 0;
#if RT_POINTER_SPRITE
    if (marked) {
        /* The pointer's pixels masked in VGA memory for the conversions below
         * (the palette's included: it converts the blocks a bitmap lacks),
         * shown wherever they are; put back before the guest runs. */
        rt_pointer_mask();
        if (rt_pointer.masked_y1) {
            rects[n++] = (struct plat_rect){(uint16_t)(rt_pointer.masked_x0 & ~31), rt_pointer.masked_y0,
                                            (uint16_t)((rt_pointer.masked_x1 + 31) & ~31), rt_pointer.masked_y1};
        }
    }
#endif
#if RT_DEV_DAC
    if (dac_changed) {
        dac_changed = 0;
        plat_palette(rt_dac);
    }
#endif
    if (n) {
        /* the blank is taken only by a frame shown: with no block changed, a
         * later publication may still show in it; the window as it is: pixel o
         * at the host address of pixel 0 minus o (runtime.h) */
        rt_present_due = 0;
        plat_present(rt_span(0xa0000, 64000) + 63999, rects, n);
    }
#if RT_POINTER_SPRITE
    rt_pointer_unmask();
#endif
}

#elif RT_PRESENT_PATCH
#if RT_DEV_VGA && RT_CRTC_START_PLATFORM
static uint16_t presented_start;    /* the start of the last present (plat_crtc_start) */

/* vga.c: the CRTC start changed in chained mode 13h; shown at the next present. No row is
 * marked: rows due with none marked bring a present, which takes the start. */
void rt_video_start_moved(void)
{
    rt_vram_top = 0;
    rt_vram_bottom = rt_vram_bottom ? rt_vram_bottom : 1;
}
#endif

/* The changed rows as rectangles of whole 32-pixel groups (the c2p's unit; in mode 0Eh
 * whole words of plane bytes), rows with equal columns merged; the marks are cleared.
 * Mode 13h passes the view (guest memory itself) and the masked pointer's box as a patch
 * in guest order (with RT_CRTC_START_PLATFORM a changed start to plat_crtc_start first,
 * then a present even with no rows); mode 0Eh copies page 0's changed bytes into the
 * frame's planes. */
static void present_rows(void)
{
    int32_t n = 0;
    int ega = EGA_MODE();
#if RT_DEV_DAC
    if (dac_changed) {          /* DAC port writes reach the platform at a present */
        dac_changed = 0;
        plat_palette(rt_dac);
    }
#endif
#if RT_DEV_VGA && RT_CRTC_START_PLATFORM
    uint16_t start = rt_vga_regs.start;
    int moved = rd8(BDA_MODE) == 0x13 && start != presented_start;
    if (moved) {
        presented_start = start;
        plat_crtc_start(start);
    }
#else
    const int moved = 0;
#endif
    uint16_t group = ega ? 2 : 32;
#if RT_POINTER_SPRITE
    /* The pointer masked at the last present: from video memory again
     * (pointer.c; in mode 0Eh a logical pixel is two hires pixels). */
    for (uint16_t y = rt_pointer.masked_y0; y < rt_pointer.masked_y1; ++y) {
        struct vram_row *row = &rt_vram_rows[y];
        uint16_t lo = rt_pointer.masked_x0, hi = rt_pointer.masked_x1;
        if (ega) {
            lo = (uint16_t)(lo / 4);
            hi = (uint16_t)((hi + 3) / 4);
        }
        row->lo = row->hi && row->lo < lo ? row->lo : lo;
        row->hi = row->hi > hi ? row->hi : hi;
    }
    if (rt_pointer.masked_y1) {
        rt_vram_top = rt_vram_top < rt_pointer.masked_y0 ? rt_vram_top : rt_pointer.masked_y0;
        rt_vram_bottom = rt_vram_bottom > rt_pointer.masked_y1 ? rt_vram_bottom : rt_pointer.masked_y1;
        rt_pointer.masked_y1 = 0;
    }
#endif
#if RT_PRESENT_PATCH_COMPARE
    int compare = !ega && rd8(BDA_MODE) == 0x13;
    const uint8_t *view = rt_span(0xa0000, 1) + 1;
    int last = -2;
    uint16_t last_mask = 0;
    int32_t first = 0;
#endif
    for (int r = rt_vram_top; r < rt_vram_bottom; ++r) {
        RT_FIELD_POINT();
        struct vram_row *row = &rt_vram_rows[r];
        if (!row->hi) {
            continue;
        }
        uint16_t x0 = row->lo & (uint16_t)-group, x1 = (row->hi + group - 1) & (uint16_t)-group;
        row->hi = 0;
#if RT_PRESENT_PATCH_COMPARE
        if (compare) {
            /* The row's 32-pixel groups whose pixels differ from the shadow, copied into
             * it: group k's 32 bytes lie at view - (r * 320 + 32k) - 32, ascending. */
            uint16_t mask = 0;
            for (uint16_t k = x0 / 32; k < x1 / 32; ++k) {
                uint32_t below = (uint32_t)r * 320u + 32u * k + 32u;
                const uint32_t *v = (const uint32_t *)(view - below);
                uint32_t *h = shadow + (64000u - below) / 4u;
                int i = 0;
                if (!shadow_whole) {
                    while (i < 8 && v[i] == h[i]) {
                        ++i;
                    }
                }
                if (i < 8) {
                    for (i = 0; i < 8; ++i) {
                        h[i] = v[i];
                    }
                    mask |= (uint16_t)(1u << k);
                }
            }
            if (!mask) {
                continue;
            }
            if (mask == last_mask && last == r - 1) {
                for (int32_t k = first; k < n; ++k) {
                    rects[k].y1 = (uint16_t)(r + 1);
                }
            } else {
                first = n;
                for (uint16_t k = 0; k < 10;) {
                    if (!(mask >> k & 1)) {
                        ++k;
                        continue;
                    }
                    uint16_t e = (uint16_t)(k + 1);
                    while (e < 10 && (mask >> e & 1)) {
                        ++e;
                    }
                    rects[n++] = (struct plat_rect){(uint16_t)(k * 32), (uint16_t)r, (uint16_t)(e * 32),
                                                    (uint16_t)(r + 1)};
                    k = e;
                }
                last_mask = mask;
            }
            last = r;
            continue;
        }
#endif
        if (n && rects[n - 1].y1 == r && rects[n - 1].x0 == x0 && rects[n - 1].x1 == x1) {
            rects[n - 1].y1 = (uint16_t)(r + 1);
        } else {
            rects[n++] = (struct plat_rect){x0, (uint16_t)r, x1, (uint16_t)(r + 1)};
        }
    }
    rt_vram_top = 200;
    rt_vram_bottom = 0;
    published = 0;
    ready = 0;
    if (n || moved) {           /* a present that changes no group leaves the blank due */
        rt_present_due = 0;
    }
#if RT_PRESENT_PATCH_COMPARE
    if (compare) {
        shadow_whole = 0;
    }
#endif
    if ((n || moved) && rd8(BDA_MODE) == 0x13) {
        /* The view as it is; the masked pointer's box of whole 32-pixel
         * groups in guest order. Guest memory is reversed at a long-aligned
         * TOP + 1 (runtime.h): each long, byte-swapped, is four pixels. */
#if RT_POINTER_SPRITE
        rt_pointer_mask(0);
#endif
        const struct plat_patch *masked = 0;
#if RT_POINTER_SPRITE
        if (rt_pointer.shown) {
            patch.x0 = rt_pointer.masked_x0 & (uint16_t)-32;
            patch.x1 = (uint16_t)((rt_pointer.masked_x1 + 31) & -32);
            patch.y0 = rt_pointer.masked_y0;
            patch.y1 = rt_pointer.masked_y1;
            uint32_t w = (uint32_t)(patch.x1 - patch.x0) / 4;
            uint32_t *d = patch_pixels;
            for (uint16_t y = patch.y0; y < patch.y1; ++y) {
                const uint32_t *s = (const uint32_t *)rt_span(0xa0000 + y * 320u + patch.x0, w * 4);
                d += w;
                for (uint32_t c = w; c; --c) {
                    *--d = __builtin_bswap32(*s++);
                }
                d += w;
            }
            rt_pointer_patch((uint8_t *)patch_pixels, (int16_t)patch.x0, (int16_t)patch.y0,
                             (uint16_t)(patch.x1 - patch.x0));
            patch.pixels = (const uint8_t *)patch_pixels;
            masked = &patch;
        }
#endif
        plat_present(rt_span(0xa0000, 1) + 1, rects, n, masked);
    }
#if RT_DEV_EGA
    else if (n && ega) {
        /* Page 0 (the CRTC start never changes) per plane. */
        uint8_t *f = (uint8_t *)frame;
        for (int32_t k = 0; k < n; ++k) {
            for (uint16_t y = rects[k].y0; y < rects[k].y1; ++y) {
                for (uint32_t p = 0; p < 4; ++p) {
                    const uint8_t *s = rt_ega_planes + (p << 16) + y * 80u;
                    uint8_t *d = f + p * 16000u + y * 80u;
                    for (uint16_t x = rects[k].x0; x < rects[k].x1; ++x) {
                        d[x] = s[x];
                    }
                }
            }
        }
#if RT_POINTER_SPRITE
        rt_pointer_mask(f);
#endif
        plat_present_ega(f, rects, n);
    }
#endif
}

#else
/* The CRTC start in chained mode 13h: the shown frame is VGA memory from byte start * 4
 * on, wrapping at 64 KiB (the doubleword display address); the marks are memory rows.
 * With RT_CRTC_START_PLATFORM the frame stays VGA memory from byte 0 and the platform
 * shows the start (plat_crtc_start). */
#if RT_DEV_VGA && RT_CRTC_START_PLATFORM
#define START4() 0u
static uint16_t presented_start;    /* the start of the last present (plat_crtc_start) */

/* vga.c: the CRTC start changed in chained mode 13h; shown at the next present. No row is
 * marked: rows due with none marked bring a present, which takes the start. */
void rt_video_start_moved(void)
{
    rt_vram_top = 0;
    rt_vram_bottom = rt_vram_bottom ? rt_vram_bottom : 1;
}
#elif RT_DEV_VGA
#define START4() ((uint32_t)rt_vga_regs.start * 4u)
static uint8_t start_moved;     /* the start changed since the last present: every row */

/* vga.c: the CRTC start changed in chained mode 13h; shown at the next present. */
void rt_video_start_moved(void)
{
    start_moved = 1;
    vram_all();
}

/* Memory bytes [a, b] of the window shown at the frame's bytes [a, b] - start * 4 (mod
 * 64 KiB): those frame rows whole. */
static struct vram_row shifted_rows[200];
static uint16_t shifted_top, shifted_bottom;

static void shift_span(uint32_t p0, uint32_t p1)
{
    if (p0 >= 64000u) {
        return;
    }
    p1 = p1 < 64000u ? p1 : 63999u;
    uint16_t d0 = (uint16_t)(p0 / 320u), d1 = (uint16_t)(p1 / 320u);
    for (uint16_t d = d0; d <= d1; ++d) {
        shifted_rows[d].lo = 0;
        shifted_rows[d].hi = 320;
    }
    shifted_top = shifted_top < d0 ? shifted_top : d0;
    shifted_bottom = shifted_bottom > d1 + 1 ? shifted_bottom : (uint16_t)(d1 + 1);
}

/* The marked memory rows as the frame rows that show them under start s4 (bytes). */
static void shift_marks(uint32_t s4)
{
    shifted_top = 200;
    shifted_bottom = 0;
    for (int m = rt_vram_top; m < rt_vram_bottom; ++m) {
        struct vram_row *row = &rt_vram_rows[m];
        if (!row->hi) {
            continue;
        }
        uint32_t p0 = ((uint32_t)m * 320u + row->lo - s4) & 0xffffu;
        uint32_t p1 = ((uint32_t)m * 320u + row->hi - 1u - s4) & 0xffffu;
        row->hi = 0;
        if (p0 <= p1) {
            shift_span(p0, p1);
        } else {                    /* across the wrap */
            shift_span(p0, 0xffffu);
            shift_span(0, p1);
        }
    }
    for (int d = shifted_top; d < shifted_bottom; ++d) {
        rt_vram_rows[d] = shifted_rows[d];
        shifted_rows[d].hi = 0;
    }
    rt_vram_top = shifted_top;
    rt_vram_bottom = shifted_bottom;
}

/* changed_groups' span when it crosses the window's end: long by long, wrapped. */
static uint16_t changed_groups_wrapped(uint32_t src, uint32_t *h, uint16_t x0, uint16_t x1)
{
    uint32_t at = src + (uint32_t)(x1 - x0);
    uint16_t mask = 0;
    for (int k = x1 / 32 - 1; k >= x0 / 32; --k) {
        uint32_t differ = whole;
        for (int i = 0; i < 8; ++i) {
            at -= 4;
            uint32_t v = __builtin_bswap32(*(const uint32_t *)rt_span(0xa0000 + (at & 0xffffu), 4));
            --h;
            differ |= *h ^ v;
            *h = v;
        }
        if (differ) {
            mask |= (uint16_t)(1u << k);
        }
    }
    return mask;
}
#else
#define START4() 0u
#endif

/* Row r's 32-pixel groups in [x0, x1) whose guest pixels differ from the frame (all of
 * them after a mode set), copied into it, as a mask of the row's groups (bit k: x 32k).
 * Guest memory is reversed at a long-aligned TOP + 1 (runtime.h): the span's first long,
 * byte-swapped, is the row's last four pixels. The pixels are VGA memory's from the
 * CRTC start on. */
static uint16_t changed_groups(int r, uint16_t x0, uint16_t x1)
{
    uint32_t o = (uint32_t)r * 320u + x0;
    uint32_t src = (o + START4()) & 0xffffu;
    uint32_t *h = frame + (o + x1 - x0) / 4;
#if RT_DEV_VGA && !RT_CRTC_START_PLATFORM
    if (src + (uint32_t)(x1 - x0) > 0x10000u) {
        return changed_groups_wrapped(src, h, x0, x1);
    }
#endif
    const uint32_t *s = (const uint32_t *)rt_span(0xa0000 + src, (uint32_t)(x1 - x0));
    uint16_t mask = 0;
    for (int k = x1 / 32 - 1; k >= x0 / 32; --k) {
        uint32_t differ = whole;
        for (int i = 0; i < 8; ++i) {
            uint32_t v = __builtin_bswap32(*s++);
            --h;
            differ |= *h ^ v;
            *h = v;
        }
        if (differ) {
            mask |= (uint16_t)(1u << k);
        }
    }
    return mask;
}

/* The marked rows' groups that changed since the last present, as rectangles of runs of
 * changed groups (the c2p's unit), rows with the same groups merged; the marks are
 * cleared. A present that changes no group leaves the blank due (a later publication may
 * still show in it). Outside mode 13h nothing is shown. */
static void present_rows(void)
{
#if RT_DEV_DAC
    if (dac_changed) {
        dac_changed = 0;
        plat_palette(rt_dac);
    }
#endif
    int shown = rd8(BDA_MODE) == 0x13;
#if RT_DEV_VGA && RT_CRTC_START_PLATFORM
    uint16_t start = rt_vga_regs.start;
    int moved = shown && start != presented_start;
    if (moved) {
        presented_start = start;
        plat_crtc_start(start);
    }
#elif RT_DEV_VGA
    if (start_moved) {
        start_moved = 0;            /* every row marked (rt_video_start_moved) */
    } else if (shown && rt_vga_regs.start != 0) {
        shift_marks(START4());
    }
#endif
#if RT_POINTER_SPRITE
    /* The pointer masked at the last present: compared with VGA memory again (pointer.c). */
    for (uint16_t y = rt_pointer.masked_y0; y < rt_pointer.masked_y1; ++y) {
        struct vram_row *row = &rt_vram_rows[y];
        uint16_t lo = rt_pointer.masked_x0, hi = rt_pointer.masked_x1;
        row->lo = row->hi && row->lo < lo ? row->lo : lo;
        row->hi = row->hi > hi ? row->hi : hi;
    }
    if (rt_pointer.masked_y1) {
        rt_vram_top = rt_vram_top < rt_pointer.masked_y0 ? rt_vram_top : rt_pointer.masked_y0;
        rt_vram_bottom = rt_vram_bottom > rt_pointer.masked_y1 ? rt_vram_bottom : rt_pointer.masked_y1;
        rt_pointer.masked_y1 = 0;
    }
#endif
    int32_t n = 0, first = 0;
    int last = -2;
    uint16_t last_mask = 0;
    for (int r = rt_vram_top; r < rt_vram_bottom; ++r) {
        RT_FIELD_POINT();
        struct vram_row *row = &rt_vram_rows[r];
        if (!row->hi) {
            continue;
        }
        uint16_t x0 = row->lo & ~31, x1 = (row->hi + 31) & ~31;
        row->hi = 0;
        uint16_t mask = shown ? changed_groups(r, x0, x1) : 0;
        if (!mask) {
            continue;
        }
        if (mask == last_mask && last == r - 1) {
            for (int32_t k = first; k < n; ++k) {
                rects[k].y1 = (uint16_t)(r + 1);
            }
        } else {
            first = n;
            for (uint16_t k = 0; k < 10;) {
                if (!(mask >> k & 1)) {
                    ++k;
                    continue;
                }
                uint16_t e = (uint16_t)(k + 1);
                while (e < 10 && (mask >> e & 1)) {
                    ++e;
                }
                rects[n++] = (struct plat_rect){(uint16_t)(k * 32), (uint16_t)r, (uint16_t)(e * 32),
                                                (uint16_t)(r + 1)};
                k = e;
            }
            last_mask = mask;
        }
        last = r;
    }
    rt_vram_top = 200;
    rt_vram_bottom = 0;
    published = 0;
    ready = 0;
    if (shown) {
        whole = 0;
    }
#if RT_POINTER_SPRITE
    if (shown) {
        /* The pointer's pixels masked in the frame, shown wherever they are. */
        rt_pointer_mask((uint8_t *)frame);
        if (rt_pointer.masked_y1) {
            rects[n++] = (struct plat_rect){(uint16_t)(rt_pointer.masked_x0 & ~31), rt_pointer.masked_y0,
                                            (uint16_t)((rt_pointer.masked_x1 + 31) & ~31),
                                            rt_pointer.masked_y1};
        }
    }
#endif
#if RT_DEV_VGA && RT_CRTC_START_PLATFORM
    if (n || moved) {           /* a start change presents even with no rows */
#else
    if (n) {
#endif
        rt_present_due = 0;
        plat_present((const uint8_t *)frame, rects, n);
    }
}
#endif

#if RT_DEV_VGA && !RT_VIDEO_PLANAR && (RT_VRAM_WINDOW || RT_PRESENT_WINDOW || RT_PRESENT_PATCH) && \
    !RT_CRTC_START_PLATFORM
/* These frames show VGA memory from 0 whatever the CRTC start. */
void rt_video_start_moved(void)
{
}
#endif

/* Rows a field-task present may have shown before a store it interrupted (refresh_present):
 * marked again at the next present, whatever brings it; they never bring one themselves. */
static uint16_t again_top = 200, again_bottom = 0;

static void present(void)
{
    for (uint16_t r = again_top; r < again_bottom; ++r) {
        rt_vram_rows[r].lo = 0;
        rt_vram_rows[r].hi = 320;
    }
    if (again_top < again_bottom) {
        rt_vram_top = rt_vram_top < again_top ? rt_vram_top : again_top;
        rt_vram_bottom = rt_vram_bottom > again_bottom ? rt_vram_bottom : again_bottom;
        again_top = 200;
        again_bottom = 0;
    }
    present_rows();
}

#if RT_PALETTE_ROWS
/* Before a palette change: the rows stored since the last frame, as a VGA shows them
 * before its DAC changes. A game that draws a new screen's picture and then loads its
 * palette with no frame boundary between would otherwise show the new palette over the
 * previous screen's pixels. Its own symbol, so a harness can plant it away. */
void rt_palette_rows(void);
__attribute__((noinline)) void rt_palette_rows(void)
{
    if (rt_vram_top < rt_vram_bottom) {
        present();
    }
}
#endif

#if RT_FRAME_CRTC_START
/* The CRTC start written (vga.c): the game flips to the page it drew, shown at
 * once. */
void rt_video_start(void)
{
    set_busy(1);
    present();
    set_busy(0);
}
#endif

#if RT_VRAM_WINDOW && RT_VIDEO_IO_FLUSH
/* rt_video_flush below rt_video_frame (in the replay too). */
#elif defined(RT_REPLAY)
/* Diagnostic replay: the rows stored since the last present are shown before a
 * capture, so a label inside a frame compares the reference's live VGA memory
 * with the same conversion. */
void rt_video_flush(void)
{
    present();
}
#elif RT_VIDEO_IO_FLUSH
/* Before a platform's field task stops for a while (the Amiga's I/O windows, where Exec owns the vertical
 * blank), what the VGA would show at once: the DAC and the displayed page's
 * changed groups, frame or not; a fade's last DAC writes before a load would
 * otherwise stay unseen through it. Nothing pending, nothing queued (an I/O
 * window then waits for no list). Not inside the display path. */
void rt_video_flush(void)
{
    if (busy || rt_vdrv_depth) {
        return;
    }
#if RT_VIDEO_PLANAR
    if (!DAC_CHANGED && !(rd8(BDA_MODE) == 0x13 && rt_vga_planes && rt_vga_dirty &&
                          rt_vga_displayable())) {
        return;
    }
#else
    if (!DAC_CHANGED && !(rd8(BDA_MODE) == 0x13 && rt_vram_bottom)) {
        return;
    }
#endif
    set_busy(1);
    present();
    set_busy(0);
}
#endif

/* Frames end at the game's mouse poll: polled within the last second of
 * IRQ0 deliveries at the programmed rate. */
static int framed(void)
{
    return polled && rt_irq0_runs + rt_irq0_bios - poll_irq0 < 1193182u / rt_pit_divisor;
}

/* A screen drawn or faded without a page flip (rt_video_start) is shown at the
 * frame boundary after a vertical blank (rt_video_frame), or as it stands at a
 * vertical blank after a field with no boundary, unless a driver call (or the
 * game's per-frame call the translator treats as one) published within
 * PUBLISHED_FIELDS: then its frames are the presents. */
#if RT_FRAME_UNFLIPPED_FIELDS
static int unflipped(void)
{
#if RT_VIDEO_PLANAR
    return rd8(BDA_MODE) == 0x13 && rt_vga_planes && (rt_vga_dirty || DAC_CHANGED) &&
           rt_vga_displayable() && rt_fields - publish_field >= PUBLISHED_FIELDS;
#else
    return rd8(BDA_MODE) == 0x13 && (rt_vram_bottom || DAC_CHANGED) &&
           rt_fields - publish_field >= PUBLISHED_FIELDS;
#endif
}
#endif

/* A present from rt_video_refresh. In the field task it may interrupt a generated store
 * between its mark and the store itself (rt_entry.s rt_vram_mark; a REP string's whole
 * span before its loop): the last mark's rows go again with the next present, to show
 * what the store wrote; they do not make one due (a present every field would starve the
 * guest). At a poll point (rt_video_poll_refresh) no store is open. */
static uint8_t at_poll;

#if RT_VRAM_WINDOW || RT_FRAME_UNFLIPPED_FIELDS
static void refresh_present(void)
{
    uint16_t top = rt_vram_flight_top, bottom = rt_vram_flight_bottom;
    present();
    if (!at_poll && top < bottom) {
        again_top = top;
        again_bottom = bottom;
    }
    rt_vram_flight_top = 200;
    rt_vram_flight_bottom = 0;
}
#endif

void rt_video_poll_refresh(void)
{
    at_poll = 1;
    rt_video_refresh();
    at_poll = 0;
}

/* After a vertical blank, at a poll point (rt_present_due 1) or in the field
 * task: the platform's own work once, then the frame if published, the main
 * thread is outside the driver and the display path, and (while frames end
 * at the poll) the rows are the poll's; otherwise it stays due (2). */
#if RT_VRAM_WINDOW
/* With no driver (RT_VRAM_WINDOW): the marked rows if the last poll's frame is ready or
 * the game does not poll, else the DAC alone; otherwise it stays due (2). */
void rt_video_refresh(void)
{
    plat_service();
    rt_present_due = 2;
    if (busy) {
        return;
    }
    if (rt_vram_bottom && (ready || !framed())) {
        refresh_present();
    } else if (!rt_vram_bottom || !framed()) {
        palette();
    }
}

/* INT 33h AX=3: the frame the game drew since its last poll is finished. */
void rt_video_frame(void)
{
    polled = 1;
    poll_irq0 = rt_irq0_runs + rt_irq0_bios;
    set_busy(1);
    if (rt_vram_bottom) {
        if (rt_present_due) {
            present();
        } else {
            ready = 1;
        }
    } else if (rt_present_due) {
        palette();
    }
    set_busy(0);
}

#if RT_VIDEO_IO_FLUSH
/* Before a platform's field task stops for a while (the Amiga's I/O windows, where Exec
 * owns the vertical blank): what the VGA would show at once, the DAC and the changed rows,
 * frame or not; a fade's last DAC writes before a load would otherwise stay unseen through
 * it. Not inside the display path. */
void rt_video_flush(void)
{
    if (busy) {
        return;
    }
    set_busy(1);
    if (rt_vram_bottom) {
        present();
    } else {
        palette();
    }
    set_busy(0);
}
#endif

#else
void rt_video_refresh(void)
{
    plat_service();
    rt_present_due = 2;
    if (published && !rt_vdrv_depth && !busy && (ready || !framed())) {
        present();
#if RT_FRAME_UNFLIPPED_FIELDS
    } else if (!busy && unflipped() && rt_fields - frame_field >= 2) {
        /* No poll for a whole field (a fade, a load): shown as it stands; inside the
         * driver, its open store's rows again at the next present. */
        refresh_present();
#endif
    }
}

/* rt_vdrv_return: the outermost driver call returned with rows changed. */
void rt_video_publish(void)
{
    set_busy(1);
    published = 1;
#if RT_FRAME_DRAWN
    drawn = 1;
#endif
    ready = 0;
#if RT_FRAME_UNFLIPPED_FIELDS
    publish_field = rt_fields;
#endif
    if (rt_present_due && !framed()) {
        present();
    }
    set_busy(0);
}

/* Capped: a poll returns at most once per field. The wait holds no tick: the
 * guest's IRQ0 handler touches no runtime state (the translator's footprint
 * proof), and its delivery saves the service's registers. */
static void pace(void)
{
    if (rt_fields == frame_field && rt_irq_mask == 1 && !rt_irq0_running) {
        --rt_irq_mask;
        while (rt_fields == frame_field) {
            RT_FIELD_POINT();
        }
        ++rt_irq_mask;
    }
}

/* INT 33h AX=3: the frame the game drew since its last poll is finished. */
void rt_video_frame(void)
{
#if RT_FRAME_DRAWN
    uint8_t ends = drawn;
    if (rt_frame_cap && ends) {
        pace();
    }
    drawn = 0;
#else
    if (rt_frame_cap) {
        pace();
    }
#endif
    polled = 1;
    poll_irq0 = rt_irq0_runs + rt_irq0_bios;
    if (published) {
        set_busy(1);
        if (rt_present_due) {
            present();
        } else {
            ready = 1;
        }
        set_busy(0);
#if RT_FRAME_UNFLIPPED_FIELDS
    } else if (rt_present_due && !rt_vdrv_depth && unflipped()) {
        set_busy(1);
        present();
        set_busy(0);
#endif
    }
#if RT_FRAME_DRAWN
    if (ends) {
        frame_field = rt_fields;
    }
#else
    frame_field = rt_fields;
#endif
}
#endif

#if RT_DEV_DAC
#if !RT_VRAM_WINDOW
DAC_OUT_DEFINE
#endif

#if RT_DAC_READS
uint8_t rt_dac_in(void)
{
    uint8_t v = rt_dac[dac_index * 3 + dac_component];
    if (++dac_component == 3) {
        dac_component = 0;
        ++dac_index;
    }
    return v;
}
#endif
#endif

static void dac_block(int set)
{
    uint32_t first = rt_r.bx, n = rt_r.cx, a = lin(G_ES, rt_r.dx);
    if (first + n > 256) {
        rt_unsupported("DAC block past entry 255", 0x10, 0, 0);
    }
    for (uint32_t k = first * 3; k < (first + n) * 3; ++k, ++a) {
        if (set) {
            rt_dac[k] = rd8(a) & 0x3f;
#if RT_VRAM_WINDOW
            dac_changed = 1;
#endif
        } else {
            wr8(a, rt_dac[k]);
        }
    }
}

void rt_int10(void)
{
    set_busy(1);
    switch (AH(rt_r.ax)) {
    case 0x00:
        if (AL(rt_r.ax) == 0x03) {
            /* An exit restores the mode AH=0Fh read at start: the BIOS
             * fields as DOSBox-X sets them; text memory and the display are
             * not modelled, nothing reads them after. */
            bda_mode(0x03, 80, 0x1000, 16);
            break;
        }
        set_mode();
        vram_all();
#if RT_VRAM_WINDOW
        dac_changed = 1;   /* shown at the next present or blank */
#else
#if RT_PALETTE_ROWS
        rt_palette_rows();
#endif
#if RT_DEV_EGA
        if (ega_mode()) {
            ega_palette();
        } else
#endif
        {
            plat_palette(rt_dac);
        }
#endif
        break;
#if RT_VIDEO_CURSOR_READ
    case 0x03:  /* cursor position (BH's page, 0450h) and shape (0460h) from the BIOS data
                 * area: text output is not modelled and does not move it */
        if (rt_r.bx >> 8 > 7) {
            rt_unsupported("video BIOS cursor read of a page above 7", 0x10, 0, 0);
        }
        rt_r.dx = rd16(BDA_CURSOR + 2u * (rt_r.bx >> 8));
        rt_r.cx = rd16(BDA_CURSOR_SHAPE);
        break;
#endif
#if RT_VIDEO_CHAR_READ
    case 0x08:  /* character and attribute at the cursor: text memory is not
                 * modelled; the reference's text screen is blank there (0720h) */
        if (rd8(BDA_MODE) != 0x03) {
            rt_unsupported("video BIOS character read outside text mode", 0x10, 0, 0);
        }
        rt_r.ax = 0x0720;
        break;
#endif
#if RT_VIDEO_ALT_SELECT
    case 0x12:  /* EGA information (BL=10h): colour, 256 KiB, the reference's
                 * switches and feature bits */
        if ((uint8_t)rt_r.bx != 0x10) {
            rt_unsupported("video BIOS alternate select other than BL=10h", 0x10, 0, 0);
        }
        rt_r.bx = 0x0003;
        rt_r.cx = 0x0f09;
        break;
#endif
#if RT_VIDEO_QUERIES
    case 0x1a:  /* display combination code: AX=001Ah, BX=0008h (VGA colour
                 * active, none alternate) */
        if (AL(rt_r.ax) != 0x00) {
            rt_unsupported("video BIOS display combination set", 0x10, 0, 0);
        }
        rt_r.ax = 0x001a;
        rt_r.bx = 0x0008;
        break;
#endif
    case 0x0f:  /* current mode, columns, page */
        rt_r.ax = (uint16_t)(rd8(BDA_COLUMNS) << 8 | rd8(BDA_MODE));
        SET_AH(rt_r.bx, rd8(BDA_PAGE));
        break;
    case 0x10:
#if RT_DEV_EGA
        if (AL(rt_r.ax) == 0x02) {
            /* all attribute palette registers and the overscan from ES:DX */
            uint32_t a = lin(G_ES, rt_r.dx);
            for (int k = 0; k < 16; ++k) {
                rt_ega_regs.attr[k] = rd8(a + (uint32_t)k);
            }
            rt_ega_regs.overscan = rd8(a + 16);
            if (ega_mode()) {
#if RT_PALETTE_ROWS
                rt_palette_rows();
#endif
                ega_palette();
            }
        } else
#endif
        if (AL(rt_r.ax) == 0x12) {
            dac_block(1);
#if !RT_VRAM_WINDOW
#if RT_PALETTE_ROWS
            rt_palette_rows();
#endif
            plat_palette(rt_dac);
#endif
        } else if (AL(rt_r.ax) == 0x17) {
            dac_block(0);
#if RT_VIDEO_QUERIES
        } else if (AL(rt_r.ax) == 0x09) {   /* all palette registers and overscan */
            for (uint32_t k = 0; k < 17; ++k) {
                wr8(lin(G_ES, (uint16_t)(rt_r.dx + k)), attr_palette[k]);
            }
        } else if (AL(rt_r.ax) == 0x15) {   /* one DAC register: DH red, CH green, CL blue */
            const uint8_t *c = &rt_dac[(uint8_t)rt_r.bx * 3];
            SET_AH(rt_r.dx, c[0]);
            rt_r.cx = (uint16_t)(c[1] << 8 | c[2]);
#endif
        } else {
            rt_unsupported("video BIOS palette function", 0x10, 0, 0);
        }
        break;
    default:
        rt_unsupported("video BIOS function", 0x10, 0, 0);
    }
    set_busy(0);
}

#ifdef RT_RESUME
/* The display's state for a resumed run (snapshot.c); a save inside the display path is
 * declined. */
int rt_video_fields(rt_field_fn *f, void *ctx, int saving)
{
    if (saving && busy) {
        return RT_UNSAVED_HANDLER;
    }
    f(ctx, "video.dac", rt_dac, sizeof rt_dac);
#if RT_DEV_DAC
    f(ctx, "video.dac_index", &dac_index, sizeof dac_index);
    f(ctx, "video.dac_component", &dac_component, sizeof dac_component);
    f(ctx, "video.dac_changed", &dac_changed, sizeof dac_changed);
#endif
    f(ctx, "video.vram_rows", rt_vram_rows, sizeof rt_vram_rows);
    f(ctx, "video.vram_top", &rt_vram_top, sizeof rt_vram_top);
    f(ctx, "video.vram_bottom", &rt_vram_bottom, sizeof rt_vram_bottom);
#if RT_VRAM_WINDOW
    f(ctx, "video.vram_ds_on", (void *)&rt_vram_ds_on, sizeof rt_vram_ds_on);
    f(ctx, "video.vram_ds_falls", &rt_vram_ds_falls, sizeof rt_vram_ds_falls);
#endif
    f(ctx, "video.vdrv_depth", &rt_vdrv_depth, sizeof rt_vdrv_depth);
    f(ctx, "video.polled", &polled, sizeof polled);
    f(ctx, "video.ready", &ready, sizeof ready);
    f(ctx, "video.poll_irq0", &poll_irq0, sizeof poll_irq0);
    f(ctx, "video.present_due", &rt_present_due, sizeof rt_present_due);
    f(ctx, "video.fields", &rt_fields, sizeof rt_fields);
#if !RT_VRAM_WINDOW
    f(ctx, "video.published", &published, sizeof published);
    f(ctx, "video.frame_field", &frame_field, sizeof frame_field);
#endif
#if RT_FRAME_DRAWN
    f(ctx, "video.drawn", &drawn, sizeof drawn);
#endif
#if RT_FRAME_UNFLIPPED_FIELDS
    f(ctx, "video.publish_field", &publish_field, sizeof publish_field);
#endif
#if !RT_VIDEO_PLANAR && !RT_PRESENT_WINDOW && !RT_PRESENT_PATCH
    f(ctx, "video.whole", &whole, sizeof whole);
    f(ctx, "video.frame", frame, sizeof frame);
#if RT_DEV_VGA && RT_CRTC_START_PLATFORM
    f(ctx, "video.presented_start", &presented_start, sizeof presented_start);
#endif
#elif RT_PRESENT_WINDOW && !RT_VRAM_WINDOW
    f(ctx, "video.raw", raw, sizeof raw);
#elif RT_PRESENT_PATCH
#if RT_DEV_EGA
    f(ctx, "video.frame", frame, sizeof frame);
#endif
#if RT_PRESENT_PATCH_COMPARE
    f(ctx, "video.shadow_whole", &shadow_whole, sizeof shadow_whole);
    f(ctx, "video.shadow", shadow, sizeof shadow);
#endif
#if RT_DEV_VGA && RT_CRTC_START_PLATFORM
    f(ctx, "video.presented_start", &presented_start, sizeof presented_start);
#endif
#endif
    return 0;
}
#endif
