/* Host unit tests of the canonical DOS runtime (share/dos-runtime), built by
 * scripts/test_dos_runtime.py with the host cc against the tree's modules and a port's
 * src/port/ (the example port's profile): `test_dos_runtime NAME` runs one test in the
 * current directory (the game directory of the platform below) and exits 0 when it holds.
 *
 * The platform here is a host one: files in the current directory, a scripted PIT count,
 * presents and palettes recorded. The generated program is absent: no dispatch rows, the
 * load segment fixed (LOAD), the BIOS entries of rt_entry.s stubbed. */
#include <dirent.h>
#include <fcntl.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "runtime.h"
#include "platform.h"
#include "fm_paula.h"

/* -- the generated program's symbols ---------------------------------------------------- */
#define LOAD 0x0851u     /* the environment MCB (RT_ENV_PARAS) then the PSP's at LOAD - 11h */
const uint32_t load_segment = LOAD;
/* The handlers' entries (IRQ0 at LOAD:0010h, INT 09h at LOAD:0020h), far, never run here. */
static char handler_code[2];
const struct rt_dispatch_row dispatch_table[] = {
    {LOAD, 0x0010, 0, 1, &handler_code[0]}, {LOAD, 0x0020, 0, 1, &handler_code[1]},
};
const uint32_t dispatch_count = sizeof dispatch_table / sizeof dispatch_table[0];
const uint32_t overlay_count = 0;
const uint16_t overlay_stubs[1];
const uint32_t smc_lo = 0xfffffu, smc_hi = 0;
void smc_expose(void) {}
void rt_bios_int08(void) {}
void rt_bios_int15(void) {}
void rt_key_hook(void) {}
void rt_irq_abort(void) { abort(); }

/* rt_entry.s's C side (machine.c), which no header declares */
uint32_t rt_int_c(uint32_t d6, uint32_t ip);
uint32_t rt_irq_c(uint32_t d6, uint32_t ip);
void rt_irq0_enter(void);
void rt_irq0_leave(void);
uint32_t rt_bios_int08_c(void);
void rt_video_publish(void);    /* rt_entry.s rt_vdrv_return (video.c) */
uint32_t rt_port_in(uint32_t port, uint32_t width);         /* ports.c */
void rt_port_out(uint32_t port, uint32_t value, uint32_t width);

/* -- failures and expected stops ----------------------------------------------------------- */
static jmp_buf stop_point;
static int expect_stop, stopped, exit_code;
static char last_log[256];

static void fail(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    printf("FAIL: ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
    exit(1);
}

#define CHECK(c) do { if (!(c)) fail("%s:%d: %s", __FILE__, __LINE__, #c); } while (0)
#define CHECK_EQ(a, b) do { unsigned long a_ = (unsigned long)(a), b_ = (unsigned long)(b); \
    if (a_ != b_) fail("%s:%d: %s = %lx, want %lx", __FILE__, __LINE__, #a, a_, b_); } while (0)
/* `stmt` must stop the runtime (rt_stop, rt_unsupported or an exit). */
#define STOPS(stmt) do { expect_stop = 1; stopped = 0; \
    if (!setjmp(stop_point)) { stmt; } \
    expect_stop = 0; if (!stopped) fail("%s:%d: %s did not stop", __FILE__, __LINE__, #stmt); } while (0)

/* -- the platform ------------------------------------------------------------------------ */
void *plat_alloc(uint32_t bytes) { return calloc(1, bytes); }
void plat_free(void *memory) { free(memory); }

int32_t plat_open(const char *path, int32_t mode)
{
    int fd = open(path, mode == 0 ? O_RDONLY : mode == 1 ? O_WRONLY : O_RDWR);
    return fd < 0 ? -1 : fd;
}
int32_t plat_create(const char *path)
{
    int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
    return fd < 0 ? -1 : fd;
}
int32_t plat_read(int32_t h, void *b, uint32_t n) { return (int32_t)read(h, b, n); }
int32_t plat_write(int32_t h, const void *b, uint32_t n) { return (int32_t)write(h, b, n); }
int32_t plat_delete(const char *path) { return unlink(path); }
int32_t plat_seek(int32_t h, int32_t off, int32_t whence)
{
    return (int32_t)lseek(h, off, whence == 0 ? SEEK_SET : whence == 1 ? SEEK_CUR : SEEK_END);
}
void plat_close(int32_t h) { close(h); }
uint32_t plat_calendar_date(void) { return 1993u << 16 | 6u << 8 | 15u; }
void plat_file_stamp(int32_t h, uint32_t t, uint32_t d) { (void)h; (void)t; (void)d; }
int32_t plat_dir_names(const char *dir, char *buffer, uint32_t size)
{
    DIR *d = opendir(*dir ? dir : ".");
    if (!d) {
        return 0;
    }
    uint32_t need = 0;
    for (struct dirent *e; (e = readdir(d)) != 0;) {
        size_t n = strlen(e->d_name) + 1;
        if (e->d_name[0] == '.' || n > 13) {
            continue;
        }
        if (need + n <= size) {
            memcpy(buffer + need, e->d_name, n);
        }
        need += (uint32_t)n;
    }
    closedir(d);
    return (int32_t)need;
}
int32_t plat_file_info(const char *path, struct plat_file_info *info)
{
    struct stat st;
    if (stat(path, &st)) {
        return -1;
    }
    info->size = S_ISDIR(st.st_mode) ? 0 : (uint32_t)st.st_size;
    info->dos_time = 0;
    info->dos_date = 0x21;
    info->attr = S_ISDIR(st.st_mode) ? 0x10 : 0x20;
    return 0;
}
static uint32_t timer_divisor;
void plat_timer_rate(uint32_t divisor) { timer_divisor = divisor; }
static uint16_t pit_now[3];
uint16_t plat_pit_count(uint32_t ch) { return pit_now[ch]; }
uint8_t plat_vga_status(void) { return 0; }
uint8_t plat_dsp_status(uint32_t port, uint32_t value) { (void)port; return (uint8_t)value; }
void plat_sb_block(uint32_t linear, uint32_t length, uint32_t rate) { (void)linear; (void)length; (void)rate; }
void plat_sb_halt(void) {}
static uint32_t tick_reads[8], tick_count;
void plat_joystick_tick(uint32_t read)
{
    if (tick_count < 8) {
        tick_reads[tick_count++] = read;
    }
    rt_irq_post(8);
    RT_RAISE_IRQ();
    rt_joystick_tick_read = 0;
}
uint32_t plat_mouse(int32_t *dx, int32_t *dy) { *dx = *dy = 0; return 0; }
static int presents, palettes;
static struct plat_rect last_rects[1001];
static int32_t last_n;
static const uint8_t *last_frame;
void plat_present(const uint8_t *frame, const struct plat_rect *rects, int32_t n)
{
    ++presents;
    last_frame = frame;
    last_n = n;
    memcpy(last_rects, rects, (size_t)n * sizeof *rects);
}
void plat_palette(const uint8_t *dac) { (void)dac; ++palettes; }
void plat_service(void) {}
int plat_sfx_wanted(uint8_t id) { (void)id; return 0; }
void plat_sfx_captured(void) {}
void plat_log(const char *line) { snprintf(last_log, sizeof last_log, "%s", line); }
void plat_console(const void *buffer, uint32_t length) { (void)buffer; (void)length; }
void plat_exit(int32_t code)
{
    exit_code = code;
    if (expect_stop) {
        stopped = 1;
        longjmp(stop_point, 1);
    }
    fail("unexpected exit %d: %s", code, last_log);
    exit(1);
}

/* -- the machine ------------------------------------------------------------------------- */
static uint8_t mem[RT_GUEST_BYTES + RT_STATE_BYTES + RT_EMS_BYTES] __attribute__((aligned(16)));
#define PSP (LOAD - 0x10)

/* A minimal MZ: one 512-byte page, a 2-paragraph header, one relocation at 0000:0004
 * (word 0012h), SS:SP 0010:0100, CS:IP 0000:0000. */
static void write_exe(void)
{
    uint8_t f[512] = {0};
    uint16_t h[14] = {0x5a4d, 0x0000, 1, 1, 2, 0, 0xffff, 0x0010, 0x0100, 0, 0x0000, 0x0000, 0x1c, 0};
    for (int k = 0; k < 14; ++k) {
        f[2 * k] = (uint8_t)h[k];
        f[2 * k + 1] = (uint8_t)(h[k] >> 8);
    }
    f[0x1c] = 0x04; /* relocation 0000:0004 */
    f[32 + 4] = 0x12;
    f[32 + 5] = 0x00;
    FILE *o = fopen(RT_PORT_EXE, "wb");
    CHECK(o && fwrite(f, 1, sizeof f, o) == sizeof f);
    fclose(o);
}

static void start(void)
{
    write_exe();
    rt_start(mem);
    G_IF = 1;
}

static void set_vector(uint8_t v, uint16_t seg, uint16_t off)
{
    wr16(v * 4u, off);
    wr16(v * 4u + 2, seg);
}

static int cf(void) { return G_CCR & CCR_C; }

static void dos(uint16_t ax)
{
    rt_r.ax = ax;
    rt_int21(LOAD, 0x0100);
}

static void put_string(uint32_t a, const char *s)
{
    do {
        wr8(a++, (uint8_t)*s);
    } while (*s++);
}

static uint8_t in8(uint32_t port) { return (uint8_t)rt_port_in(port, 8); }
static void out8(uint32_t port, uint8_t v) { rt_port_out(port, v, 8); }

/* -- tests ------------------------------------------------------------------------------- */

/* EXEC of the MZ: load module and relocation, the registers, the PSP and the MCB chain. */
static void test_exec(void)
{
    start();
    CHECK_EQ(rd16(lin(LOAD, 4)), 0x0012 + LOAD);
    CHECK_EQ(rt_entry_cs, LOAD);
    CHECK_EQ(rt_entry_ip, 0);
    CHECK_EQ(G_SS, LOAD + 0x10);
    CHECK_EQ(rt_r.sp, 0x0100);
    CHECK_EQ(rt_r.dx, PSP);
    CHECK_EQ(G_DS, PSP);
    CHECK_EQ(rd16(lin(PSP, 0)), 0x20cd);
    CHECK_EQ(rd16(lin(PSP, 2)), RT_TOP_SEG);
    CHECK_EQ(rd16(lin(PSP, 0x2c)), RT_ENV_SEG);
    CHECK_EQ(rd8(lin(RT_ENV_SEG - 1, 0)), 'M');
    CHECK_EQ(rd16(lin(RT_ENV_SEG - 1, 3)), RT_ENV_PARAS);
    CHECK_EQ(rd8(lin(PSP - 1, 0)), 'Z');
    CHECK_EQ(rd16(lin(PSP - 1, 1)), PSP);
    CHECK_EQ(rd16(lin(PSP - 1, 3)), RT_TOP_SEG - PSP);
    puts("exec: MZ loaded and relocated, PSP and MCBs as the reference builds them");
}

/* PIT: channel 0 reprogrammed (mode 3, divisor 2000h), counter latches of channels 0 and 2
 * read low then high, the latched count held, a read without a latch a stop. */
static void test_pit(void)
{
    start();
    out8(0x43, 0x36);
    out8(0x40, 0x00);
    out8(0x40, 0x20);
    CHECK_EQ(timer_divisor, 0x2000);
    CHECK_EQ(rt_pit_divisor, 0x2000);
    pit_now[0] = 0x1234;
    out8(0x43, 0x00);
    pit_now[0] = 0x0ff0;        /* the count runs on; the latch holds */
    CHECK_EQ(in8(0x40), 0x34);
    CHECK_EQ(in8(0x40), 0x12);
    STOPS(in8(0x40));
    out8(0x43, 0xb6);           /* channel 2, lo/hi, mode 3 */
    out8(0x42, 0x00);
    out8(0x42, 0x10);
    CHECK_EQ(rt_pit_divisor, 0x2000);   /* channel 0's rate unchanged */
    pit_now[2] = 0xabcd;
    out8(0x43, 0x80);
    CHECK_EQ(in8(0x42), 0xcd);
    CHECK_EQ(in8(0x42), 0xab);
    out8(0x43, 0x90);           /* channel 2, low byte only */
    pit_now[2] = 0x5678;
    out8(0x43, 0x80);
    CHECK_EQ(in8(0x42), 0x78);
    STOPS(in8(0x42));
    puts("pit: divisor 2000h, channel 0 and 2 latches read low then high");
}

/* IRQ0 to the game's own handler: every tick delivered once, in order, counted through a long
 * service; the BIOS tick advances only by the handler's chain (every 8th tick here), INT 1Ah
 * reads it; with the BIOS's own vector each tick is the BIOS's. */
static uint32_t game_ticks;
static void handler_run(int chain)
{
    uint16_t ss = G_SS, sp = rt_r.sp;
    G_SS = RT_IRQ_SS;
    rt_r.sp = RT_IRQ_SP;
    rt_irq0_enter();
    ++game_ticks;
    if (chain) {
        CHECK_EQ(rt_bios_int08_c(), (uint32_t)RT_IRQ_SS << 16 | RT_IRQ_SP);
    } else {
        rt_r.sp = (uint16_t)(rt_r.sp + 6);   /* EOI, IRET */
    }
    G_SS = ss;
    rt_r.sp = sp;
    G_IF = 1;
    rt_irq0_leave();
}

static int deliver_posted(void)
{
    int n = 0;
    while (rt_irq_c((uint32_t)LOAD << 16 | 1, 0x0200) == 1) {
        ++n;
        handler_run(game_ticks % 8 == 7);
    }
    return n;
}

static void test_irq0(void)
{
    start();
    set_vector(8, LOAD, 0x0010);
    for (int k = 0; k < 64; ++k) {
        rt_irq_post(8);
        RT_RAISE_IRQ();
        CHECK_EQ(deliver_posted(), 1);
    }
    CHECK_EQ(game_ticks, 64);
    CHECK_EQ(rt_irq0_runs, 64);
    CHECK_EQ(rt_irq0_bios, 0);
    CHECK_EQ(rd32(0x46c), 8);
    rt_r.ax = 0x0000;
    CHECK_EQ(rt_int_c((uint32_t)LOAD << 16 | 0x1a, 0x0200), 0);
    CHECK_EQ((uint32_t)rt_r.cx << 16 | rt_r.dx, 8);
    /* A long service: 1000 ticks posted before the guest polls, all delivered. */
    for (int k = 0; k < 1000; ++k) {
        rt_irq_post(8);
    }
    RT_RAISE_IRQ();
    CHECK_EQ(deliver_posted(), 1000);
    CHECK_EQ(rd32(0x46c), (64 + 1000) / 8);
    /* The BIOS's own vector: each tick its count, no guest handler. */
    set_vector(8, RT_BIOS_INT08_SEG, RT_BIOS_INT08_OFF);
    for (int k = 0; k < 3; ++k) {
        rt_irq_post(8);
    }
    RT_RAISE_IRQ();
    CHECK_EQ(rt_irq_c((uint32_t)LOAD << 16 | 1, 0x0200), 0);
    CHECK_EQ(rt_irq0_bios, 3);
    CHECK_EQ(rd32(0x46c), (64 + 1000) / 8 + 3);
    puts("irq0: ticks counted and delivered in order, the BIOS tick only by the chain");
}

/* The keyboard controller and port 61h: IRQ 1's byte latched for the game's INT 09h, the
 * acknowledge pulse, the LED command and its answers. */
static void test_kbc(void)
{
    start();
    set_vector(9, LOAD, 0x0020);
    rt_key_ring[rt_key_tail % RT_KEY_RING] = 0x1e;
    ++rt_key_tail;
    rt_irq_post(9);
    RT_RAISE_IRQ();
    CHECK_EQ(rt_irq_c((uint32_t)LOAD << 16, 0x0200), (uint32_t)LOAD << 16 | 0x0200);
    CHECK_EQ(rt_deliver_cs, LOAD);
    CHECK_EQ(rt_deliver_ip, 0x0020);
    CHECK_EQ(in8(0x64), 0x1d);
    CHECK_EQ(in8(0x60), 0x1e);
    CHECK_EQ(in8(0x64), 0x1c);
    STOPS(in8(0x60));
    /* The handler's acknowledge: 61h with bit 7 set, then clear. */
    uint8_t p = in8(0x61);
    CHECK_EQ(p & 0x20, 0x20);
    out8(0x61, (uint8_t)(p | 0x80));
    out8(0x61, (uint8_t)(p & 0x7f));
    out8(0x61, 0x30);
    CHECK_EQ(in8(0x61), 0x20);
    out8(0x61, 0xb0);
    STOPS(out8(0x61, 0x01));
    /* LED update: EDh and the LED byte, each answered FAh. */
    out8(0x60, 0xed);
    CHECK_EQ(in8(0x64), 0x1d);
    CHECK_EQ(in8(0x60), 0xfa);
    out8(0x60, 0x02);
    CHECK_EQ(in8(0x60), 0xfa);
    out8(0x60, 0xed);
    CHECK_EQ(in8(0x60), 0xfa);
    out8(0x60, 0x07);
    CHECK_EQ(in8(0x60), 0xfa);
    out8(0x60, 0xed);
    CHECK_EQ(in8(0x60), 0xfa);
    STOPS(out8(0x60, 0x08));
    puts("kbc: IRQ 1's byte in 60h, the 61h acknowledge, the LED command answered");
}

/* The gameport: a read count per axis after the trigger (IF clear: the counts alone); IF
 * set: the reads numbered over the run, and the tick a validation run delivers at a read
 * arrives at the next poll, where a game that checks its tick drops the sample. */
static void sample(uint32_t counts[2], int *dropped)
{
    uint32_t before = game_ticks;
    counts[0] = counts[1] = 0;
    out8(0x201, 0);
    for (int k = 0; k < 2000; ++k) {
        uint8_t v = in8(0x201);
        counts[0] += v & 1;
        counts[1] += v >> 1 & 1;
        if (!(v & 3)) {
            break;
        }
        while (rt_irq_c((uint32_t)LOAD << 16 | 1, 0x0300) == 1) {   /* the loop's poll */
            handler_run(0);
        }
    }
    *dropped = game_ticks != before;
}

static void test_gameport(void)
{
    start();
    set_vector(8, LOAD, 0x0010);
    rt_joystick = 1;
    rt_joystick_axis[0] = 30;
    rt_joystick_axis[1] = 50;
    rt_joystick_buttons = 1;
    uint32_t c[2];
    int dropped;
    G_IF = 0;
    sample(c, &dropped);
    CHECK_EQ(c[0], 30);
    CHECK_EQ(c[1], 50);
    CHECK(!dropped);
    CHECK_EQ(in8(0x201) & 0x30, 0x20);          /* button 1 held, 2 released */
    CHECK_EQ(rt_joystick_reads, 52);
    /* IF set: the tick at read 52 + 20 lands inside the second sample. */
    G_IF = 1;
    rt_joystick_tick_read = 52 + 20;
    sample(c, &dropped);
    CHECK_EQ(tick_count, 1);
    CHECK_EQ(tick_reads[0], 72);
    CHECK_EQ(game_ticks, 1);
    CHECK(dropped);
    CHECK_EQ(c[0], 30);                          /* the counts themselves unchanged */
    CHECK_EQ(c[1], 50);
    sample(c, &dropped);
    CHECK(!dropped);
    rt_joystick = 0;
    CHECK_EQ(in8(0x201), 0xff);
    puts("gameport: counts per axis, a tick delivered at the numbered read drops the sample");
}

/* The OPL2 at the AdLib's ports: a detection's timer sequence through the status port. */
static void opl4(uint8_t v)
{
    rt_opl_index = 4;           /* rt_out8 (rt_entry.s) passes register 4's data here */
    out8(RT_OPL_BASE + 1, v);
}

static void test_opl(void)
{
    start();
    CHECK_EQ(RT_OPL_BASE, 0x388);
    opl4(0x60);
    opl4(0x80);
    CHECK_EQ(in8(0x388) & 0xe0, 0x00);
    rt_opl[2] = 0xff;
    opl4(0x21);                 /* timer 1 started, unmasked */
    CHECK_EQ(in8(0x388) & 0xe0, 0xc0);
    CHECK_EQ(in8(0x388) & 0x06, 0x06);
    opl4(0x60);
    opl4(0x80);
    CHECK_EQ(in8(0x388) & 0xe0, 0x00);
    opl4(0x42);                 /* timer 2 started, timer 1 masked */
    CHECK_EQ(in8(0x388) & 0xe0, 0xa0);
    opl4(0x80);
    rt_opl_index = 2;
    STOPS(out8(0x389, 0x10));
    STOPS(in8(0x228));
    puts("opl: AdLib status and timers at 388h/389h");
}

/* The DAC: 3C8h/3C9h writes, 3C7h/3C9h reads, the index advancing after blue; a rewrite of
 * the same values is no change. */
static void test_dac(void)
{
    start();
    out8(0x3c8, 5);
    static const uint8_t rgb[6] = {0x3f, 0x10, 0x01, 0x40 | 0x02, 0x03, 0x04};
    for (int k = 0; k < 6; ++k) {
        out8(0x3c9, rgb[k]);
    }
    CHECK_EQ(rt_dac[15], 0x3f);
    CHECK_EQ(rt_dac[18], 0x02);
    CHECK_EQ(rt_dac[20], 0x04);
    out8(0x3c7, 5);
    CHECK_EQ(in8(0x3c9), 0x3f);
    CHECK_EQ(in8(0x3c9), 0x10);
    CHECK_EQ(in8(0x3c9), 0x01);
    CHECK_EQ(in8(0x3c9), 0x02);
    int seen = palettes;
    rt_video_flush();
    CHECK_EQ(palettes, seen + 1);
    out8(0x3c8, 5);
    for (int k = 0; k < 6; ++k) {
        out8(0x3c9, rgb[k]);
    }
    rt_video_flush();
    CHECK_EQ(palettes, seen + 1);
    puts("dac: writes and reads in sequence, an unchanged rewrite no change");
}

/* Chained mode 13h: the mode set presents the whole frame; a marked row presents only its
 * changed 32-pixel groups, the pixels in order; marked rows without a change present
 * nothing. */
struct vram_row { uint16_t lo, hi; };
extern struct vram_row rt_vram_rows[200];
extern uint16_t rt_vram_top, rt_vram_bottom;

static void mark(uint16_t y, uint16_t lo, uint16_t hi)
{
    rt_vram_rows[y].lo = lo;
    rt_vram_rows[y].hi = hi;
    rt_vram_top = y < rt_vram_top ? y : rt_vram_top;
    rt_vram_bottom = y + 1 > rt_vram_bottom ? (uint16_t)(y + 1) : rt_vram_bottom;
}

static void test_chained(void)
{
    start();
    rt_r.ax = 0x0013;
    rt_int10();
    CHECK_EQ(rd8(0x449), 0x13);
    rt_video_flush();
    CHECK_EQ(presents, 1);
    CHECK_EQ(last_n, 1);
    CHECK(last_rects[0].x0 == 0 && last_rects[0].y0 == 0 && last_rects[0].x1 == 320 && last_rects[0].y1 == 200);
    for (int x = 40; x < 44; ++x) {
        wr8(0xa0000 + 10 * 320 + x, (uint8_t)(0x50 + x));
    }
    wr8(0xa0000 + 11 * 320 + 300, 0x77);
    mark(10, 0, 320);
    mark(11, 288, 320);
    mark(12, 0, 64);
    rt_video_flush();
    CHECK_EQ(presents, 2);
    CHECK_EQ(last_n, 2);
    CHECK(last_rects[0].x0 == 32 && last_rects[0].x1 == 64 && last_rects[0].y0 == 10 && last_rects[0].y1 == 11);
    CHECK(last_rects[1].x0 == 288 && last_rects[1].x1 == 320 && last_rects[1].y0 == 11 && last_rects[1].y1 == 12);
    for (int x = 39; x < 45; ++x) {
        CHECK_EQ(last_frame[10 * 320 + x], x >= 40 && x < 44 ? 0x50 + x : 0);
    }
    CHECK_EQ(last_frame[11 * 320 + 300], 0x77);
    mark(10, 0, 320);
    rt_video_flush();
    CHECK_EQ(presents, 2);
    puts("chained: only changed groups presented, pixels in order");
}

/* INT 21h file services in the game directory: open by absolute and relative path, read,
 * seek, close, attributes, IOCTL 00h, the current directory and drive. */
static void test_files(void)
{
    FILE *o = fopen("TEST.DAT", "wb");
    CHECK(o);
    for (int k = 0; k < 300; ++k) {
        fputc(k & 0xff, o);
    }
    fclose(o);
    start();
    const uint16_t ds = 0x2000, name = 0x0000, buf = 0x0100;
    G_DS = ds;
    put_string(lin(ds, name), "C:\\" RT_PORT_DIR "\\TEST.DAT");
    rt_r.dx = name;
    dos(0x3d00);
    CHECK(!cf());
    uint16_t h = rt_r.ax;
    CHECK_EQ(h, 5);
    rt_r.bx = h;
    rt_r.cx = 10;
    rt_r.dx = buf;
    dos(0x3f00);
    CHECK(!cf());
    CHECK_EQ(rt_r.ax, 10);
    for (uint16_t k = 0; k < 10; ++k) {
        CHECK_EQ(rd8(lin(ds, buf + k)), k);
    }
    rt_r.bx = h;
    rt_r.cx = 0;
    rt_r.dx = 0x0102;
    dos(0x4200);                /* from the start */
    CHECK(!cf());
    CHECK_EQ(rt_r.ax, 0x0102);
    rt_r.bx = h;
    rt_r.cx = 2;
    rt_r.dx = buf;
    dos(0x3f00);
    CHECK_EQ(rt_r.ax, 2);
    CHECK_EQ(rd16(lin(ds, buf)), 0x0302);
    rt_r.bx = h;
    rt_r.cx = 0xffff;
    rt_r.dx = 0xfffe;
    dos(0x4201);                /* back 2 from the current */
    CHECK_EQ(rt_r.ax, 0x0102);
    rt_r.bx = h;
    rt_r.cx = 0;
    rt_r.dx = 0;
    dos(0x4202);                /* the end */
    CHECK_EQ((uint32_t)rt_r.dx << 16 | rt_r.ax, 300);
    rt_r.bx = h;
    rt_r.cx = 100;
    rt_r.dx = buf;
    dos(0x3f00);                /* at the end: nothing read */
    CHECK(!cf());
    CHECK_EQ(rt_r.ax, 0);
    for (uint16_t k = 0; k < 5; ++k) {
        rt_r.bx = k;
        dos(0x4400);
        CHECK(!cf());
        CHECK_EQ(rt_r.dx, 0x80d3);
    }
    rt_r.bx = h;
    dos(0x4400);
    CHECK_EQ(rt_r.dx, 0x0002);
    rt_r.bx = h;
    dos(0x3e00);
    CHECK(!cf());
    rt_r.bx = h;
    dos(0x4400);                /* closed: handle 5 invalid */
    CHECK(cf());
    CHECK_EQ(rt_r.ax, 6);
    rt_r.bx = h;
    dos(0x3e00);
    CHECK(cf());
    CHECK_EQ(rt_r.ax, 6);
    put_string(lin(ds, name), "test.dat");
    rt_r.dx = name;
    dos(0x4300);
    CHECK(!cf());
    CHECK_EQ(rt_r.cx, 0x20);
    put_string(lin(ds, name), "NONE.DAT");
    rt_r.dx = name;
    dos(0x4300);
    CHECK(cf());
    CHECK_EQ(rt_r.ax, 2);
    rt_r.dx = name;
    dos(0x3d00);
    CHECK(cf());
    CHECK_EQ(rt_r.ax, 2);
    rt_r.dx = 0;
    rt_r.si = buf;
    dos(0x4700);
    CHECK(!cf());
    char dir[16];
    for (int k = 0; k < 16; ++k) {
        dir[k] = (char)rd8(lin(ds, (uint16_t)(buf + k)));
    }
    CHECK(!strcmp(dir, RT_PORT_DIR));
    dos(0x1900);
    CHECK_EQ(rt_r.ax & 0xff, 2);
#if RT_DOS_DOT_PATHS
    put_string(lin(ds, name), ".\\SUB\\..\\test.dat");
    rt_r.dx = name;
    dos(0x4300);
    CHECK(!cf());
    CHECK_EQ(rt_r.cx, 0x20);
    put_string(lin(ds, name), "..\\TEST.DAT");
    rt_r.dx = name;
    STOPS(dos(0x4300));         /* above the game directory */
#endif
#if RT_DOS_STAMP_SP
    put_string(lin(ds, name), "NEW.DAT");
    rt_r.cx = 0;
    rt_r.dx = name;
    dos(0x3c00);
    CHECK(!cf());
    h = rt_r.ax;
    rt_r.sp = 0x0400;
    rt_r.bx = h;
    rt_r.cx = 4;
    rt_r.dx = buf;
    dos(0x4000);
    CHECK_EQ(rt_r.ax, 4);
    rt_r.bx = h;
    dos(0x3e00);                /* the stamp's nested frame below the call's 9 words */
    CHECK(!cf());
    CHECK_EQ(rd16(lin(rt_psp(), 0x2e)), 0x0400 - 6 - 6 - 18);
#endif
#if RT_DOS_DEVICE_REFS
    {
        static const uint8_t refs[] = RT_DOS_DEVICE_REFS_AT_START;
        rt_r.bx = 0;            /* CON */
        dos(0x3e00);
        CHECK(!cf());
        CHECK_EQ(rt_r.ax & 0xff, refs[1]);
        rt_r.bx = 1;
        dos(0x3e00);
        CHECK_EQ(rt_r.ax & 0xff, refs[1] - 1);
        rt_r.bx = 0;            /* closed */
        dos(0x3e00);
        CHECK(cf());
        CHECK_EQ(rt_r.ax, 6);
        rt_r.bx = 3;            /* AUX */
        dos(0x3e00);
        CHECK_EQ(rt_r.ax & 0xff, refs[0]);
    }
#endif
    puts("files: open, read, seek, close, attributes, IOCTL 00h, directory and drive");
}

/* INT 21h memory: the PSP's block shrunk (4Ah), blocks allocated first fit (48h), freed
 * (49h) and merged by the next allocation; the chain ends at the top; errors 8 and 9. */
static uint16_t chain_end(void)
{
    uint16_t seg = RT_ENV_SEG - 1;
    for (int k = 0; k < 64; ++k) {
        uint8_t type = rd8(lin(seg, 0));
        CHECK(type == 'M' || type == 'Z');
        uint16_t next = (uint16_t)(seg + rd16(lin(seg, 3)) + 1);
        if (type == 'Z') {
            return next;
        }
        seg = next;
    }
    fail("MCB chain without an end");
    return 0;
}

static void test_memory(void)
{
    start();
    G_ES = PSP;
    rt_r.bx = 0x0200;
    dos(0x4a00);
    CHECK(!cf());
    CHECK_EQ(chain_end(), RT_TOP_SEG);
    uint16_t a[4];
    for (int k = 0; k < 4; ++k) {
        rt_r.bx = 0x0100;
        dos(0x4800);
        CHECK(!cf());
        a[k] = rt_r.ax;
        CHECK_EQ(rd16(lin(a[k] - 1, 1)), PSP);
    }
    CHECK_EQ(a[0], PSP + 0x201);
    CHECK_EQ(a[1], a[0] + 0x101);
    CHECK_EQ(chain_end(), RT_TOP_SEG);
    G_ES = a[1];
    dos(0x4900);
    CHECK(!cf());
    CHECK_EQ(rd16(lin(a[1] - 1, 1)), 0);
    rt_r.bx = 0x0100;
    dos(0x4800);
    CHECK_EQ(rt_r.ax, a[1]);    /* first fit: the freed block again */
    G_ES = a[1];
    dos(0x4900);
    G_ES = a[2];
    dos(0x4900);
    rt_r.bx = 0x0201;
    dos(0x4800);
    CHECK(!cf());
    CHECK_EQ(rt_r.ax, a[1]);    /* the two freed neighbours merged, an exact fit */
    CHECK_EQ(chain_end(), RT_TOP_SEG);
    rt_r.bx = 0xffff;
    dos(0x4800);
    CHECK(cf());
    CHECK_EQ(rt_r.ax, 8);
    CHECK_EQ(rt_r.bx, RT_TOP_SEG - (a[3] + 0x100) - 1);
    G_ES = 0x0010;
    dos(0x4900);
    CHECK(cf());
    CHECK_EQ(rt_r.ax, 9);
    puts("memory: shrink, first fit, free, merge, the chain to the top, errors 8 and 9");
}

/* With RT_FRAME_DRAWN the capped mouse poll waits for a field only after a publication
 * since the previous poll; one with nothing drawn returns at once (else the alarm). */
static void test_frame(void)
{
    start();
    rt_r.ax = 0x0013;
    rt_int10();
    rt_frame_cap = 1;
    rt_irq_mask = 1;
    alarm(5);
#if RT_FRAME_DRAWN
    rt_fields = 1;
    rt_video_publish();
    rt_video_frame();           /* a new field: no wait */
    rt_video_frame();           /* the same field, nothing drawn */
    rt_video_frame();
#endif
    alarm(0);
    puts("frame: a poll with nothing drawn returns at once");
}

/* INT 20h terminates as AX=4C00h. */
static void test_int20(void)
{
    start();
    STOPS(rt_int_c((uint32_t)LOAD << 16 | 0x20, 0x0200));
    CHECK_EQ(exit_code, 0);
    CHECK(!strcmp(last_log, RT_PORT_TAG "_EXIT 00000000"));
    puts("int20: the program's exit");
}

/* An effect of nine additive channels keyed on together at full level, in phase: each
 * reaches 2 * 4084, nine 73512, past the 16-bit mix unless each channel's output is
 * shifted (FM_EFFECT_FIXES); the peak in OPL units in *level either way. */
static void test_fmfx(void)
{
    static const uint8_t op[9] = {0, 1, 2, 8, 9, 10, 16, 17, 18};
    static uint8_t opl[256];
    static struct fm_write w[18];
    static int16_t buf[20000];
    uint32_t n = 0, level = 0;
    fm_init(calloc(1, FM_POOL_BYTES), FM_POOL_BYTES);
    for (int c = 0; c < 9; ++c) {
        for (int k = 0; k < 6; k += 3) {
            opl[0x20 + op[c] + k] = 0x01;      /* multiple 1 */
            opl[0x40 + op[c] + k] = 0x00;      /* full level */
            opl[0x60 + op[c] + k] = 0xf0;      /* the fastest attack */
            opl[0x80 + op[c] + k] = 0x0f;
        }
        opl[0xc0 + c] = 0x01;                  /* additive, no feedback */
        w[n++] = (struct fm_write){0, (uint8_t)(0xa0 + c), 0x44};
        w[n++] = (struct fm_write){0, (uint8_t)(0xb0 + c), 0x31};   /* key on, block 4 */
    }
    uint32_t len = fm_effect(opl, w, n, buf, sizeof buf / sizeof buf[0], &level);
    CHECK(len > 0);
#if FM_EFFECT_FIXES
    CHECK(level >= 9 * 2 * 4000 && level <= 9 * 2 * 4095);
#endif
    puts("fmfx: nine additive channels at full level mixed without overflow");
}

static const struct { const char *name; void (*run)(void); } tests[] = {
    {"exec", test_exec}, {"pit", test_pit}, {"irq0", test_irq0}, {"kbc", test_kbc},
    {"gameport", test_gameport}, {"opl", test_opl}, {"dac", test_dac},
    {"chained", test_chained}, {"frame", test_frame}, {"files", test_files}, {"memory", test_memory},
    {"int20", test_int20}, {"fmfx", test_fmfx},
};

int main(int argc, char **argv)
{
    setvbuf(stdout, 0, _IONBF, 0);
    for (size_t k = 0; k < sizeof tests / sizeof tests[0]; ++k) {
        if (argc < 2) {
            puts(tests[k].name);
        } else if (!strcmp(argv[1], tests[k].name)) {
            tests[k].run();
            return 0;
        }
    }
    return argc < 2 ? 0 : 2;
}
