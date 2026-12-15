/* Machine model: the guest memory and CPU state the reference machine (DOSBox-X) presents
 * at the program's entry, the EXEC of the port's executable, interrupt and fault delivery
 * and the dispatch lookup. The reference's values are the port's (port_config.h,
 * port_data.c): its snapshots at the entry, checked by its host harness against later
 * snapshots and the service log. */
#include "runtime.h"
#include "platform.h"

RT_ALIGNED struct rt_regs rt_r;
RT_ALIGNED uint8_t *rt_guest;
uint16_t rt_entry_cs, rt_entry_ip;
uint16_t rt_deliver_cs, rt_deliver_ip;
RT_ALIGNED void *rt_deliver_code;      /* the handler's translated entry (rt_lookup, far) */

/* The launch's command tail (RT_COMMAND_TAIL), the environment, the interrupt vectors, the
 * BIOS data area (RT_BIOS_DATA) and INT 15h AH=C0h's configuration table (RT_BIOS_CONFIG)
 * at the entry (port.h RT_PORT_DATA_MACHINE). */
#define RT_PORT_DATA_MACHINE
#include "port_data.c"
#undef RT_PORT_DATA_MACHINE

static void put_bytes(uint32_t a, const void *src, uint32_t n)
{
    const uint8_t *s = src;
    while (n--) {
        wr8(a++, *s++);
    }
}

static void mcb(uint16_t seg, char type, uint16_t owner, uint16_t paras, const char *name)
{
    uint32_t a = lin(seg, 0);
    wr8(a, (uint8_t)type);
    wr16(a + 1, owner);
    wr16(a + 3, paras);
    put_bytes(a + 8, name, 8);
}

/* DOS 5 PSP as DOSBox-X builds it for EXEC from the shell. */
static void psp(uint16_t seg)
{
    static const uint8_t jft[20] = {1, 1, 1, 0, 2, 0xff, 0xff, 0xff, 0xff, 0xff,
                                    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
    uint32_t p = lin(seg, 0);
    wr16(p + 0x00, 0x20cd);                   /* INT 20h */
    wr16(p + 0x02, RT_TOP_SEG);
    put_bytes(p + 0x05, "\x9a\xf0\xfe\x1d\xf0", 5);  /* reference CP/M far call */
    wr16(p + 0x0a, RT_PSP_INT22_OFF); wr16(p + 0x0c, RT_PSP_INT22_SEG);
    wr16(p + 0x0e, RT_PSP_INT23_OFF); wr16(p + 0x10, RT_PSP_HANDLER_SEG);
    wr16(p + 0x12, RT_PSP_INT24_OFF); wr16(p + 0x14, RT_PSP_HANDLER_SEG);
    wr16(p + 0x16, RT_PARENT_PSP);
    put_bytes(p + 0x18, jft, sizeof jft);
    wr16(p + 0x2c, RT_ENV_SEG);
    wr16(p + 0x2e, RT_PSP_SAVED_SP); wr16(p + 0x30, RT_PSP_SAVED_SS);  /* the shell's SS:SP */
    wr16(p + 0x32, 20);
    wr16(p + 0x34, 0x18); wr16(p + 0x36, seg);
    wr16(p + 0x38, 0xffff); wr16(p + 0x3a, 0xffff);
    wr16(p + 0x40, 0x0005);                   /* DOS version 5.0 */
    put_bytes(p + 0x50, "\xcd\x21\xcb", 3);
#if RT_COMMAND_TAIL
    RT_COMMAND_TAIL_HOOK(command_tail);
    /* FCBs 1 and 2 from the first two arguments (single characters, one space apart) */
    for (int f = 0; f < 2; ++f) {
        uint32_t fcb = p + 0x5c + 0x10 * f;
        for (int k = 1; k < 12; ++k) {
            wr8(fcb + k, ' ');
        }
        wr8(fcb + 1, (uint8_t)command_tail[1 + 2 * f]);
    }
    wr8(p + 0x80, sizeof command_tail - 1);
    put_bytes(p + 0x81, command_tail, sizeof command_tail - 1);
    wr8(p + 0x81 + sizeof command_tail - 1, '\r');
#else
    for (int f = 0; f < 2; ++f) {       /* FCBs 1 and 2: no arguments */
        uint32_t fcb = p + 0x5c + 0x10 * f;
        for (int k = 1; k < 12; ++k) {
            wr8(fcb + k, ' ');
        }
    }
    wr8(p + 0x80, 0);                   /* empty command tail */
    wr8(p + 0x81, '\r');
#endif
}

static void fail_read(int32_t got, int32_t want)
{
    if (got != want) {
        rt_stop(RT_PORT_EXE " short read", (uint32_t)got, (uint32_t)want);
    }
}

#if RT_EXEC_EXEPACK
/* An EXEPACK root (RT_EXEC_EXEPACK), unpacked natively as its stub unpacks it. The header
 * at the stub's CS:0000 is real_IP, real_CS, mem_start, exepack_size, real_SP, real_SS,
 * dest_len (paragraphs), in the 18-byte layout skip_len (paragraphs; 1 in the 16-byte
 * one), then "RB"; the header's length is the entry IP. The stub sets mem_start to the load
 * segment, moves its exepack_size bytes to the load segment + dest_len (left there, as on
 * a PC), unpacks backward from the packed image's end (the stub's segment, both ends
 * skip_len - 1 paragraphs lower) over at most 16 FFh bytes of padding: B0h/B1h fills a
 * count with a byte, B2h/B3h copies a count, bit 0 marks the last command. Then the packed
 * relocations after the stub's message: 16 sections, a count word and the offsets, the
 * section's segment 1000h past the previous one's; each fixup adds the load segment. It
 * leaves through real_CS (relocated in the moved header) : real_IP with AX = the PSP,
 * BX = 0, CX = 0 (the loops' ends), DX = F000h (the last section), SI = SS = real_SS +
 * load, DI = SP = real_SP, DS = ES = the PSP and BP as the EXEC gave it. The interrupt and
 * BIOS frames the timer pushed below the stub's own stack while it ran (18 bytes in a
 * port's reference, timing-dependent) are not reproduced: a lockstep compare masks them.
 * Anything else stops. */
static void exepack(uint16_t psp_seg)
{
    static const char message[] = "Packed file is corrupt";
    uint16_t load = psp_seg + 0x10, head = rt_entry_ip;
    uint32_t base = lin(load, 0), h = lin(rt_entry_cs, 0);
    if ((head != 16 && head != 18) || rd16(h + head - 2) != 0x4252) {
        rt_stop(RT_PORT_EXE " has no EXEPACK header", head, rd16(h + head - 2));
    }
    uint16_t size = rd16(h + 6), dest_len = rd16(h + 12), skip = head == 18 ? rd16(h + 14) : 1;
    uint32_t to = lin((uint16_t)(load + dest_len), 0);
    if (size < head || skip == 0 || (uint32_t)(skip - 1) * 16u > h - base || to < h ||
        to + size > RT_GUEST_BYTES) {
        rt_stop(RT_PORT_EXE ": EXEPACK header out of range", size, skip);
    }
    wr16(h + 4, load);                          /* mem_start */
    for (uint32_t k = size; k--; ) {            /* std; rep movsb */
        wr8(to + k, rd8(h + k));
    }
    uint32_t r = to + head, end = to + size;
    for (;; ++r) {                              /* the relocations follow the message */
        if (end - r < sizeof message - 1) {
            rt_stop(RT_PORT_EXE ": no EXEPACK stub message", size, 0);
        }
        uint32_t k = 0;
        while (k < sizeof message - 1 && rd8(r + k) == (uint8_t)message[k]) {
            ++k;
        }
        if (k == sizeof message - 1) {
            r += k;
            break;
        }
    }
    uint32_t src = h - (skip - 1) * 16u, dst = to - (skip - 1) * 16u;
    for (int n = 0; n < 16 && src > base && rd8(src - 1) == 0xff; ++n) {
        --src;
    }
    for (uint8_t c = 0; !(c & 1); ) {
        if (src - base < 3) {
            rt_stop(RT_PORT_EXE ": packed file is corrupt", src, 0);
        }
        c = rd8(src - 1);
        uint16_t n = rd16(src - 3);
        src -= 3;
        if ((c & 0xfe) == 0xb0 && src > base && n <= dst - base) {
            uint8_t fill = rd8(--src);
            while (n--) {
                wr8(--dst, fill);
            }
        } else if ((c & 0xfe) == 0xb2 && n <= src - base && n <= dst - base) {
            while (n--) {
                wr8(--dst, rd8(--src));
            }
        } else {
            rt_stop(RT_PORT_EXE ": packed file is corrupt", src, c);
        }
    }
    for (uint16_t seg = 0; ; seg += 0x1000) {
        if (end - r < 2) {
            rt_stop(RT_PORT_EXE ": EXEPACK relocations out of range", seg, 0);
        }
        uint16_t n = rd16(r);
        r += 2;
        if (n > (end - r) / 2) {
            rt_stop(RT_PORT_EXE ": EXEPACK relocations out of range", seg, n);
        }
        for (; n; --n, r += 2) {
            uint32_t a = lin((uint16_t)(load + seg), rd16(r));
            wr16(a, rd16(a) + load);
        }
        if (seg == 0xf000) {
            break;
        }
    }
    wr16(to + 2, rd16(to + 2) + load);          /* real_CS */
    rt_entry_ip = rd16(to);
    rt_entry_cs = rd16(to + 2);
    rt_r.ax = psp_seg; rt_r.bx = 0; rt_r.cx = 0; rt_r.dx = 0xf000;
    rt_r.si = G_SS = load + rd16(to + 10);
    rt_r.di = rt_r.sp = rd16(to + 8);
    G_ES = G_DS = psp_seg;
}

/* The stub's FLAGS at its far jump: its last flag-setting instruction is SUB AX,10h (the
 * load segment to the PSP); the moves, MOV BX,0, CLI/STI and the jump after it set none
 * but IF (STI), and DF is clear from the relocations' CLD. The EXEC's other bits (IOPL,
 * NT, bit 1) are RT_EXEC_FLAGS'. A PSP whose low byte has even parity sets PF: the
 * measured 7206h against the EXEC's 7202h. */
static uint16_t exepack_flags(uint16_t psp_seg)
{
    uint16_t load = psp_seg + 0x10, f = (RT_EXEC_FLAGS & ~0x0cd5) | 0x0200, p = 1;
    for (uint8_t b = (uint8_t)psp_seg; b; b &= (uint8_t)(b - 1)) {
        p ^= 1;
    }
    return f | (load < 0x10 ? 0x01 : 0) | (p ? 0x04 : 0) | ((load ^ 0x10 ^ psp_seg) & 0x10) |
           (psp_seg ? 0 : 0x40) | (psp_seg & 0x8000 ? 0x80 : 0) |
           ((load ^ 0x10) & (load ^ psp_seg) & 0x8000 ? 0x800 : 0);
}
#endif

/* EXEC of the port's executable at PSP + 10h (the reference load segment). */
static void exec_root(uint16_t psp_seg)
{
    uint8_t h[0x1c];
    uint16_t load = psp_seg + 0x10;
    int32_t f = plat_open(RT_PORT_EXE, 0);
    if (f < 0) {
        rt_stop(RT_PORT_EXE " not found", 0, 0);
    }
    fail_read(plat_read(f, h, sizeof h), sizeof h);
    RT_FILE_READ_HOOK(h, sizeof h);
#define HW(o) ((uint16_t)(h[o] | h[(o) + 1] << 8))
    if (HW(0) != 0x5a4d) {
        rt_stop(RT_PORT_EXE " is not MZ", HW(0), 0);
    }
#if RT_EXEC_WHOLE_PAGES
    /* DOSBox-X reads whole pages: the last-page count (1E0h) is not applied, so
     * the bytes after the load module up to the page's end are in RAM too (an
     * overlay header there, MEASURED in a port's lockstep) */
    uint32_t size = HW(4) * 512u - HW(8) * 16u;
#else
    uint32_t size = HW(4) * 512u - (HW(2) ? 512u - HW(2) : 0) - HW(8) * 16u;
#endif
#if RT_EXEC_BUFFERED
    uint8_t *image = rt_span_w(lin(load, 0), size);
    /* Each read of a file a platform has not cached may be an OS switch (WHDLoad): the
     * rest of the header (relocations included) and the image in one read when a buffer
     * for it is free, else the image whole and the relocations in blocks. */
    uint32_t head = HW(8) * 16u, relocs_at = HW(0x18), skip = head - sizeof h;
    uint8_t *rest = head >= relocs_at + HW(6) * 4u && relocs_at >= sizeof h ? plat_alloc(skip + size) : 0;
    if (rest) {
        fail_read(plat_read(f, rest, skip + size), (int32_t)(skip + size));
        RT_FILE_READ_HOOK(rest, skip + size);
        for (uint32_t k = 0; k < size; ++k) {
            image[k] = rest[skip + k];
        }
    } else {
        plat_seek(f, head, 0);
        fail_read(plat_read(f, image, size), (int32_t)size);
        RT_FILE_READ_HOOK(image, size);
        plat_seek(f, relocs_at, 0);
    }
    rt_span_order(image, size);
    enum { BLOCK = 64 };        /* relocations per read without the buffer */
    RT_ALIGNED static uint8_t relocs[BLOCK * 4];
    for (uint16_t k = 0; k < HW(6); ++k) {
        if (!rest && k % BLOCK == 0) {
            int32_t n = HW(6) - k < BLOCK ? HW(6) - k : BLOCK;
            fail_read(plat_read(f, relocs, (uint32_t)n * 4), n * 4);
            RT_FILE_READ_HOOK(relocs, (uint32_t)n * 4);
        }
        const uint8_t *r = rest ? rest + relocs_at - sizeof h + k * 4u : relocs + k % BLOCK * 4;
        uint32_t a = lin(load + (r[2] | r[3] << 8), r[0] | r[1] << 8);
        wr16(a, rd16(a) + load);
    }
    if (rest) {
        plat_free(rest);
    }
#else
    plat_seek(f, HW(8) * 16, 0);
    uint8_t *image = rt_span_w(lin(load, 0), size);
    fail_read(plat_read(f, image, size), (int32_t)size);
    RT_FILE_READ_HOOK(image, size);
    rt_span_order(image, size);
    plat_seek(f, HW(0x18), 0);
    for (uint16_t k = 0; k < HW(6); ++k) {
        uint8_t r[4];
        fail_read(plat_read(f, r, 4), 4);
        RT_FILE_READ_HOOK(r, 4);
        uint32_t a = lin(load + (r[2] | r[3] << 8), r[0] | r[1] << 8);
        wr16(a, rd16(a) + load);
    }
#endif
    plat_close(f);
    /* reference EXEC register state */
    rt_r.ax = 0; rt_r.bx = 0; rt_r.cx = 0x00ff; rt_r.dx = psp_seg;
    rt_r.si = HW(0x14); rt_r.di = HW(0x10); rt_r.bp = RT_EXEC_BP; rt_r.sp = HW(0x10);
    G_SS = load + HW(0x0e);
    G_ES = G_DS = psp_seg;
    rt_entry_cs = load + HW(0x16);
    rt_entry_ip = HW(0x14);
#undef HW
#if RT_EXEC_EXEPACK
    exepack(psp_seg);
#endif
}

#if defined(RT_BIOS_ROM_NOISE_SEED) && !defined(RT_SYNC)
/* The BIOS ROM segment F000h: a driver may sample its bytes, as a PC's ROM of the period
 * gave them code and data. Production fills it from a seeded xorshift32, the same bytes
 * every start; the BIOS bytes the runtime models (the configuration table, the model byte)
 * are written over it in rt_start. Sync builds keep zero: host lockstep loads the reference
 * machine's ROM. */
static void bios_rom_noise(void)
{
    uint32_t x = RT_BIOS_ROM_NOISE_SEED;
    for (uint32_t a = 0xf0000; a < 0x100000; ++a) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        wr8(a, (uint8_t)(x >> 24));
    }
}
#endif

void rt_start(uint8_t *mem)
{
    rt_guest = mem + RT_GUEST_BYTES - 1;
    for (uint32_t k = 1; k <= RT_STATE_BYTES; ++k) {
        rt_guest[k] = 0;
    }
    rt_fill(0, 0, RT_GUEST_BYTES);
#if defined(RT_BIOS_ROM_NOISE_SEED) && !defined(RT_SYNC)
    bios_rom_noise();
#endif
    for (uint32_t k = 0; k < sizeof vectors / sizeof vectors[0]; ++k) {
        wr16(vectors[k].vector * 4, vectors[k].off);
        wr16(vectors[k].vector * 4 + 2, vectors[k].seg);
    }
#if RT_EMS
    put_bytes(lin(RT_EMS_DRIVER_SEG, 0x0a), "EMMXXXX0", 8);  /* EMS driver name at INT 67h:000Ah */
#endif
#if RT_BIOS_DATA
    for (uint32_t k = 0; k < sizeof bda / sizeof bda[0]; ++k) {
        put_bytes(bda[k].at, bda[k].bytes, bda[k].n);
    }
#else
    wr8(0x449, 0x03);                             /* BIOS: text mode 3, 80 columns */
    wr16(0x44a, 80);
#endif
#if RT_BIOS_CONFIG
    put_bytes(lin(RT_BIOS_CONFIG_SEG, 0), config_table, sizeof config_table);
#endif
    uint16_t psp_seg = (uint16_t)load_segment - 0x10;
    mcb(RT_ENV_SEG - 1, 'M', psp_seg, RT_ENV_PARAS, RT_PORT_MCB_NAME);
    put_bytes(lin(RT_ENV_SEG, 0), environment, sizeof environment);
    mcb(psp_seg - 1, 'Z', psp_seg, RT_TOP_SEG - psp_seg, RT_PORT_MCB_NAME);
#ifdef RT_UMB_MCB_NAME
    mcb(RT_TOP_SEG, 'M', RT_UMB_MCB_OWNER, RT_UMB_MCB_PARAS, RT_UMB_MCB_NAME);  /* the link to upper memory */
#endif
    wr8(lin(RT_MEDIA_SEG, RT_MEDIA_OFF), RT_MEDIA_BYTE);   /* drive C: media descriptor */
#if RT_BIOS_CONFIG
    wr8(lin(0xf000, 0xfffe), RT_BIOS_MODEL);       /* the BIOS model byte */
#endif
    psp(psp_seg);
    rt_dos_init();
    rt_input_init();
#if RT_VIDEO_QUERIES
    rt_video_init();
#endif
    exec_root(psp_seg);
#if RT_EXEC_EXEPACK
    rt_set_flags_word(exepack_flags(psp_seg));
#else
    rt_set_flags_word(RT_EXEC_FLAGS);
#endif
}

/* FLAGS bit 2 (PF) | bit 1 per byte value: even parity */
#define P2(n) n, n ^ 4, n ^ 4, n
#define P4(n) P2(n), P2(n ^ 4), P2(n ^ 4), P2(n)
#define P6(n) P4(n), P4(n ^ 4), P4(n ^ 4), P4(n)
static const uint8_t parity_flags[256] = {P6(6), P6(2), P6(2), P6(6)};
#undef P2
#undef P4
#undef P6

/* FLAGS CF, OF, ZF, SF per CCR image (C, V, Z, N) */
static const uint16_t ccr_flags[16] = {
    0x000, 0x001, 0x800, 0x801, 0x040, 0x041, 0x840, 0x841,
    0x080, 0x081, 0x880, 0x881, 0x0c0, 0x0c1, 0x8c0, 0x8c1,
};

uint16_t rt_flags_word(void)
{
    uint16_t f = ccr_flags[G_CCR & 15] | parity_flags[G_PF] | (G_AF & 0x10) |
                 (G_TF ? 0x100 : 0) | (G_IF ? 0x200 : 0) | (G_DF ? 0x400 : 0);
    return f | (G_FX & 0xf000);
}

void rt_set_flags_word(uint16_t f)
{
    if (f & 0x100) {
        rt_stop("trap flag set in FLAGS image", f, 0);
    }
    G_CCR = (f & 0x01 ? CCR_C : 0) | (f & 0x800 ? 2 : 0) | (f & 0x40 ? CCR_Z : 0) |
            (f & 0x80 ? 8 : 0);
    G_PF = f & 0x04 ? 0 : 1;
    G_AF = (uint8_t)(f & 0x10);
    G_TF = (f & 0x100) != 0;
    G_IF = (f & 0x200) != 0;
    G_DF = (f & 0x400) != 0;
    G_FX = f & 0xf000;
    if (G_IF && rt_irq_pending) {
        *(volatile uint8_t *)&G_IRQ = 1;
    }
}

/* The CPU's interrupt frame below SS:SP (IP, CS, FLAGS), SP unchanged for a
 * machine service; returns the frame's SP. */
static uint16_t push_frame(uint16_t cs, uint16_t ip)
{
    uint16_t sp = rt_r.sp;
#if RT_PUSH_FRAME_SPAN
    if (sp >= 6) {      /* no wrap: one span, CS:IP as one long (rd32's order) */
        uint32_t a = lin(G_SS, (uint16_t)(sp - 6));
        rt_frame(a, 6);
        rt_wrote(a, 6);
        RT_PUT16(rt_guest - a - 5, rt_flags_word());
        RT_PUT32(rt_guest - a - 3, (uint32_t)cs << 16 | ip);
        return (uint16_t)(sp - 6);
    }
#endif
    wr16(lin(G_SS, (uint16_t)(sp - 2)), rt_flags_word());
    wr16(lin(G_SS, (uint16_t)(sp - 4)), cs);
    wr16(lin(G_SS, (uint16_t)(sp - 6)), ip);
    return (uint16_t)(sp - 6);
}

#if RT_GUEST_VECTOR_TOP
/* Vector target inside the program's memory, from its PSP to the top of DOS memory (blocks
 * it allocates, a driver it loads there, included): the guest owns it. */
static int guest_vector(uint8_t vector)
{
    uint32_t t = lin(rd16(vector * 4 + 2), rd16(vector * 4));
    return t >= lin(rt_psp(), 0) && t < lin(RT_TOP_SEG, 0);
}
#else
/* Vector target inside the program's memory: the guest owns it. */
static int guest_vector(uint8_t vector)
{
    uint32_t t = lin(rd16(vector * 4 + 2), rd16(vector * 4));
    uint32_t lo = lin(rt_psp(), 0);
    return t >= lo && t < lin(rd16(lo + 2), 0);
}
#endif

void *rt_lookup(uint32_t cs, uint32_t ip, uint32_t far);

/* Returns 0 when serviced, else CS << 16 | IP of the frame pushed for the
 * guest handler at rt_deliver_cs:rt_deliver_ip (entry rt_deliver_code). */
static uint32_t deliver(uint8_t vector, uint16_t cs, uint16_t ip)
{
    rt_r.sp = push_frame(cs, ip);
    G_IF = 0;
    G_TF = 0;
    rt_deliver_ip = rd16(vector * 4);
    rt_deliver_cs = rd16(vector * 4 + 2);
    rt_deliver_code = rt_lookup(rt_deliver_cs, rt_deliver_ip, 1);
    return (uint32_t)cs << 16 | ip;
}

int rt_guest_vector(uint8_t vector)
{
    return guest_vector(vector);
}

/* -- the BIOS INT 09h's INT 15h (input.c bios_int09, rt_entry.s rt_key_hook) -- */

#if RT_KEY_INT15
uint16_t rt_hook_cs, rt_hook_ip;
uint8_t rt_hook_al, rt_hook_cf;
#define BIOS_SEG 0xf000

/* On the interrupted stack as the reference's: the IRQ frame, the stub's push
 * ax, then the INT 15h frame with IF and TF clear and CF set; AH = 4Fh, AL the
 * scan code. Returns the frame's CS:IP. */
uint32_t rt_key_hook_enter(void)
{
    rt_r.sp = push_frame(rt_hook_cs, rt_hook_ip);
    G_IF = 0;
    G_TF = 0;
    rt_r.sp = (uint16_t)(rt_r.sp - 2);
    wr16(lin(G_SS, rt_r.sp), rt_r.ax);
    rt_r.ax = (uint16_t)(0x4f00 | rt_hook_al);
    G_CCR |= CCR_C;
    rt_irq0_running = 1;
    rt_key_hook_running = 1;
    return deliver(0x15, BIOS_SEG, RT_BIOS_INT09_INT15);
}

void rt_key_hook_leave(void)
{
    rt_hook_al = (uint8_t)rt_r.ax;
    rt_hook_cf = G_CCR & CCR_C;
    rt_irq0_running = 0;
    rt_key_hook_running = 0;
}

/* jmp far to the BIOS INT 15h (a guest intercept chaining): AH=4Fh sets CF in
 * the frame's flags (DOSBox-X CALLBACK_SCF), then IRET; returns CS << 16 | IP
 * popped. */
uint32_t rt_bios_int15_c(void)
{
    uint32_t sp = lin(G_SS, rt_r.sp);
    uint16_t ip = rd16(sp), cs = rd16(sp + 2);
    if (AH(rt_r.ax) != 0x4f) {
        rt_unsupported("system function through the BIOS INT 15h entry", 0x15, cs, ip);
    }
    wr16(sp + 4, rd16(sp + 4) | 1);
    rt_set_flags_word(rd16(sp + 4));
    rt_r.sp = (uint16_t)(rt_r.sp + 6);
    return (uint32_t)cs << 16 | ip;
}
#endif

#if RT_BENCH
static void bench_service(void);
#define BENCH_RUNS rt_bench
#else
#define BENCH_RUNS 0
#endif

#if RT_BIOS_CONFIG
static void int15(uint16_t cs, uint16_t ip);
#endif
#if RT_INT1A_TICKS
static void int1a(uint16_t cs, uint16_t ip);
#endif

uint32_t rt_int_c(uint32_t d6, uint32_t ip)
{
    uint8_t vector = (uint8_t)d6;
    uint16_t cs = (uint16_t)(d6 >> 16);
    if (guest_vector(vector)) {
        return deliver(vector, cs, (uint16_t)ip);
    }
#if !defined(RT_SYNC) && RT_KEY_DRAIN_FIRST
    /* Production: no keyboard interrupt; the keys typed since the last
     * service with IF set (no handler running) are taken at its INT, as INT
     * 09h would have taken them (with the game's INT 15h intercept). */
    if (G_IF && !rt_irq0_running) {
#if RT_KEY_INT15
        rt_keyboard_drain(cs, (uint16_t)ip);
#else
        rt_keyboard_drain();
#endif
    }
#endif
    push_frame(cs, (uint16_t)ip);
#if RT_BENCH
    if (rt_bench) {
        bench_service();
    }
#endif
#if !defined(RT_SYNC) && !RT_KEY_DRAIN_FIRST
    /* Production: no keyboard interrupt; the BIOS takes the keys typed since
     * the last service with IF set, as its INT 09h would have. */
    if (G_IF) {
#if RT_KEY_INT15
        rt_keyboard_drain(cs, (uint16_t)ip);
#else
        rt_keyboard_drain();
#endif
    }
#endif
    switch (vector) {
#if RT_INT20_EXIT
    case 0x20:
        /* INT 20h: terminate, as INT 21h AX=4C00h */
        rt_log_hex(RT_PORT_TAG "_EXIT", 0);
        plat_exit(0);
#endif
#if RT_INT02_IRET
    case 0x02:
        /* INT 02h: the vector is DOS's IRET, returning two instructions on with every
         * register unchanged. */
        break;
#endif
    case 0x10: rt_int10(); break;
    case 0x21: rt_int21(cs, (uint16_t)ip); break;
    case 0x16: rt_int16(); break;
#if RT_BIOS_CONFIG
    case 0x15: int15(cs, (uint16_t)ip); break;
#endif
#if RT_INT1A_TICKS
    case 0x1a: int1a(cs, (uint16_t)ip); break;
#endif
    case 0x33: rt_int33(); break;
#if RT_EMS
    case 0x67: rt_int67(); break;
#endif
    default: rt_unsupported("interrupt", vector, cs, (uint16_t)ip);
    }
#if RT_EMS && !RT_EMS_MAP_COPY
    rt_ems_segments();      /* a service may have left ES, DS or SS at the frame */
#endif
    return 0;
}

#if RT_INT67_FAST
/* INT 67h while vector 67h is the reference's driver (no guest handler) and no frame bench
 * runs: rt_entry.s rt_int's short path. rt_int_c's service without the owner lookup, and
 * DS's and SS's pages (rt_ems_segments) only when one may address the frame: rt_int67
 * changes no segment, and its maps expose the pages DS and SS meet (map_slot). Returns 0
 * when the service changed no guest register but AX, BX and DX (rt_entry.s then reloads
 * only AX-BX), 1 after keyboard interrupts ran at the INT (all of them reloaded). */
uint32_t rt_int67_c(uint32_t d6, uint32_t ip)
{
    uint16_t cs = (uint16_t)(d6 >> 16);
    uint32_t full = 0;
#ifndef RT_SYNC
    if (G_IF && !rt_irq0_running) {     /* as rt_int_c */
        full = rt_keyboard_drain(cs, (uint16_t)ip) != 0;
    }
#endif
    push_frame(cs, (uint16_t)ip);
    rt_int67();
    if (G_DS > 0xd000 || G_SS > 0xd000) {
        rt_ems_segments();
    }
    return full;
}
#endif

/* -- timer ------------------------------------------------------------ */

/* Hardware interrupts posted by the platform (vector 08h tick, 09h key make,
 * 89h key break), taken in order at poll points while the guest has IF set. */
RT_ALIGNED volatile uint8_t rt_irq_ring[RT_IRQ_RING];
#if RT_IRQ_COUNTED
RT_ALIGNED volatile uint16_t rt_irq_more[RT_IRQ_RING];    /* runtime.h: ticks counted onto an 08h entry */
RT_ALIGNED volatile uint32_t rt_irq_counted;               /* ticks counted onto an entry (fixtures) */
#endif
volatile uint8_t rt_irq_tail;
volatile uint8_t rt_irq_pending;
static uint8_t irq_head;
#if RT_DSP_CARD
volatile uint8_t rt_irq7_tail;      /* runtime.h: IRQ 7 posts */
static uint8_t irq7_head;           /* IRQ 7 takes */

/* Something posted the guest can take: in the ring, or IRQ 7 unmasked (a
 * masked one stays latched, runtime.h rt_irq7_ack). */
static int irq_posted(void)
{
    return irq_head != rt_irq_tail || (irq7_head != rt_irq7_tail && !rt_pic_masked(7));
}
#define IRQ_POSTED() irq_posted()
#else
#define IRQ_POSTED() (irq_head != rt_irq_tail)
#endif
#if RT_IRQ_COUNTED
#if !RT_IRQ_POST_RAISES
RT_ALIGNED static const char *irq_stop_what;   /* a stop raised inside rt_irq_interrupt or a post */
RT_ALIGNED static uint32_t irq_stop_a, irq_stop_b;
#endif


/* The oldest posted vector, taken: a tick entry with ticks counted onto it
 * gives one of them and stays (runtime.h rt_irq_more). Only the head entry is
 * read here, which rt_irq_post never counts onto. */
static uint8_t irq_take(void)
{
    uint8_t slot = irq_head % RT_IRQ_RING;
    uint8_t vector = rt_irq_ring[slot];
    if (vector == 8 && rt_irq_more[slot]) {
        --rt_irq_more[slot];
    } else {
        ++irq_head;
    }
    return vector;
}

/* rt_irq_post's body: counted onto the newest tick, a stop for a full ring, or appended
 * (the raising variant, RT_IRQ_POST_RAISES, is defined after rt_irq0_take). */
#define IRQ_POST_BODY(vector) do { \
    uint8_t last = (uint8_t)(rt_irq_tail - 1) % RT_IRQ_RING; \
    if (vector == 8 && (uint8_t)(rt_irq_tail - irq_head) >= 2 && rt_irq_ring[last] == 8 && \
            rt_irq_more[last] != 0xffff) { \
        ++rt_irq_more[last];        /* counted onto the newest tick, not yet the head */ \
        ++rt_irq_counted; \
    } else if ((uint8_t)(rt_irq_tail - irq_head) >= RT_IRQ_RING) { \
        if (!irq_stop_what) {       /* raised by rt_irq_c at the next poll */ \
            irq_stop_what = "hardware interrupt posted to a full ring (vector, head)"; \
            irq_stop_a = vector; \
            irq_stop_b = irq_head; \
        } \
    } else { \
        rt_irq_more[rt_irq_tail % RT_IRQ_RING] = 0; \
        rt_irq_ring[rt_irq_tail % RT_IRQ_RING] = vector; \
        ++rt_irq_tail; \
    } \
} while (0)

#if !RT_IRQ_POST_RAISES
void rt_irq_post(uint8_t vector)
{
    IRQ_POST_BODY(vector);
}
#endif
#else
#define irq_take() rt_irq_ring[irq_head++ % RT_IRQ_RING]
#endif

#if RT_DSP_CARD
/* 22Eh read: a raised IRQ 7 not yet taken is lowered, and the DSP state it
 * would have cleared at its delivery is cleared (rt_irq_c). */
void rt_irq7_ack(void)
{
    uint8_t tail = rt_irq7_tail;
    while (irq7_head != tail) {
        ++irq7_head;
        if (rt_sb_f2) {
            rt_sb_f2 = 0;
        } else if (rt_sb_playing) {
            --rt_sb_playing;
        }
    }
    rt_irq_pending = irq_posted();
}

/* 21h unmasks IRQ 7: a latched raise is taken at the next poll point. */
void rt_irq7_unmasked(void)
{
    if (irq7_head != rt_irq7_tail) {
        RT_RAISE_IRQ();
    }
}
#endif

#if RT_BENCH
/* -- frame bench (runtime.h) ------------------------------------------------ */

uint8_t rt_bench;
static uint16_t bench_share, bench_polls, bench_budget;
RT_ALIGNED static uint32_t bench_point;        /* CS << 16 | IP of the watched poll point */
RT_ALIGNED static uint32_t bench_due;          /* ticks not yet in the ring */
static uint8_t bench_watching;

/* Due ticks into the ring as far as it has room (rt_irq_c tops it up). */
static void bench_post(void)
{
    if (!bench_due) {
        return;
    }
    while (bench_due && (uint8_t)(rt_irq_tail - irq_head) < RT_IRQ_RING) {
#if RT_IRQ_COUNTED
        rt_irq_more[rt_irq_tail % RT_IRQ_RING] = 0;   /* the bench appends, never counts */
#endif
        rt_irq_ring[rt_irq_tail % RT_IRQ_RING] = 8;
        ++rt_irq_tail;
        --bench_due;
    }
    RT_RAISE_IRQ();
}

static void bench_ticks(uint32_t n)
{
    bench_due += n;
    bench_post();
}

/* Every poll point calls rt_irq_c while the spin watch runs (rt_irq_pending
 * stays set). */
void rt_bench_watch(void)
{
    bench_watching = 1;
    bench_budget = RT_BENCH_WATCH;
    bench_point = 0;
    bench_polls = 0;
    RT_RAISE_IRQ();
}

/* rt_int_c: a runtime service ran. */
static void bench_service(void)
{
    bench_share += RT_BENCH_FRAME_TICKS;
    bench_ticks(bench_share / RT_BENCH_FRAME_SERVICES);
    bench_share %= RT_BENCH_FRAME_SERVICES;
    rt_bench_watch();
}

/* A loop-head poll visit with IF set (other sync points do not count: a loop
 * may hold several): consecutive visits to one poll point are
 * counted; a spin ticks every RT_BENCH_POLLS of them, leaving it ends the
 * watch, other visits use up its budget. */
static void bench_poll(uint32_t at)
{
    if (at != bench_point) {
        if (bench_polls >= RT_BENCH_SPIN) {
            bench_watching = 0;
            return;
        }
        bench_point = at;
        bench_polls = 0;
    }
    if (++bench_polls == RT_BENCH_POLLS) {
        bench_polls = 0;
        bench_ticks(1);
    } else if (bench_polls < RT_BENCH_SPIN && !--bench_budget) {
        bench_watching = 0;
    }
}
#define IRQ_WAITING() (IRQ_POSTED() || bench_watching)
#else
#define IRQ_WAITING() IRQ_POSTED()
#endif

#define BIOS_TICKS 0x46c
#define BIOS_MIDNIGHT 0x470

/* The reference BIOS handler: tick count with midnight wrap (INT 1Ch and EOI
 * have no effect here: the vector is the BIOS IRET, the PIC is not modelled). */
static void bios_tick(void)
{
    uint32_t t = rd32(BIOS_TICKS);
    if (++t >= 0x1800b0) {
        wr8(BIOS_MIDNIGHT, rd8(BIOS_MIDNIGHT) + 1);
        t = 0;
    }
    wr32(BIOS_TICKS, t);
}

#if RT_BIOS_CONFIG
/* INT 15h AH=C0h: the configuration table at ES:BX. */
static void int15(uint16_t cs, uint16_t ip)
{
    if (AH(rt_r.ax) != 0xc0) {
        rt_unsupported("system function", 0x15, cs, ip);
    }
    rt_r.ax = 0;    /* AH=0: supported; DOSBox-X clears AL too */
    rt_r.bx = 0;
    G_ES = RT_BIOS_CONFIG_SEG;
    set_cf(0);
}
#endif

#if RT_INT1A_TICKS
/* INT 1Ah AH=00h: the BIOS tick count in CX:DX, AL the midnight flag, which
 * the read clears. */
static void int1a(uint16_t cs, uint16_t ip)
{
    if (AH(rt_r.ax) != 0x00) {
        rt_unsupported("time-of-day function", 0x1a, cs, ip);
    }
    uint32_t t = rd32(BIOS_TICKS);
    rt_r.cx = (uint16_t)(t >> 16);
    rt_r.dx = (uint16_t)t;
    SET_AL(rt_r.ax, rd8(BIOS_MIDNIGHT));
    wr8(BIOS_MIDNIGHT, 0);
}
#endif

/* IRQ0's handler runs (rt_irq_async / rt_irq_interrupt entry to
 * rt_irq0_leave): the PIC holds IRQ0 and the lower IRQ1 in service until its
 * EOI, so nothing posted is taken, even when a handler sets IF before its EOI;
 * the single rt_irq_saved could not hold a nested entry. Held to the handler's
 * return: an EOI precedes the IRET by register pops. */
volatile uint8_t rt_irq0_running;
#if RT_KEY_INT15
/* The keyboard intercept runs (rt_key_hook): as a hardware interrupt's handler
 * (rt_irq0_running) but on the interrupted stack, not IRQ0's private one. */
volatile uint8_t rt_key_hook_running;
#endif
/* Runtime services in progress (rt_entry.s entries); rt_opl_pair: the main
 * thread wrote the OPL index and not yet the data; rt_irq_hold: a generated
 * instruction that meets handler-written memory in more than one 68k access
 * runs (the translator's interrupt-footprint proof: an x86 instruction is never
 * interrupted). Each holds the platform's tick pending. */
#if RT_IRQ_HOLD
volatile uint8_t rt_irq_mask, rt_opl_pair, rt_irq_hold;
#define IRQ_HOLD rt_irq_hold
#else
volatile uint8_t rt_irq_mask, rt_opl_pair;
#define IRQ_HOLD 0
#endif
volatile uint8_t rt_irq_interrupting;    /* inside rt_irq_interrupt (rt_stop) */
/* IRQ0 deliveries: guest handler runs (both entries) and BIOS ticks, for
 * fixtures comparing them with the ticks the platform posted or ran. */
RT_ALIGNED volatile uint32_t rt_irq0_runs, rt_irq0_bios;
#if !RT_IRQ_COUNTED || RT_IRQ_POST_RAISES
RT_ALIGNED static const char *irq_stop_what;   /* a stop raised inside rt_irq_interrupt */
RT_ALIGNED static uint32_t irq_stop_a, irq_stop_b;
#endif

/* G_IRQ and rt_irq_pending from what is left: cleared before the ring is
 * read (a post in between raises both again); with IF = 0 nothing is taken,
 * so G_IRQ waits for IF. */
static void irq_settle(void)
{
    volatile uint8_t *irq = &G_IRQ;
    *irq = 0;
    rt_irq_pending = 0;
    if (IRQ_WAITING()) {
        rt_irq_pending = 1;
        *irq = G_IF && !rt_irq0_running;
    }
    if (rt_present_due == 1) {      /* a vertical blank since rt_irq_c's check */
        RT_RAISE_IRQ();
    }
}

#if RT_ASYNC_HANDLER_TABLE
static int async_handler(void);
#define ASYNC_HANDLER() async_handler()
#define IRQ0_HANDLER() async_handler()
#else
#define ASYNC_HANDLER() 1
#define IRQ0_HANDLER() guest_vector(8)
#endif

/* Posted interrupts in order until one runs a guest handler or none is
 * left. IRQ0 with a guest handler returns 1 (rt_entry.s rt_irq_async runs it
 * on the private stack, the interrupted state restored after it); another
 * returns as rt_int_c does, the flags settled with its IF = 0: the handler's
 * IRET re-arms G_IRQ when more are posted, and the glue polls again. */
uint32_t rt_irq_c(uint32_t d6, uint32_t ip)
{
    uint16_t cs = (uint16_t)(d6 >> 16);
    if (irq_stop_what) {
        rt_stop(irq_stop_what, irq_stop_a, irq_stop_b);
    }
    if (rt_present_due == 1) {
        rt_video_poll_refresh();
    }
#if RT_BENCH
    if (bench_watching && G_IF && (d6 & 1)) {   /* a loop head (the poll stub's bit 0) */
        bench_poll((d6 & 0xffff0000) | (uint16_t)ip);
    }
#endif
    while (G_IF && !rt_irq0_running && IRQ_POSTED()) {
#if RT_IRQ1_GUEST
        /* a key for the program's INT 09h waits, with what was posted after it, while 60h
         * holds an unread byte (rt_kbc_full): delivered at a poll after the read */
        if (irq_head != rt_irq_tail && (rt_irq_ring[irq_head % RT_IRQ_RING] & 0x7f) == 9 &&
                guest_vector(0x09) && rt_kbc_full()) {
            break;
        }
#endif
#if RT_DSP_CARD
        uint8_t irq = 0x0f;         /* IRQ 7 after the ring (runtime.h) */
        if (irq_head != rt_irq_tail) {
            irq = irq_take();
        } else {
            ++irq7_head;
        }
#else
        uint8_t irq = irq_take();
#endif
#if RT_BENCH
        if (bench_due) {
            bench_post();
        }
#endif
        uint8_t vector = irq & 0x7f;
#if RT_DSP_CARD
        if (vector == 0x0f) {       /* IRQ 7: DSP F2h, or a block ended (platform.h plat_sb_block) */
            if (rt_pic_masked(7)) { /* irq_posted holds a masked IRQ 7 back */
                rt_stop("IRQ 7 taken while the PIC masks it (CS, IP)", cs, ip);
            }
            if (rt_sb_f2) {
                rt_sb_f2 = 0;
            } else if (rt_sb_playing) {
                --rt_sb_playing;
            } else {
                rt_stop("IRQ 7 without a DSP block playing (CS, IP)", cs, ip);
            }
        }
#elif RT_DEV_DSP
        if (vector == 0x0f) {       /* IRQ 7: the DSP block ended (platform.h plat_sb_block) */
            if (!rt_sb_playing) {
                rt_stop("IRQ 7 without a DSP block playing (CS, IP)", cs, ip);
            }
#if RT_DSP_OWED
            if (rt_pic_masked(7)) {
                rt_stop("IRQ 7 taken while the PIC masks it (CS, IP)", cs, ip);
            }
            --rt_sb_playing;
#else
            rt_sb_playing = 0;
#endif
        }
#endif
        /* with RT_ASYNC_HANDLER_TABLE only the proved handler runs on the private stack
         * with the interrupted state restored; another is delivered like any guest vector */
        if (vector == 8 && guest_vector(vector) && ASYNC_HANDLER()) {
            irq_settle();
            return 1;               /* rt_irq_async */
        }
        if (guest_vector(vector)) {
#if RT_IRQ1_GUEST
            if (vector == 9) {
                rt_keyboard_latch(cs, (uint16_t)ip);   /* the handler reads 60h */
            }
#endif
#if RT_ASYNC_HANDLER_TABLE
            if (vector == 8) {
                ++rt_irq0_runs;     /* another handler's tick: an IRQ0 delivery all the same */
            }
#endif
            uint32_t frame = deliver(vector, cs, (uint16_t)ip);
            irq_settle();
            return frame;
        }
        if (vector == 9) {
#if RT_KEY_INT15
            rt_keyboard_irq(cs, (uint16_t)ip);  /* BIOS INT 09h: the next keyboard event */
#else
            rt_keyboard_irq();                  /* BIOS INT 09h: the next keyboard event */
#endif
            continue;
        }
        /* DOSBox-X's external IRQ12 handler drains its mouse event queue.
         * The supported INT33 surface never shows the DOS driver cursor or
         * installs a callback; input state is already supplied by plat_mouse.
         * Guest-installed vectors were dispatched above. Keep the exact IVT
         * guard: an unknown external handler is still unsupported. */
        if (vector == 0x74 && rd16(0x74 * 4) == RT_BIOS_INT74_OFF &&
                rd16(0x74 * 4 + 2) == RT_BIOS_INT74_SEG) {
            continue;
        }
        if (vector != 8 || rd16(8 * 4) != RT_BIOS_INT08_OFF || rd16(8 * 4 + 2) != RT_BIOS_INT08_SEG) {
            rt_unsupported("hardware interrupt vector outside the program and the BIOS",
                           vector, cs, (uint16_t)ip);
        }
        bios_tick();
        ++rt_irq0_bios;
    }
    irq_settle();
    return 0;
}

/* IRQ0 entry (rt_irq_async): G_SS:rt_r.sp is the private stack; the
 * frame with the sentinel CS:IP and the interrupted flags, IF and TF clear
 * (G_IRQ with them), the handler at rt_deliver_*. */
RT_ALIGNED uint8_t rt_irq_saved[RT_STATE_BYTES + sizeof(struct rt_regs)];

void rt_irq0_enter(void)
{
#if RT_EMS_MERGED_ALIASES
    rt_ems_cache_hold();
#elif RT_EMS_GUARDS
    rt_ems_irq_enter();
#endif
    deliver(8, RT_IRQ_SS, RT_IRQ_SP);
    G_IRQ = 0;
    rt_irq0_running = 1;
    ++rt_irq0_runs;
}

/* Asynchronous IRQ0: may the platform tick's interrupt run IRQ0's guest handler at
 * once? IF set, no handler running, no runtime service or OPL index/data pair
 * of the main thread in progress, nothing posted before it, and a guest
 * vector; else the tick is posted for the next poll. */
#if RT_ASYNC_HANDLER_TABLE
/* The platform's interrupt runs only the INT 08h handler the translator's footprint proof
 * covers (the generated program's irq0_async_handler): it gives the handler rt_r, not the
 * interrupted registers, which that handler never reads. Ticks for another guest handler
 * wait for a poll point, which runs it on the live registers. */
static int async_handler(void)
{
    return rd16(8 * 4) == irq0_async_handler[1] && rd16(8 * 4 + 2) == irq0_async_handler[0];
}
#endif

int rt_irq0_ready(void)
{
    return G_IF && !rt_irq0_running && !rt_irq_mask && !rt_opl_pair && !IRQ_HOLD &&
           irq_head == rt_irq_tail && !BENCH_RUNS && IRQ0_HANDLER();
}

#if RT_IRQ0_BIOS_TICK
/* Production: with IVT 08h the reference BIOS's vector (the tick count only) the platform's
 * tick runs it at once under rt_irq0_ready's conditions, after the ticks posted before it:
 * ticks the BIOS would have counted are not left for a guest handler installed later (a
 * driver's calibration handler that counts them). 1: this tick ran as a BIOS tick; 0: it is
 * to be posted (or the vector is a guest's). */
int rt_irq0_bios_tick(void)
{
    if (!G_IF || rt_irq0_running || rt_irq_mask || rt_opl_pair || IRQ_HOLD || BENCH_RUNS ||
            rd16(8 * 4) != RT_BIOS_INT08_OFF || rd16(8 * 4 + 2) != RT_BIOS_INT08_SEG) {
        return 0;
    }
    while (irq_head != rt_irq_tail && rt_irq_ring[irq_head % RT_IRQ_RING] == 8) {
        irq_take();
        bios_tick();
        ++rt_irq0_bios;
    }
    rt_irq_pending = IRQ_POSTED();
    if (irq_head != rt_irq_tail) {
        return 0;
    }
    bios_tick();
    ++rt_irq0_bios;
    return 1;
}
#endif

/* Production (no poll checks): the platform's tick takes the oldest posted tick
 * when IRQ0 could run but for the posted ones. Only ticks are posted there
 * (keys drain at service entry), so the order is kept. */
int rt_irq0_take(void)
{
    if (!G_IF || rt_irq0_running || rt_irq_mask || rt_opl_pair || IRQ_HOLD || BENCH_RUNS ||
            !IRQ0_HANDLER() || irq_head == rt_irq_tail ||
            rt_irq_ring[irq_head % RT_IRQ_RING] != 8) {
        return 0;
    }
#if RT_IRQ_COUNTED
    irq_take();
#else
    ++irq_head;
#endif
    rt_irq_pending = IRQ_POSTED();
    return 1;
}

/* IRQ0 deliveries owed at a platform tick's entry, before it posts or runs: those run and the
 * ticks posted for a guest handler, not yet taken (with RT_IRQ_COUNTED the ticks counted onto
 * an entry too). A delivery that runs a tick or more after it was posted then counts as the
 * tick it was posted at (paula_out.h po_tick: its key-ons start on time). With the BIOS's own
 * vector the posted ticks are the BIOS's: rt_irq0_runs alone. */
uint32_t rt_irq0_owed(void)
{
    uint32_t n = rt_irq0_runs;
    uint8_t i;
    if (!guest_vector(8)) {
        return n;
    }
    for (i = irq_head; i != rt_irq_tail; ++i) {
        uint8_t slot = i % RT_IRQ_RING;
        if (rt_irq_ring[slot] == 8) {
#if RT_IRQ_COUNTED
            n += 1u + rt_irq_more[slot];
#else
            ++n;
#endif
        }
    }
    return n;
}

#if RT_IRQ_COUNTED && RT_IRQ_POST_RAISES
void rt_irq_post(uint8_t vector)
{
    IRQ_POST_BODY(vector);
    RT_RAISE_IRQ();
}
#endif

#if RT_DEV_DSP && !RT_DSP_CARD
/* Production IRQ 7 (the DSP block ended, platform.h plat_sb_block): the
 * platform's block timer runs INT 0Fh's guest handler as IRQ0's, through
 * rt_irq7_interrupt on the private stack, when IRQ0 could run with nothing
 * posted before it (the order kept); else the timer tries again. The handlers
 * must be in the translator's interrupt-footprint proof, which bounds what they
 * read of the interrupted state. */
RT_ALIGNED volatile uint32_t rt_irq7_runs;
#if RT_DSP_OWED
volatile uint8_t rt_irq7_line;

int rt_irq7_ready(void)
{
    return rt_irq7_line && rt_sb_playing && !rt_pic_masked(7) && G_IF && !rt_irq0_running && !rt_irq_mask && !rt_opl_pair &&
           !IRQ_HOLD && irq_head == rt_irq_tail && !BENCH_RUNS && guest_vector(0x0f);
}
#else
int rt_irq7_ready(void)
{
    return rt_sb_playing && G_IF && !rt_irq0_running && !rt_irq_mask && !rt_opl_pair &&
           !IRQ_HOLD && irq_head == rt_irq_tail && !BENCH_RUNS && guest_vector(0x0f);
}
#endif

void rt_irq7_enter(void)
{
#if RT_DSP_OWED
    rt_irq7_line = 0;
    --rt_sb_playing;            /* rt_irq7_ready: at least one owed */
#else
    rt_sb_playing = 0;
#endif
#if RT_EMS_GUARDS
    rt_ems_irq_enter();
#endif
    deliver(0x0f, RT_IRQ_SS, RT_IRQ_SP);
    G_IRQ = 0;
    rt_irq0_running = 1;
    ++rt_irq7_runs;
}
#endif

#if RT_IRQ1_GUEST
/* Production IRQ 1 (the program's own INT 09h handler, which reads port 60h):
 * the platform's tick runs it as IRQ0's handler is (rt_irq1_interrupt), one
 * keyboard event per interrupt in the controller's output (rt_keyboard_latch,
 * as the sync builds' poll delivery), when IRQ0 could run with nothing posted
 * before it (the order kept), the PIC leaves IRQ 1 unmasked and 60h holds no
 * unread byte (ports.c rt_kbc_full: the LED command's FAh answer); else the
 * event waits for the next tick. The handler must be in the translator's
 * interrupt-footprint proof. */
RT_ALIGNED volatile uint32_t rt_irq1_runs;

int rt_irq1_ready(void)
{
    return rt_key_pending() && guest_vector(0x09) && !rt_pic_masked(1) && G_IF && !rt_irq0_running &&
           !rt_irq_mask && !rt_opl_pair && !IRQ_HOLD && irq_head == rt_irq_tail && !BENCH_RUNS &&
           !rt_kbc_full();
}

void rt_irq1_enter(void)
{
    rt_keyboard_latch(RT_IRQ_SS, RT_IRQ_SP);
    deliver(0x09, RT_IRQ_SS, RT_IRQ_SP);
    G_IRQ = 0;
    rt_irq0_running = 1;
    ++rt_irq1_runs;
}
#endif

/* After the restore: re-arm from what is posted (runtime.h). */
void rt_irq0_leave(void)
{
#if RT_EMS_MERGED_ALIASES
    /* the interrupted DS and SS are back with their pages live or guarded: the handler maps
     * no EMS page (rt_int67 stops), so nothing is copied in, and the guard's caches are the
     * interrupted code's again */
    rt_ems_cache_restore();
#elif RT_EMS_GUARDS
    rt_ems_irq_leave();     /* the interrupted DS and SS are back: their frame pages as they were */
#elif RT_EMS && !RT_EMS_MAP_COPY
    rt_ems_segments();      /* the interrupted ES, DS and SS are back; maps may have run */
#endif
    rt_irq0_running = 0;
    *(volatile uint8_t *)&G_IRQ = G_IF && rt_irq_pending;
}

/* jmp far to the BIOS INT 08h entry: the tick, then the handler's IRET from
 * SS:SP; returns CS << 16 | IP popped. */
uint32_t rt_bios_int08_c(void)
{
    bios_tick();
    uint32_t sp = lin(G_SS, rt_r.sp);
    uint16_t ip = rd16(sp), cs = rd16(sp + 2);
    rt_set_flags_word(rd16(sp + 4));
    rt_r.sp += 6;
    return (uint32_t)cs << 16 | ip;
}

uint32_t rt_fault_c(uint32_t d6, uint32_t ip)
{
    uint8_t vector = (uint8_t)d6;
    uint16_t cs = (uint16_t)(d6 >> 16);
    if (!guest_vector(vector)) {
        rt_unsupported("fault without a guest handler", vector, cs, (uint16_t)ip);
    }
    return deliver(vector, cs, (uint16_t)ip);
}

void rt_halt_c(uint32_t ip)
{
    rt_stop("HLT", ip, 0);
}

/* No single-step delivery: a TF the guest sets stops. */
void rt_trap_c(uint32_t ip)
{
    rt_stop("trap flag set by POPF/IRET at IP", ip, 0);
}

#if RT_OVERLAYS_PLINK
/* A row's overlay is resident: its overlay record's resident flag (the records
 * RT_OVERLAY_RECORD_BYTES each at overlay_table in the load module, the flag
 * RT_OVERLAY_RESIDENT(a) of the record at a: port.h; id 0: the root, drivers). */
static int resident(uint16_t overlay)
{
    if (!overlay) {
        return 1;
    }
    return RT_OVERLAY_RESIDENT(lin((uint16_t)load_segment, 0) + overlay_table +
                               RT_OVERLAY_RECORD_BYTES * (overlay - 1u));
}

/* First table row at or above each recent CS:IP (the table is constant, so
 * nothing invalidates it; residency is still read on every lookup). */
RT_ALIGNED static struct {
    uint32_t key, row1;     /* row1 = row + 1, 0 = empty */
} lookup_cache[64];

/* The resident row of a CS:IP: its overlays share the key, one of them in memory. */
void *rt_lookup(uint32_t cs, uint32_t ip, uint32_t far)
{
    if ((cs & 0xffff) == RT_BIOS_INT08_SEG && (ip & 0xffff) == RT_BIOS_INT08_OFF) {
        return rt_bios_int08;
    }
#if RT_KEY_INT15
    if ((cs & 0xffff) == BIOS_SEG && (ip & 0xffff) == RT_BIOS_INT15_OFF) {
        return rt_bios_int15;
    }
#endif
    uint32_t key = (cs & 0xffff) << 16 | (ip & 0xffff);
    uint32_t lo;
    uint32_t slot = (key ^ key >> 16) & 63;
    if (lookup_cache[slot].row1 && lookup_cache[slot].key == key) {
        lo = lookup_cache[slot].row1 - 1;
    } else {
        uint32_t hi = dispatch_count;
        lo = 0;
        while (lo < hi) {
            uint32_t mid = (lo + hi) / 2;
            const struct rt_dispatch_row *r = &dispatch_table[mid];
            if (((uint32_t)r->cs << 16 | r->ip) < key) {
                lo = mid + 1;
            } else {
                hi = mid;
            }
        }
        lookup_cache[slot].key = key;
        lookup_cache[slot].row1 = lo + 1;
    }
    for (; lo < dispatch_count; ++lo) {
        const struct rt_dispatch_row *r = &dispatch_table[lo];
        if (((uint32_t)r->cs << 16 | r->ip) != key) {
            break;
        }
        if (resident(r->overlay)) {
            if (far && !r->far) {
                rt_stop("dispatch: far transfer to a near-only entry at CS:IP", cs & 0xffff,
                        ip & 0xffff);
            }
            return r->code;
        }
    }
    rt_stop("dispatch: no translated entry at CS:IP", cs & 0xffff, ip & 0xffff);
}
#else
/* First table row at or above a CS:IP key (binary search). */
static uint32_t first_row(uint32_t key)
{
    uint32_t lo = 0, hi = dispatch_count;
    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2;
        const struct rt_dispatch_row *r = &dispatch_table[mid];
        if (((uint32_t)r->cs << 16 | r->ip) < key) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

/* The row of `key` with overlay id `overlay` (0: root, drivers, stub cells). */
static const struct rt_dispatch_row *find_row(uint32_t key, uint16_t overlay, uint32_t lo)
{
    for (; lo < dispatch_count; ++lo) {
        const struct rt_dispatch_row *r = &dispatch_table[lo];
        if (((uint32_t)r->cs << 16 | r->ip) != key) {
            break;
        }
        if (r->overlay == overlay) {
            return r;
        }
    }
    return 0;
}

/* First table row at or above each recent CS:IP (the table is constant, so
 * nothing invalidates it). */
RT_ALIGNED static struct {
    uint32_t key, row1;     /* row1 = row + 1, 0 = empty */
} lookup_cache[64];

/* Overlays (a stub-based overlay manager): overlay code has rows under its stub's segment
 * and its id; at run time it runs at a buffer segment, the word 10h of its stub (the
 * manager's own residency record, 0 when out). A CS no static row has is looked up there. */
static const struct rt_dispatch_row *overlay_row(uint32_t cs, uint32_t ip)
{
    for (uint32_t id = 1; id <= overlay_count; ++id) {
        uint16_t stub = overlay_stubs[id - 1];
        if (rd16(lin(stub, 0x10)) == (cs & 0xffff)) {
            uint32_t key = (uint32_t)stub << 16 | (ip & 0xffff);
            return find_row(key, (uint16_t)id, first_row(key));
        }
    }
    return 0;
}

void *rt_lookup(uint32_t cs, uint32_t ip, uint32_t far)
{
    if ((cs & 0xffff) == RT_BIOS_INT08_SEG && (ip & 0xffff) == RT_BIOS_INT08_OFF) {
        return rt_bios_int08;
    }
#if RT_KEY_INT15
    if ((cs & 0xffff) == BIOS_SEG && (ip & 0xffff) == RT_BIOS_INT15_OFF) {
        return rt_bios_int15;
    }
#endif
    uint32_t key = (cs & 0xffff) << 16 | (ip & 0xffff);
    uint32_t lo;
    uint32_t slot = (key ^ key >> 16) & 63;
    if (lookup_cache[slot].row1 && lookup_cache[slot].key == key) {
        lo = lookup_cache[slot].row1 - 1;
    } else {
        lo = first_row(key);
        lookup_cache[slot].key = key;
        lookup_cache[slot].row1 = lo + 1;
    }
    const struct rt_dispatch_row *r = find_row(key, 0, lo);
    if (!r) {
        r = overlay_row(cs, ip);
    }
    if (!r) {
        rt_stop("dispatch: no translated entry at CS:IP", cs & 0xffff, ip & 0xffff);
    }
    if (far && !r->far) {
        rt_stop("dispatch: far transfer to a near-only entry at CS:IP", cs & 0xffff,
                ip & 0xffff);
    }
    return r->code;
}
#endif

void rt_ret_mismatch_c(uint32_t ip, uint32_t cs)
{
    rt_stop("return site reached with IP/CS", ip & 0xffff, cs & 0xffff);
}

void rt_stop_unknown_c(uint32_t ip, uint32_t cs)
{
    rt_stop("transfer into untranslated code IP/CS", ip & 0xffff, cs & 0xffff);
}

/* -- log and stop ------------------------------------------------------------ */

static char *put_hex(char *p, uint32_t v, int digits)
{
    for (int k = digits - 1; k >= 0; --k) {
        *p++ = "0123456789abcdef"[(v >> (4 * k)) & 15];
    }
    return p;
}

static char *put_str(char *p, const char *s)
{
    while (*s) {
        *p++ = *s++;
    }
    return p;
}

void rt_log(const char *s)
{
    plat_log(s);
}

void rt_log_hex(const char *label, uint32_t v)
{
    char line[96], *p = put_str(line, label);
    *p++ = ' ';
    p = put_hex(p, v, 8);
    *p = 0;
    plat_log(line);
}

void rt_stop(const char *what, uint32_t a, uint32_t b)
{
    if (rt_irq_interrupting && !irq_stop_what) {
        /* No log or exit at interrupt level: the next poll raises it. */
        irq_stop_what = what;
        irq_stop_a = a;
        irq_stop_b = b;
        rt_irq_pending = 1;
        rt_irq_interrupting = 0;
        rt_irq_abort();
    }
    char line[160], *p = put_str(line, RT_PORT_TAG "_STOP ");
    p = put_str(p, what);
    *p++ = ' ';
    p = put_hex(p, a, 4);
    *p++ = ' ';
    p = put_hex(p, b, 4);
    *p = 0;
    plat_log(line);
    plat_exit(2);
}

void rt_unsupported(const char *what, uint16_t vector, uint16_t cs, uint16_t ip)
{
    char line[160], *p = put_str(line, RT_PORT_TAG "_STOP unsupported ");
    p = put_str(p, what);
    p = put_str(p, " int ");
    p = put_hex(p, vector, 2);
    p = put_str(p, " ax=");
    p = put_hex(p, rt_r.ax, 4);
    p = put_str(p, " at ");
    p = put_hex(p, cs, 4);
    *p++ = ':';
    p = put_hex(p, ip, 4);
    *p = 0;
    plat_log(line);
    plat_exit(2);
}

/* A port's call of generated guest code (the translator's guest-calls.csv entries,
 * gc_NAME) from C with rt_r and the state block current (a hook reached through
 * PORT_HLE_CALL_CODE): the entry runs on the guest registers rt_r holds, and rt_r and the
 * state block (flags, segments, IF) are back as they were after it; G_IRQ is re-armed
 * from what is posted, as after a handler (a tick posted meanwhile is not lost). The
 * callee's guest registers are dropped; its memory stores stay. Ticks run in the call as
 * in any generated code when the caller holds no rt_irq_mask. No resume is saved while
 * one runs (rt_guest_calls). */
volatile uint8_t rt_guest_calls;

#if !RT_EMS_GUARDS && !RT_EMS_MERGED_ALIASES
void rt_call_guest(void (*entry)(void))
{
    uint8_t state[RT_STATE_BYTES];
    struct rt_regs regs = rt_r;
    for (unsigned k = 0; k < RT_STATE_BYTES; ++k) {
        state[k] = rt_guest[1 + k];
    }
    ++rt_guest_calls;
    rt_call_guest_regs(entry);
    --rt_guest_calls;
    for (unsigned k = 0; k < RT_STATE_BYTES; ++k) {
        rt_guest[1 + k] = state[k];
    }
    rt_r = regs;
#if RT_EMS && !RT_EMS_MAP_COPY
    rt_ems_segments();      /* the caller's ES, DS and SS are back; maps may have run */
#endif
    *(volatile uint8_t *)&G_IRQ = G_IF && rt_irq_pending;
}
#endif

#ifdef RT_RESUME
/* The module's state for a resume (runtime.h rt_field_fn, snapshot.c): none while a handler,
 * a service or a guest call runs, a stop is pending or an IRQ 7 is posted. */
int rt_machine_fields(rt_field_fn *f, void *ctx, int saving)
{
    if (saving && irq_stop_what) {
        return RT_UNSAVED_STOP;
    }
    if (saving && (rt_irq0_running || rt_irq_mask || rt_irq_interrupting || rt_guest_calls)) {
        return RT_UNSAVED_HANDLER;
    }
#if RT_DSP_CARD
    if (saving && irq7_head != rt_irq7_tail) {
        return RT_UNSAVED_IRQ7;
    }
    if (!saving) {
        irq7_head = rt_irq7_tail;   /* none pending in a save */
    }
#endif
    f(ctx, "machine.r", &rt_r, sizeof rt_r);
    f(ctx, "machine.entry_cs", &rt_entry_cs, sizeof rt_entry_cs);
    f(ctx, "machine.entry_ip", &rt_entry_ip, sizeof rt_entry_ip);
    f(ctx, "machine.deliver_cs", &rt_deliver_cs, sizeof rt_deliver_cs);
    f(ctx, "machine.deliver_ip", &rt_deliver_ip, sizeof rt_deliver_ip);
    f(ctx, "machine.irq_ring", rt_irq_ring, sizeof rt_irq_ring);
#if RT_IRQ_COUNTED
    f(ctx, "machine.irq_more", (void *)rt_irq_more, sizeof rt_irq_more);
#endif
    f(ctx, "machine.irq_tail", &rt_irq_tail, sizeof rt_irq_tail);
    f(ctx, "machine.irq_head", &irq_head, sizeof irq_head);
    f(ctx, "machine.irq_pending", &rt_irq_pending, sizeof rt_irq_pending);
    f(ctx, "machine.opl_pair", &rt_opl_pair, sizeof rt_opl_pair);
    f(ctx, "machine.irq0_runs", &rt_irq0_runs, sizeof rt_irq0_runs);
    f(ctx, "machine.irq0_bios", &rt_irq0_bios, sizeof rt_irq0_bios);
    f(ctx, "machine.irq_saved", rt_irq_saved, sizeof rt_irq_saved);
#if RT_DEV_DSP && !RT_DSP_CARD
    f(ctx, "machine.irq7_runs", &rt_irq7_runs, sizeof rt_irq7_runs);
#if RT_DSP_OWED
    f(ctx, "machine.irq7_line", &rt_irq7_line, sizeof rt_irq7_line);
#endif
#endif
#if RT_IRQ1_GUEST
    f(ctx, "machine.irq1_runs", &rt_irq1_runs, sizeof rt_irq1_runs);
#endif
    return 0;
}
#endif
