/* I/O ports as devices of the reference machine: PIC, PIT and the OPL2 (at RT_OPL_BASE), and
 * those a port selects (port.h RT_DEV_*): the keyboard controller, port 61h, the OPL timers,
 * the gameport, the Sound Blaster DSP and its DMA channel 1; the VGA registers (vga.c) or
 * the EGA's (ega.c), and the DAC and input status. Any other port stops. */
#include "runtime.h"
#include "platform.h"

/* PIC: the mask register (the reference's at the entry, RT_PIC_MASK); the
 * non-specific EOI is answered in rt_out8 (rt_entry.s). */
static uint8_t pic_mask = RT_PIC_MASK;
#if RT_DEV_SLAVE_PIC
/* The slave PIC's mask, the reference's at the entry (RT_PIC_MASK2); no slave
 * IRQ is modelled */
static uint8_t pic_mask2 = RT_PIC_MASK2;
#endif

#if RT_DSP_OWED || RT_IRQ1_GUEST
int rt_pic_masked(uint8_t irq)
{
    return pic_mask >> irq & 1;
}
#endif

/* PIT: per channel the access mode of its control word (1 lo, 2 hi, 3 lo/hi)
 * and the lo/hi toggle; channel 0's reload (0 = 65536) sets the tick rate.
 * BIOS start state: all channels lo/hi. */
static uint8_t pit_access[3] = {3, 3, 3}, pit_high[3];
#if RT_PIT_LATCHES
/* Counter latch (control word access 0): the count plat_pit_count gave and
 * the bytes of it still to read (2 lo/hi, 1 for access 1 or 2): channel 0
 * (any channel with RT_PIT_LATCH_ANY) latched, then lo and hi read. */
static uint16_t pit_latched[3];
static uint8_t pit_latch_left[3];
#endif
RT_ALIGNED static uint16_t pit_reload[3];
/* The port's PIT hooks (port.h RT_PIT_LATCH_COUNT, RT_PORT_DATA_PIT). */
#define RT_PORT_DATA_PIT
#include "port_data.c"
#undef RT_PORT_DATA_PIT
RT_ALIGNED uint32_t rt_pit_divisor = 0x10000;

/* AdLib: index register, the written OPL2 register file and the key-on
 * edges per channel (fm_paula.c); rt_out8 (rt_entry.s) answers its byte
 * writes. */
uint8_t rt_opl_index;
RT_ALIGNED uint8_t rt_opl[256];
uint8_t rt_opl_keyon[9];

#if RT_DEV_OPL_TIMERS
/* The OPL2 timers as the status port (RT_OPL_BASE) shows them, DOSBox-X's (adlib.cpp
 * Chip::Write register 4, Chip::Read): a started timer that is not masked has
 * overflowed at once here (bit 7 and its own bit 6 or 5, over the OPL2's 06h);
 * plat_dsp_status adds the device's timing, which only delays the flags. */
static uint8_t opl_enabled[2], opl_masked[2], opl_overflow[2];

static void opl_timers(uint8_t v)
{
    rt_opl[4] = v;
    if (v & 0x80) {
        opl_overflow[0] = opl_overflow[1] = 0;
        return;
    }
    for (int k = 0; k < 2; ++k) {
        if (v & (1 << k)) {
            if (!opl_enabled[k]) {
                opl_overflow[k] = 0;
            }
            opl_enabled[k] = 1;
        } else {
            opl_enabled[k] = 0;
        }
        opl_masked[k] = (v & (0x40 >> k)) != 0;
        if (opl_masked[k]) {
            opl_overflow[k] = 0;
        }
    }
}

static uint8_t opl_status(void)
{
    uint8_t v = 0x06;
    for (int k = 0; k < 2; ++k) {
        if (opl_enabled[k] && !opl_masked[k]) {
            opl_overflow[k] = 1;
        }
        if (opl_overflow[k]) {
            v |= (uint8_t)(0x80 | 0x40 >> k);
        }
    }
    return plat_dsp_status(RT_OPL_BASE, v);
}
#endif
/* The port's high-level entries' switches (port.h RT_PORT_DATA_PORTS). */
#define RT_PORT_DATA_PORTS
#include "port_data.c"
#undef RT_PORT_DATA_PORTS

#if RT_DEV_GAMEPORT
/* Gameport: with rt_joystick, the trigger latches the axes and each read
 * counts; an axis bit stays 1 for its latched number of reads, so a timing
 * loop measures the latch on any CPU. Without a joystick (the reference fits
 * none) stick B's axes never time out and its buttons read released, as the
 * reference's. */
uint8_t rt_joystick;
RT_ALIGNED volatile uint16_t rt_joystick_axis[2];
volatile uint8_t rt_joystick_buttons;
RT_ALIGNED static uint16_t joystick_latch[2], joystick_reads;
#if RT_GAMEPORT_TICKED
/* A game that counts its reads with IF set keeps a sample only if its tick did not change
 * during the read: which read IRQ0 lands in depends on time, so the reads are numbered
 * and the platform may deliver IRQ0 at a given one (platform.h plat_joystick_tick). */
volatile uint32_t rt_joystick_reads, rt_joystick_tick_read;
#endif

static uint8_t joystick_in(void)
{
    if (joystick_reads < 0xffff) {
        ++joystick_reads;
    }
    return (uint8_t)(0xcc | (~rt_joystick_buttons & 3) << 4 |
                     (joystick_reads <= joystick_latch[0]) |
                     (joystick_reads <= joystick_latch[1]) << 1);
}
#endif

static void pit_control(uint8_t v)
{
    uint8_t ch = v >> 6, access = (v >> 4) & 3;
#if !RT_PIT_LATCHES
    if (ch == 3 || access == 0) {
        rt_stop("PIT read-back or latch command", v, 0);
    }
#else
    if (ch == 3) {
        rt_stop("PIT read-back command", v, 0);
    }
    if (access == 0) {
#if !RT_PIT_LATCH_ANY
        if (ch != 0) {
            rt_stop("PIT latch of another channel than 0", v, 0);
        }
#endif
        pit_latched[ch] = RT_PIT_LATCH_COUNT(ch);
        pit_latch_left[ch] = pit_access[ch] == 3 ? 2 : 1;
        return;
    }
#endif
    pit_access[ch] = access;
    pit_high[ch] = 0;
}

static void pit_data(uint8_t ch, uint8_t v)
{
    uint8_t access = pit_access[ch];
    int high = access == 2 || (access == 3 && pit_high[ch]);
    pit_reload[ch] = high ? (uint16_t)((pit_reload[ch] & 0x00ff) | v << 8)
                          : (uint16_t)((pit_reload[ch] & 0xff00) | v);
    if (access == 3) {
        pit_high[ch] ^= 1;
    }
    if (ch == 0 && (access != 3 || !pit_high[ch])) {
        rt_pit_divisor = pit_reload[0] ? pit_reload[0] : 0x10000;
        plat_timer_rate(rt_pit_divisor);
        if (rt_bench) {
            rt_bench_watch();
        }
    }
}

#if RT_DEV_DSP
/* Sound Blaster DSP at 220h (BLASTER A220 I7 D1) and its DMA channel 1: DSP
 * commands 40h, 14h, D0h, D1h, D3h; DMA channel 1 through ports 02h, 03h,
 * 0Ah-0Ch and 83h. A detection resets the DSP (226h 1, 0), reads the ready
 * bit (22Eh) and the AAh answer (22Ah) and checks the write status (22Ch)
 * before each command byte. Digital sound plays blocks: DMA channel 1
 * programmed, then 14h with the length; the DSP raises IRQ 7 when the block
 * has played, and the driver's INT 0Fh handler takes it. Status reads answer
 * as the model stands; plat_dsp_status adds the device's timing. */
static uint8_t dsp_reset, dsp_ready;
static uint8_t dsp_command, dsp_args, dsp_arg[2];   /* a command awaiting argument bytes */
#if RT_DSP_OWED
/* The block rate in Hz; DOSBox-X's DSP_Reset sets 22050 until a 40h time
 * constant (a driver's IRQ test may play a 1-byte block before any). */
static uint32_t dsp_rate = 22050;
#else
static uint8_t dsp_time_constant;   /* 0: none yet, a block stops */
#endif
uint8_t rt_sb_playing;      /* block ends owed: started, IRQ 7 not yet taken (machine.c) */
uint8_t rt_sb_speaker;      /* D1h on, D3h off; off at reset (Paula speech volume) */

/* 8237 channel 1: base address and count (lo, hi through the flip-flop),
 * page (83h), mode (0Bh), single mask (0Ah; masked at reset). */
static uint8_t dma_flip, dma_masked = 1, dma_mode;
static uint16_t dma_address, dma_count;
static uint8_t dma_page;

static uint8_t dsp_in(uint16_t port)
{
    uint8_t v;
    switch (port) {
    case 0x22e:                                      /* bit 7: data available */
#if RT_DSP_OWED
        if (rt_irq7_line) {     /* acknowledges a raised IRQ 7 not yet taken (runtime.h) */
            rt_irq7_line = 0;
            if (rt_sb_playing) {
                --rt_sb_playing;
            }
        }
#endif
        v = dsp_ready ? 0xaa : 0x2a;
        break;
    case 0x22a:
        if (!dsp_ready) {
            rt_stop("DSP data read with none available", port, 0);
        }
        dsp_ready = 0;
        return 0xaa;
    case 0x22c: v = 0x2a; break;                     /* bit 7 clear: ready for a byte */
    default: rt_stop("unsupported DSP port in", port, 0);
    }
    return plat_dsp_status(port, v);
}

/* 14h's length is complete: the block from channel 1's address. */
static void dsp_dma_block(uint32_t length)
{
    if (dma_masked || dma_mode != 0x49) {
        rt_stop("DSP block without DMA channel 1 ready (mask, mode)", dma_masked, dma_mode);
    }
    if ((uint32_t)dma_count + 1 < length || (uint32_t)dma_address + length > 0x10000) {
        rt_stop("DSP block beyond DMA channel 1's count or page (count, length)", dma_count, length);
    }
#if RT_DSP_OWED
    /* The block ends owed count. A block replacing one whose IRQ 7 is raised
     * and not yet taken (D0h leaves the line raised, below) owes both ends:
     * DOSBox-X's PIC still delivers the raised one (the pinned sblaster.cpp,
     * DERIVED). Over a block still playing it is a stop: a driver that halts
     * first (D0h) never overlaps. */
    if (rt_sb_playing && !rt_irq7_line) {
        rt_stop("DSP block while one plays (length)", length, 0);
    }
    ++rt_sb_playing;
    plat_sb_block((uint32_t)dma_page << 16 | dma_address, length, dsp_rate);
#else
    /* One block at a time, its IRQ 7 taken before the next starts. */
    if (rt_sb_playing) {
        rt_stop("DSP block while one plays (length)", length, 0);
    }
    if (dsp_time_constant == 0) {
        rt_stop("DSP block without a time constant", length, 0);
    }
    rt_sb_playing = 1;
    plat_sb_block((uint32_t)dma_page << 16 | dma_address, length,
                  1000000u / (256u - dsp_time_constant));
#endif
}

static void dsp_out(uint16_t port, uint8_t v)
{
    if (port == 0x226) {
        if (v == 1) {
            dsp_reset = 1;
        } else if (v == 0 && dsp_reset) {
            dsp_reset = 0;
            dsp_ready = 1;
#if RT_DSP_OWED
            dsp_rate = 22050;
#endif
            rt_sb_speaker = 0;
        } else {
            rt_stop("DSP reset sequence", v, dsp_reset);
        }
        return;
    }
    if (dsp_args) {
        dsp_arg[--dsp_args] = v;
        if (dsp_args) {
            return;
        }
        if (dsp_command == 0x40) {
#if RT_DSP_OWED
            dsp_rate = 1000000u / (256u - dsp_arg[0]);
#else
            dsp_time_constant = dsp_arg[0];
#endif
        } else {            /* 14h: length - 1, lo then hi */
            dsp_dma_block((uint32_t)(dsp_arg[1] | dsp_arg[0] << 8) + 1);
        }
        return;
    }
    switch (v) {
    case 0x40: dsp_command = v; dsp_args = 1; return;    /* time constant */
    case 0x14: dsp_command = v; dsp_args = 2; return;    /* 8-bit single-cycle DMA output */
    case 0xd1: rt_sb_speaker = 1; return;                /* speaker on */
    case 0xd3: rt_sb_speaker = 0; return;                /* speaker off */
#if RT_DSP_OWED
    case 0xd0:          /* halt DMA (DOSBox-X sblaster.cpp: MODE_DMA_PAUSE, the block's
                         * end event removed, no IRQ 7), as a driver halts a playing
                         * block before the next 40h and 14h. Continue (D4h) is not
                         * modelled. After the block's end with its IRQ 7 raised and not
                         * yet taken the line stays raised: DOSBox-X removes only the
                         * pending events, and the PIC delivers the IRQ (DERIVED, the
                         * pinned sblaster.cpp). */
        if (rt_irq7_line && rt_sb_playing <= 1) {
            return;
        }
        if (rt_sb_playing) {
            --rt_sb_playing;        /* the playing block's; a raised one stays owed */
            plat_sb_halt();
        }
        return;
#else
    case 0xd0:          /* halt DMA: a halt while a block plays would cancel its IRQ 7 */
        if (!rt_sb_playing) {
            return;
        }
        rt_stop("DSP halt while a block plays", v, 0);
#endif
    }
    rt_stop("unsupported DSP command", v, 0);
}

static void dma_out(uint16_t port, uint8_t v)
{
    switch (port) {
    case 0x02:
        dma_address = dma_flip ? (uint16_t)((dma_address & 0xff) | v << 8)
                               : (uint16_t)((dma_address & 0xff00) | v);
        dma_flip ^= 1;
        return;
    case 0x03:
        dma_count = dma_flip ? (uint16_t)((dma_count & 0xff) | v << 8)
                             : (uint16_t)((dma_count & 0xff00) | v);
        dma_flip ^= 1;
        return;
    case 0x0a:
        if ((v & 3) == 1) {
            dma_masked = (v & 4) != 0;
            return;
        }
        break;
    case 0x0b:
        if ((v & 3) == 1) {
            dma_mode = v;
            return;
        }
        break;
    case 0x0c: dma_flip = 0; return;
    case 0x83: dma_page = v; return;
    }
    rt_stop("unsupported DMA write (port, value)", port, v);
}
#endif

#if RT_PIT_LATCHES
/* A counter read: the latched count's next byte (lo first in access 3). */
static uint8_t pit_read(uint8_t ch)
{
    if (!pit_latch_left[ch]) {
        rt_stop("PIT counter read without a latch (channel)", ch, 0);
    }
    uint8_t access = pit_access[ch];
    int high = access == 2 || (access == 3 && pit_latch_left[ch] == 1);
    --pit_latch_left[ch];
    return (uint8_t)(high ? pit_latched[ch] >> 8 : pit_latched[ch]);
}
#endif

#if RT_DEV_KBC
/* The keyboard controller for a game's LED update: status 64h reads 1Ch, with
 * bit 0 while a byte waits in 60h; command EDh and its LED byte (bits 0-2) each
 * answer FAh (the reference's status 1Ch then 1Dh and FAh per byte). The
 * reference delivers no IRQ 1 for the answers, and its status reads 1Ch for a
 * while before the answer: the delay is time, not modelled (a polling loop at
 * cli sees the answer later). */
static uint8_t kbc_data, kbc_full, kbc_led;

static uint8_t kbc_in(uint16_t port)
{
    if (port == 0x64) {
        return (uint8_t)(0x1c | kbc_full);
    }
    if (!kbc_full) {
        rt_stop("keyboard data read with none waiting", port, 0);
    }
    kbc_full = 0;
    return kbc_data;
}

/* The byte IRQ 1 brings, for the program's own INT 09h handler (input.c
 * rt_keyboard_latch): in 60h before the handler runs, status bit 0 until read. */
void rt_kbc_latch(uint8_t v)
{
    if (kbc_full) {
        rt_stop("keyboard byte latched over an unread one", v, kbc_data);
    }
    kbc_data = v;
    kbc_full = 1;
}

static void kbc_out(uint8_t v)
{
    if (kbc_full) {
        rt_stop("keyboard command with an answer waiting", v, kbc_data);
    }
    if (kbc_led) {
        if (v & ~7u) {
            rt_stop("keyboard LED byte", v, 0);
        }
        kbc_led = 0;
    } else if (v == 0xed) {
        kbc_led = 1;
    } else {
        rt_stop("unsupported keyboard command", v, 0);
    }
    kbc_data = 0xfa;
    kbc_full = 1;
}
#endif

#if RT_DEV_PORT61
/* Port 61h for an INT 09h handler's acknowledge pulse (in, set bit 7, out, clear
 * it, out). DOSBox-X keyboard.cpp read_p61: the low four bits as written, bit 5
 * set while the timer 2 gate (bit 0) is off, bit 4 the refresh toggle
 * (time-based: read here as 0; a handler that only writes it back). The speaker
 * bits (0, 1) are not modelled: setting either stops. */
static uint8_t port61;

static uint8_t p61_in(void)
{
    return (uint8_t)((port61 & 0x0f) | 0x20);
}

static void p61_out(uint8_t v)
{
    if (v & 3) {
        rt_stop("PC speaker gate or output on (port 61h)", v, 0);
    }
    port61 = v;
}
#endif

uint32_t rt_port_in(uint32_t port, uint32_t width)
{
    port &= 0xffff;
    if (width == 8) {
#if RT_DEV_VGA
        int vga = rt_vga_in(port);    /* the VGA registers (vga.c) */
        if (vga >= 0) {
            return (uint32_t)vga;
        }
#endif
        switch (port) {
        case 0x21: return pic_mask;
#if RT_DEV_SLAVE_PIC
        case 0xa1: return pic_mask2;
#endif
#if RT_DEV_KBC
        case 0x60: case 0x64: return kbc_in((uint16_t)port);
#endif
#if RT_DEV_PORT61
        case 0x61: return p61_in();
#endif
#if RT_PIT_LATCHES
        case 0x40: case 0x41: case 0x42: return pit_read((uint8_t)(port - 0x40));
#endif
#if RT_DEV_DSP
        case 0x22a: case 0x22c: case 0x22e: return dsp_in((uint16_t)port);
#endif
#if RT_DEV_OPL_TIMERS
        case RT_OPL_BASE: return opl_status();
#endif
#if RT_DEV_DSP && RT_DSP_OWED
        case 0x226: return 0xff;    /* the reset port reads FFh (a reset's delay loop) */
#endif
#if RT_DEV_DAC
        case 0x3c9: return rt_dac_in();
        case 0x3da: return plat_vga_status();
#endif
#if RT_DEV_GAMEPORT
#if RT_GAMEPORT_TICKED
        case 0x201:
            if (++rt_joystick_reads == rt_joystick_tick_read) {
                plat_joystick_tick(rt_joystick_reads);
            }
            return rt_joystick ? joystick_in() : 0xff;
#else
        case 0x201: return rt_joystick ? joystick_in() : 0xff;  /* no joystick: axes never time out */
#endif
#endif
        }
    }
    rt_stop("unsupported port in (port, width)", port, width);
}

void rt_port_out(uint32_t port, uint32_t value, uint32_t width)
{
    port &= 0xffff;
    uint8_t v = (uint8_t)value;
#if RT_DEV_VGA
    if (rt_vga_out(port, value, width)) {  /* the VGA registers (vga.c) */
        return;
    }
#endif
    if (width == 8) {
        switch (port) {
        case 0x21: pic_mask = v; return;
#if RT_DEV_KBC
        case 0x60: kbc_out(v); return;
#endif
#if RT_DEV_PORT61
        case 0x61: p61_out(v); return;
#endif
#if RT_DEV_SLAVE_PIC
        case 0xa1:
            if (v != pic_mask2) {
                rt_stop("slave PIC mask change", pic_mask2, v);
            }
            return;
#endif
        case 0x40: case 0x41: case 0x42: pit_data((uint8_t)(port - 0x40), v); return;
        case 0x43: pit_control(v); return;
#if RT_DEV_DSP
        case 0x226: case 0x22c: dsp_out((uint16_t)port, v); return;
#endif
#if RT_DEV_OPL_TIMERS
        case RT_OPL_BASE + 1:       /* rt_out8 passes register 4 only */
            if (rt_opl_index != 4) {
                rt_stop("OPL data write outside rt_out8", rt_opl_index, v);
            }
            opl_timers(v);
            return;
#endif
#if RT_DEV_DSP
        case 0x02: case 0x03: case 0x0a: case 0x0b: case 0x0c: case 0x83:
            dma_out((uint16_t)port, v);
            return;
#endif
#if RT_DEV_DAC
        case 0x3c7: case 0x3c8: case 0x3c9: rt_dac_out((uint16_t)port, v); return;
#endif
#if RT_DEV_GAMEPORT
        case 0x201:                 /* joystick one-shots */
            joystick_latch[0] = rt_joystick_axis[0];
            joystick_latch[1] = rt_joystick_axis[1];
            joystick_reads = 0;
            return;
#endif
        }
    }
#if RT_DEV_EGA
    if (rt_ega && rt_ega_out(port, value, width)) {     /* the EGA's registers (ega.c) */
        return;
    }
#endif
    rt_stop("unsupported port out (port, width)", port, width);
}
