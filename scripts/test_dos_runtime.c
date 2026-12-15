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
#include <math.h>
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
#include "paula_out.h"
#include "file_buffer.h"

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
static int alloc_fails;     /* the next plat_alloc calls that fail */
void *plat_alloc(uint32_t bytes)
{
    if (alloc_fails) {
        --alloc_fails;
        return 0;
    }
    return calloc(1, bytes);
}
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
static int file_reads;      /* plat_read calls */
int32_t plat_read(int32_t h, void *b, uint32_t n) { ++file_reads; return (int32_t)read(h, b, n); }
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
static int present_palettes;    /* palettes at the last present */
static struct plat_rect last_rects[1001];
static int32_t last_n;
static const uint8_t *last_frame;
#if RT_PRESENT_PATCH
static const struct plat_patch *last_patch;
void plat_present(const uint8_t *frame, const struct plat_rect *rects, int32_t n,
                  const struct plat_patch *patch)
{
    last_patch = patch;
#else
void plat_present(const uint8_t *frame, const struct plat_rect *rects, int32_t n)
{
#endif
    ++presents;
    present_palettes = palettes;
    last_frame = frame;
    last_n = n;
    memcpy(last_rects, rects, (size_t)n * sizeof *rects);
}
void plat_palette(const uint8_t *dac) { (void)dac; ++palettes; }
#if RT_CRTC_START_PLATFORM
static int crtc_starts;         /* plat_crtc_start calls, the presents at the last one */
static int crtc_start_presents;
static uint16_t last_crtc_start;
void plat_crtc_start(uint16_t start)
{
    ++crtc_starts;
    crtc_start_presents = presents;
    last_crtc_start = start;
}
#endif
#if RT_DEV_EGA
static uint8_t last_colours[16 * 3];
void plat_present_ega(const uint8_t *planes, const struct plat_rect *rects, int32_t n)
{
    plat_present(planes, rects, n
#if RT_PRESENT_PATCH
                 , 0
#endif
                 );
}
void plat_palette_ega(const uint8_t *colours) { memcpy(last_colours, colours, sizeof last_colours); ++palettes; }
#endif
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
 * (word 0012h), SS:SP 0010:0100, CS:IP 0000:0000. With last_page (1-511) the page is
 * short: the header's last-page count and the file end at last_page bytes. */
static void write_exe_short(uint16_t last_page)
{
    uint8_t f[512] = {0};
    uint16_t h[14] = {0x5a4d, last_page, 1, 1, 2, 0, 0xffff, 0x0010, 0x0100, 0, 0x0000, 0x0000, 0x1c, 0};
    for (int k = 0; k < 14; ++k) {
        f[2 * k] = (uint8_t)h[k];
        f[2 * k + 1] = (uint8_t)(h[k] >> 8);
    }
    f[0x1c] = 0x04; /* relocation 0000:0004 */
    f[32 + 4] = 0x12;
    f[32 + 5] = 0x00;
    size_t n = last_page ? last_page : sizeof f;
    FILE *o = fopen(RT_PORT_EXE, "wb");
    CHECK(o && fwrite(f, 1, n, o) == n);
    fclose(o);
}

static void write_exe(void) { write_exe_short(0); }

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

/* EXEC of the MZ: load module and relocation, the registers, the PSP and the MCB chain,
 * the shift state at 0417h (bda[]'s with RT_BIOS_DATA, else NumLock on);
 * with RT_EXEC_BUFFERED the executable in two reads, and without a buffer for it the image
 * and the relocations in one read each. The PSP's handler vectors in RT_PSP_HANDLER_SEG,
 * its parent RT_PARENT_PSP (the script's main build sets them apart, as under a loader).
 * A file whose last page is short: RT_EXEC_WHOLE_PAGES stops on the short read, the exact
 * size loads it. */
static void test_exec(void)
{
    write_exe_short(0x40);
#if RT_EXEC_WHOLE_PAGES
    STOPS(rt_start(mem));
#else
    rt_start(mem);
    CHECK_EQ(rd16(lin(LOAD, 4)), 0x0012 + LOAD);
#endif
#if RT_EXEC_BUFFERED
    write_exe();
    alloc_fails = 1;
    file_reads = 0;
    rt_start(mem);
    CHECK_EQ(file_reads, 3);
    CHECK_EQ(rd16(lin(LOAD, 4)), 0x0012 + LOAD);
    file_reads = 0;
    start();
    CHECK_EQ(file_reads, 2);
#else
    start();
#endif
    CHECK_EQ(rd16(lin(LOAD, 4)), 0x0012 + LOAD);
    CHECK_EQ(rt_entry_cs, LOAD);
    CHECK_EQ(rt_entry_ip, 0);
#if RT_BIOS_DATA
    CHECK_EQ(rd8(0x417), 0x00);     /* the shift state is bda[]'s: not listed, 00h */
#else
    CHECK_EQ(rd8(0x417), 0x20);     /* NumLock on */
#endif
    CHECK_EQ(G_SS, LOAD + 0x10);
    CHECK_EQ(rt_r.sp, 0x0100);
    CHECK_EQ(rt_r.dx, PSP);
    CHECK_EQ(G_DS, PSP);
    CHECK_EQ(rd16(lin(PSP, 0)), 0x20cd);
    CHECK_EQ(rd16(lin(PSP, 2)), RT_TOP_SEG);
    CHECK_EQ(rd16(lin(PSP, 0x2c)), RT_ENV_SEG);
    CHECK_EQ(rd16(lin(PSP, 0x0e)), RT_PSP_INT23_OFF);
    CHECK_EQ(rd16(lin(PSP, 0x10)), RT_PSP_HANDLER_SEG);
    CHECK_EQ(rd16(lin(PSP, 0x12)), RT_PSP_INT24_OFF);
    CHECK_EQ(rd16(lin(PSP, 0x14)), RT_PSP_HANDLER_SEG);
    CHECK_EQ(rd16(lin(PSP, 0x16)), RT_PARENT_PSP);
    CHECK_EQ(rd16(0x23 * 4 + 2), RT_PSP_HANDLER_SEG);     /* the example's vectors[] */
    CHECK_EQ(rd16(0x24 * 4 + 2), RT_PSP_HANDLER_SEG);
    CHECK_EQ(rd8(lin(RT_ENV_SEG - 1, 0)), 'M');
    CHECK_EQ(rd16(lin(RT_ENV_SEG - 1, 3)), RT_ENV_PARAS);
    CHECK_EQ(rd8(lin(PSP - 1, 0)), 'Z');
    CHECK_EQ(rd16(lin(PSP - 1, 1)), PSP);
    CHECK_EQ(rd16(lin(PSP - 1, 3)), RT_TOP_SEG - PSP);
    puts("exec: MZ loaded (in two reads) and relocated, PSP and MCBs as the reference builds them, "
         "a short last page");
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
    CHECK_EQ(rt_irq0_owed(), 64);
    for (int k = 0; k < 1000; ++k) {
        rt_irq_post(8);
    }
    CHECK_EQ(rt_irq0_owed(), 64 + 1000);       /* po_tick's count: run and posted */
    RT_RAISE_IRQ();
    CHECK_EQ(deliver_posted(), 1000);
    CHECK_EQ(rt_irq0_owed(), 64 + 1000);
    CHECK_EQ(rd32(0x46c), (64 + 1000) / 8);
    /* The BIOS's own vector: each tick its count, no guest handler. */
    set_vector(8, RT_BIOS_INT08_SEG, RT_BIOS_INT08_OFF);
    for (int k = 0; k < 3; ++k) {
        rt_irq_post(8);
    }
    CHECK_EQ(rt_irq0_owed(), 64 + 1000);       /* the BIOS's ticks: no delivery owed */
    RT_RAISE_IRQ();
    CHECK_EQ(rt_irq_c((uint32_t)LOAD << 16 | 1, 0x0200), 0);
    CHECK_EQ(rt_irq0_bios, 3);
    CHECK_EQ(rd32(0x46c), (64 + 1000) / 8 + 3);
    puts("irq0: ticks counted and delivered in order, the BIOS tick only by the chain; deliveries owed count the posted ticks");
}

#if RT_IRQ0_BIOS_TICK && RT_IRQ_POST_RAISES
/* The platform's tick with the BIOS's own vector 08h (rt_irq0_bios_tick): counted at once with
 * the ticks posted before it, declined behind a posted key, with IF clear or a guest vector;
 * a post raises the interrupt itself (RT_IRQ_POST_RAISES). */
static void test_biostick(void)
{
    start();
    set_vector(8, RT_BIOS_INT08_SEG, RT_BIOS_INT08_OFF);
    rt_irq_pending = 0;
    G_IRQ = 0;
    rt_irq_post(8);
    CHECK_EQ(rt_irq_pending, 1);
    CHECK_EQ(G_IRQ, 1);
    rt_irq_post(8);
    CHECK_EQ(rt_irq0_bios_tick(), 1);       /* the two posted, then this one */
    CHECK_EQ(rt_irq0_bios, 3);
    CHECK_EQ(rd32(0x46c), 3);
    CHECK_EQ(rt_irq_pending, 0);
    rt_irq_post(8);
    rt_irq_post(9);
    CHECK_EQ(rt_irq0_bios_tick(), 0);       /* behind the key: posted */
    CHECK_EQ(rt_irq0_bios, 4);
    CHECK_EQ(rt_irq_pending, 1);
    CHECK_EQ(rt_irq_c((uint32_t)LOAD << 16 | 1, 0x0200), 0);   /* the key to the BIOS INT 09h */
    G_IF = 0;
    CHECK_EQ(rt_irq0_bios_tick(), 0);
    G_IF = 1;
    set_vector(8, LOAD, 0x0010);
    CHECK_EQ(rt_irq0_bios_tick(), 0);
    CHECK_EQ(rt_irq0_bios, 4);
    CHECK_EQ(rd32(0x46c), 4);
    puts("biostick: the BIOS tick at the platform's tick, after the posted ones; posts raise");
}
#endif

/* RT_KEY_DRAIN_GUARD (production): with the program's own INT 09h installed the drain leaves
 * a pending key for IRQ 1; without it the BIOS's INT 09h takes it (with or without
 * RT_KEY_INT15). */
static void drain_guard(void)
{
#if !RT_SYNC && RT_IRQ1_GUEST
    start();
    set_vector(9, LOAD, 0x0020);
    rt_key_ring[rt_key_tail % RT_KEY_RING] = 0x1e;
    ++rt_key_tail;
#if RT_KEY_INT15
    rt_keyboard_drain(LOAD, 0x0200);
#else
    rt_keyboard_drain();
#endif
    CHECK_EQ(rt_key_pending(), RT_KEY_DRAIN_GUARD ? 1 : 0);
    set_vector(9, 0xf000, 0xe987);  /* the BIOS's INT 09h */
#if RT_KEY_INT15
    rt_keyboard_drain(LOAD, 0x0200);
#else
    rt_keyboard_drain();
#endif
    CHECK_EQ(rt_key_pending(), 0);
#endif
}

/* The keyboard controller and port 61h: IRQ 1's byte latched for the game's INT 09h, the
 * acknowledge pulse, the LED command and its answers; the drain guard. */
static void test_kbc(void)
{
    drain_guard();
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
#if RT_IRQ1_GUEST
    /* A key waits while 60h holds the LED command's unread FAh (the 8042 takes the keyboard's
     * next byte only after the read): production IRQ 1 not ready, a posted IRQ 1 left posted,
     * each delivered after the read. */
    G_IF = 1;
    out8(0x60, 0xed);
    rt_key_ring[rt_key_tail % RT_KEY_RING] = 0x3a;
    ++rt_key_tail;
    CHECK(!rt_irq1_ready());
    CHECK_EQ(in8(0x60), 0xfa);
    CHECK(rt_irq1_ready());
    out8(0x60, 0x02);                           /* the LED byte: FAh again, unread */
    rt_irq_post(9);
    RT_RAISE_IRQ();
    CHECK_EQ(rt_irq_c((uint32_t)LOAD << 16, 0x0200), 0);
    CHECK_EQ(rt_key_pending(), 1);
    CHECK_EQ(in8(0x60), 0xfa);
    CHECK_EQ(rt_irq_c((uint32_t)LOAD << 16, 0x0200), (uint32_t)LOAD << 16 | 0x0200);
    CHECK_EQ(in8(0x60), 0x3a);
    CHECK_EQ(rt_key_pending(), 0);
#endif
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
    puts("kbc: IRQ 1's byte in 60h, the 61h acknowledge, a key waiting for the LED answer's read, the LED command answered");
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
    CHECK_EQ(in8(0x388) & 0x1f, RT_OPL_STATUS_LOW);   /* an OPL2's 06h by default */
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
#if RT_DAC_READS
    out8(0x3c7, 5);
    CHECK_EQ(in8(0x3c9), 0x3f);
    CHECK_EQ(in8(0x3c9), 0x10);
    CHECK_EQ(in8(0x3c9), 0x01);
    CHECK_EQ(in8(0x3c9), 0x02);
#endif
    int seen = palettes;
    rt_video_flush();
    CHECK_EQ(palettes, seen + 1);
    out8(0x3c8, 5);
    for (int k = 0; k < 6; ++k) {
        out8(0x3c9, rgb[k]);
    }
    rt_video_flush();
    CHECK_EQ(palettes, seen + 1);
#if RT_DAC_WORD_OUT
    rt_port_out(0x3c8, 0x2107, 16);             /* out dx, ax: index 7, red 21h */
    out8(0x3c9, 0x22);
    out8(0x3c9, 0x23);
    CHECK_EQ(rt_dac[21], 0x21);
    CHECK_EQ(rt_dac[22], 0x22);
    CHECK_EQ(rt_dac[23], 0x23);
#endif
    puts("dac: writes and reads in sequence, an unchanged rewrite no change, a word to 3C8h");
}

/* Chained mode 13h: the mode set presents the whole frame; a marked row presents only its
 * changed 32-pixel groups, the pixels in order; marked rows without a change present
 * nothing. */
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
#if RT_FRAME_UNFLIPPED_FIELDS && !RT_VRAM_WINDOW
    /* The field task's present inside the driver, between a store's mark and the store
     * (rt_vram_mark sets the flight rows): the row goes again with the next present, which
     * shows the store, but it makes no present due: the next field's refresh presents
     * nothing. At a poll point no store is open: nothing goes again. */
    rt_fields = 100;
    rt_vdrv_depth = 1;
    mark(20, 0, 32);
    rt_vram_flight_top = 20;
    rt_vram_flight_bottom = 21;
    rt_video_refresh();
    CHECK_EQ(presents, 2);      /* row 20 unchanged so far */
    CHECK_EQ(rt_vram_bottom, 0);        /* nothing due */
    CHECK_EQ(rt_vram_flight_bottom, 0);
    wr8(0xa0000 + 20 * 320 + 5, 0x66);  /* the store */
    rt_fields = 103;
    rt_video_refresh();         /* the next field: no present */
    CHECK_EQ(presents, 2);
    CHECK_EQ(rt_vram_bottom, 0);
    rt_vdrv_depth = 0;
    wr8(0xa0000 + 25 * 320, 0x11);      /* another store brings a present: row 20 with it */
    mark(25, 0, 32);
    rt_video_flush();
    CHECK_EQ(presents, 3);
    CHECK_EQ(last_frame[20 * 320 + 5], 0x66);
    CHECK_EQ(last_frame[25 * 320], 0x11);
    rt_fields = 200;
    rt_vdrv_depth = 1;
    mark(30, 0, 32);
    rt_vram_flight_top = 30;
    rt_vram_flight_bottom = 31;
    rt_video_poll_refresh();
    wr8(0xa0000 + 30 * 320 + 7, 0x22);  /* after the poll point: not shown by the next */
    rt_vdrv_depth = 0;
    wr8(0xa0000 + 35 * 320, 0x33);
    mark(35, 0, 32);
    rt_video_flush();
    CHECK_EQ(last_frame[35 * 320], 0x33);
    CHECK_EQ(last_frame[30 * 320 + 7], 0x00);
#endif
#if RT_DEV_VGA && !RT_VIDEO_PLANAR
    /* The CRTC start: the frame is VGA memory from start * 4 on (the measured shake: F0h,
     * three rows), a store presented where it shows, the 64 KiB wrap at the bottom (start
     * 1F4h: frame row 194 is window byte FA50h, row 199's end memory byte 1CFh), then 0. */
    wr8(0xa0000 + 3 * 320 + 5, 0x44);
    mark(3, 0, 32);
    rt_video_flush();
    CHECK_EQ(last_frame[3 * 320 + 5], 0x44);
    out8(0x3d4, 0x0c);
    out8(0x3d5, 0x00);
    out8(0x3d4, 0x0d);
    out8(0x3d5, 0xf0);
    rt_video_flush();
    CHECK_EQ(last_frame[0 * 320 + 5], 0x44);
    CHECK_EQ(last_frame[3 * 320 + 5], 0x00);
    wr8(0xa0000 + 10 * 320 + 33, 0x55);
    mark(10, 32, 64);
    rt_video_flush();
    CHECK_EQ(last_frame[7 * 320 + 33], 0x55);
    CHECK(last_n == 1 && last_rects[0].y0 == 7 && last_rects[0].y1 == 8 && last_rects[0].x0 == 32);
    wr8(0xa0000 + 64080 + 1, 0x77);
    wr8(0xa0000 + 0x1cf, 0x66);
    wr8(0xa0000 + 0xffb4, 0x99);        /* row 198 crosses the wrap at x 176 */
    wr8(0xa0000 + 24, 0x88);
    out8(0x3d4, 0x0c);
    out8(0x3d5, 0x01);
    out8(0x3d4, 0x0d);
    out8(0x3d5, 0xf4);
    rt_video_flush();
    CHECK_EQ(last_frame[194 * 320 + 1], 0x77);
    CHECK_EQ(last_frame[199 * 320 + 319], 0x66);
    CHECK_EQ(last_frame[198 * 320 + 100], 0x99);
    CHECK_EQ(last_frame[198 * 320 + 200], 0x88);
    wr8(0xa0000 + 0x1cf, 0x67);         /* a marked store shown across the wrap */
    mark(1, 0, 320);
    rt_video_flush();
    CHECK_EQ(last_frame[199 * 320 + 319], 0x67);
    int seen = presents;
    wr8(0xa0000 + 25, 0x89);            /* row 198's wrapped half: its group presented */
    mark(0, 0, 32);
    rt_video_flush();
    CHECK_EQ(presents, seen + 1);
    CHECK(last_n == 1 && last_rects[0].y0 == 198 && last_rects[0].y1 == 199 && last_rects[0].x0 == 192 &&
          last_rects[0].x1 == 224);
    CHECK_EQ(last_frame[198 * 320 + 201], 0x89);
    out8(0x3d4, 0x0c);
    out8(0x3d5, 0x00);
    out8(0x3d4, 0x0d);
    out8(0x3d5, 0x00);
    rt_video_flush();
    CHECK_EQ(last_frame[3 * 320 + 5], 0x44);
    CHECK_EQ(last_frame[10 * 320 + 33], 0x55);
    CHECK_EQ(last_frame[0 * 320 + 5], 0x00);
#endif
    puts("chained: only changed groups presented, pixels in order; a store the field task "
         "interrupts presented next; the CRTC start's offset and wrap");
}

/* RT_PALETTE_ROWS: a DAC block set (AX=1012h) presents the rows stored before it first,
 * then the palette; without it the rows wait (no present). */
static void test_palrows(void)
{
    start();
    rt_r.ax = 0x0013;
    rt_int10();
    rt_video_flush();
    int seen = presents;
    wr8(0xa0000 + 20 * 320 + 100, 0x42);
    mark(20, 100, 101);
    put_string(0x500, "\x01\x02\x03");
    rt_r.ax = 0x1012;
    rt_r.bx = 1;
    rt_r.cx = 1;
    rt_r.dx = 0x500;
    G_ES = 0;
    int pal = palettes;
    rt_int10();
    CHECK_EQ(palettes, pal + 1);
    CHECK_EQ(rt_dac[3], 1);
#if RT_PALETTE_ROWS
    CHECK_EQ(presents, seen + 1);
    CHECK_EQ(present_palettes, pal);
    CHECK_EQ(rt_vram_bottom, 0);
#else
    CHECK_EQ(presents, seen);
#endif
    puts("palrows: the rows stored before a palette change presented before it");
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
#if RT_DOS_STATUS_FILES
    rt_r.bx = h;
    dos(0x4407);                /* a file's output status: ready */
    CHECK(!cf());
    CHECK_EQ(rt_r.ax & 0xff, 0xff);
#endif
    rt_r.bx = h;
    dos(0x3e00);
    CHECK(!cf());
    rt_r.bx = h;
    dos(0x4400);                /* closed: handle 5 invalid */
    CHECK(cf());
    CHECK_EQ(rt_r.ax, 6);
#if RT_DOS_STATUS_FILES
    rt_r.bx = h;
    dos(0x4407);
    CHECK(cf());
    CHECK_EQ(rt_r.ax, 6);
#endif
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
#if RT_DOS_SELECT_DRIVE
    rt_r.dx = 2;
    dos(0x0e00);                /* C: again: the reference's 26 drives */
    CHECK_EQ(rt_r.ax & 0xff, 0x1a);
    rt_r.dx = 0;
    STOPS(dos(0x0e00));         /* A: */
#endif
#if RT_DOS_GET_DATE
    dos(0x2a00);                /* the platform's 15 June 1993, a Tuesday */
    CHECK_EQ(rt_r.cx, 1993);
    CHECK_EQ(rt_r.dx, 0x060f);
    CHECK_EQ(rt_r.ax & 0xff, 2);
#endif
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
    puts("files: open, read, seek, close, attributes, IOCTL 00h and 07h, directory, drive and date");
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

/* INT 10h AH=03h: after the exit's mode 3, row and column 0 and the shape 0607h, AX and BX
 * kept (the measured exit: AX=0324h, BX=0008h); another page's cursor; a page above 7
 * stops. */
static void test_cursor(void)
{
    start();
#if RT_VIDEO_CURSOR_READ
    rt_r.ax = 0x0003;
    rt_int10();
    rt_r.ax = 0x0324;
    rt_r.bx = 0x0008;
    rt_r.cx = rt_r.dx = 0xffff;
    rt_int10();
    CHECK_EQ(rt_r.cx, 0x0607);
    CHECK_EQ(rt_r.dx, 0x0000);
    CHECK_EQ(rt_r.ax, 0x0324);
    CHECK_EQ(rt_r.bx, 0x0008);
    wr16(0x452, 0x0a05);
    rt_r.ax = 0x0300;
    rt_r.bx = 0x0100;
    rt_int10();
    CHECK_EQ(rt_r.dx, 0x0a05);
    rt_r.ax = 0x0300;
    rt_r.bx = 0x0800;
    STOPS(rt_int10());
#else
    rt_r.ax = 0x0300;
    STOPS(rt_int10());
#endif
    puts("cursor: INT 10h AH=03h from the BIOS data area, the mode set's 0,0 and 0607h");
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

/* audio/fm_paula.c's loop cache: a channel whose patch changes and changes back finds its
 * first loop again (FM_LOOP_INDEX's hashed index, or the scan), rendering nothing new. */
static void test_fmloops(void)
{
    static uint8_t opl[256], keyon[FM_KEYS];
    struct fm_voice voice[FM_VOICES];
    fm_init(calloc(1, FM_POOL_BYTES), FM_POOL_BYTES);
    opl[0x20] = opl[0x23] = 0x21;               /* sustained, multiple 1 */
    opl[0x40] = 0x10;                           /* the modulator 12 dB down */
    opl[0x60] = opl[0x63] = 0xf0;               /* the fastest attack */
    opl[0x80] = opl[0x83] = 0x0f;
    opl[0xa0] = 0x44;
    opl[0xb0] = 0x31;                           /* key on, block 4 */
    keyon[0] = 1;
    fm_field(opl, keyon, 0, voice);
    uint32_t first = fm_renders;
    CHECK(first > 0);
    opl[0x20] = 0x22;                           /* the modulator at multiple 2: a new loop */
    fm_field(opl, keyon, 0, voice);
    uint32_t second = fm_renders;
    CHECK(second > first);
    opl[0x20] = 0x21;                           /* back: the first loop, from the cache */
    fm_field(opl, keyon, 0, voice);
    CHECK_EQ(fm_renders, second);
    CHECK(voice[0].loop != 0 || voice[1].loop != 0 || voice[2].loop != 0 || voice[3].loop != 0);
    /* 200 other loops, then the first again: still cached (the index's 256 slots, a slot per
     * page); then past the slots, the oldest evicted and every key still played */
    for (int k = 0; k < 200; ++k) {
        opl[0x40] = (uint8_t)(k % 50);
        opl[0x20] = (uint8_t)(0x22 + k / 50);
        fm_field(opl, keyon, 0, voice);
    }
    opl[0x40] = 0x10;
    opl[0x20] = 0x21;
    uint32_t before = fm_renders;
    fm_field(opl, keyon, 0, voice);
#if FM_LOOP_INDEX
    CHECK_EQ(fm_renders, before);
#else
    CHECK(fm_renders == before + 1);
#endif
    for (int k = 0; k < 400; ++k) {
        opl[0x40] = (uint8_t)(k % 50);
        opl[0x20] = (uint8_t)(0x26 + k / 50);
        before = fm_renders;
        fm_field(opl, keyon, 0, voice);
        CHECK(fm_renders == before + 1);
        CHECK(voice[0].loop != 0 || voice[1].loop != 0 || voice[2].loop != 0 || voice[3].loop != 0);
    }
    puts("fmloops: a loop rendered before found in the cache, 200 other loops later; past the slots the oldest evicted");
}

/* fm_steps: a key-on's steps from the attack's start (a slow attack louder step by step), a
 * fast modulator decay's steps on loops of their own, a held note none; fm_steps 0 none. */
static void test_fmsteps(void)
{
    static uint8_t opl[256], keyon[FM_KEYS];
    struct fm_voice voice[FM_VOICES];
    int8_t *pool = calloc(1, FM_POOL_BYTES);
    for (int on = 0; on <= 1; ++on) {
        memset(opl, 0, sizeof opl);
        memset(keyon, 0, sizeof keyon);
        fm_steps = (uint8_t)on;
        fm_init(pool, FM_POOL_BYTES);
        opl[0x20] = opl[0x23] = 0x21;           /* sustained, multiple 1 */
        opl[0x40] = 0x00;                       /* the modulator at full level */
        opl[0x60] = 0xf6;                       /* its attack instant, a fast decay */
        opl[0x80] = 0xf0;                       /* to its floor, held there */
        opl[0x63] = 0x8f;                       /* the carrier's attack over a few fields */
        opl[0x83] = 0x0f;
        opl[0xa0] = 0x44;
        opl[0xb0] = 0x31;
        keyon[0] = 1;
        fm_field(opl, keyon, 0, voice);
        if (!on) {
            CHECK_EQ(voice[0].steps, 0);
            continue;
        }
        CHECK_EQ(voice[0].steps, FM_STEPS);
        CHECK(voice[0].step[0].volume < voice[0].step[3].volume);
        CHECK(voice[0].step[0].volume < voice[0].volume);   /* the attack's start, before mid-field */
        CHECK(voice[0].step[0].loop != voice[0].step[3].loop);
        for (int k = 0; k < FM_STEPS; ++k) CHECK_EQ(voice[0].step[k].bytes, voice[0].bytes);
        for (int f = 0; f < 200; ++f) fm_field(opl, keyon, 0, voice);
        CHECK_EQ(voice[0].steps, 0);            /* both envelopes settled */
    }
    fm_steps = 0;
    free(pool);
    puts("fmsteps: a key-on's steps from its attack, a modulator decay's on loops of their own, none settled or off");
}

/* fm_keep: a loop stays the fields after its last use a delayed player still plays it. A pool
 * of two 4096-byte loops, three patches in three fields: with fm_keep 1 the third takes the
 * first's pages, with 2 it may not. */
static void test_fmkeep(void)
{
    static uint8_t opl[256], keyon[FM_KEYS];
    static int8_t pool[8192];
    struct fm_voice voice[FM_VOICES];
    const int8_t *first;
    for (int keep = 1; keep <= 2; ++keep) {
        memset(opl, 0, sizeof opl);
        memset(keyon, 0, sizeof keyon);
        fm_keep = (uint8_t)keep;
        fm_init(pool, sizeof pool);
        opl[0x20] = opl[0x23] = 0x21;
        opl[0x40] = 0x10;
        opl[0x60] = opl[0x63] = 0xf0;
        opl[0x80] = opl[0x83] = 0x0f;
        opl[0xa0] = 0x44;
        opl[0xb0] = 0x24;                       /* key on, block 1: a 4096-byte loop */
        keyon[0] = 1;
        fm_field(opl, keyon, 0, voice);
        CHECK_EQ(voice[0].bytes, 4096);
        first = voice[0].loop;
        opl[0x20] = 0x22;
        fm_field(opl, keyon, 0, voice);
        CHECK(voice[0].loop && voice[0].loop != first);
        opl[0x20] = 0x23;
        fm_field(opl, keyon, 0, voice);
        if (keep == 1) CHECK(voice[0].loop == first);
        else CHECK(voice[0].loop != first);
    }
    fm_keep = 1;
    puts("fmkeep: a loop kept the fields a delayed player still plays it");
}

/* A sustained sine (the modulator silent) on channel c at F-number fnum, block 4, the carrier
 * at total level tl, keyed on. */
static void fm_note(uint8_t *opl, uint8_t *keyon, int c, uint8_t fnum, uint8_t tl)
{
    static const uint8_t op[9] = {0, 1, 2, 8, 9, 10, 16, 17, 18};
    opl[0x20 + op[c]] = opl[0x23 + op[c]] = 0x21;  /* sustained, multiple 1 */
    opl[0x40 + op[c]] = 0x3f;
    opl[0x43 + op[c]] = tl;
    opl[0x60 + op[c]] = opl[0x63 + op[c]] = 0xf0;  /* the fastest attack */
    opl[0x80 + op[c]] = opl[0x83 + op[c]] = 0x0f;
    opl[0xa0 + c] = fnum;
    opl[0xb0 + c] = 0x31;
    keyon[c]++;
}

static int fm_voiced(const struct fm_voice *voice, int c)
{
    for (int i = 0; i < FM_VOICES; ++i) {
        if (voice[i].channel == c && voice[i].loop) return i;
    }
    return -1;
}

/* audio/fm_paula.c's voice selection: two channels layering one note (detuned by one F-number
 * unit) take one voice, louder by their summed power, so three other notes fit beside them;
 * a layer keyed on later does not take the voice from the layer it plays; and the voices go to
 * the loudest notes of all nine channels (a voice per three channels kept a quiet note of
 * channels 6-8 over a louder one). */
static void test_fmvoices(void)
{
    static uint8_t opl[256], keyon[FM_KEYS];
    struct fm_voice voice[FM_VOICES];
    fm_init(calloc(1, FM_POOL_BYTES), FM_POOL_BYTES);
    fm_note(opl, keyon, 0, 0x44, 0x10);
    fm_note(opl, keyon, 1, 0x45, 0x10);
    fm_note(opl, keyon, 2, 0x60, 0x10);
    fm_note(opl, keyon, 3, 0x80, 0x10);
    fm_note(opl, keyon, 4, 0xa0, 0x10);
    fm_field(opl, keyon, 0, voice);
    CHECK((fm_voiced(voice, 0) >= 0) != (fm_voiced(voice, 1) >= 0));
    CHECK(fm_voiced(voice, 2) >= 0 && fm_voiced(voice, 3) >= 0 && fm_voiced(voice, 4) >= 0);
    int layered = fm_voiced(voice, 0) >= 0 ? fm_voiced(voice, 0) : fm_voiced(voice, 1);
    CHECK(voice[layered].volume > voice[fm_voiced(voice, 2)].volume);

    memset(opl, 0, sizeof opl);
    memset(keyon, 0, sizeof keyon);
    fm_init(calloc(1, FM_POOL_BYTES), FM_POOL_BYTES);
    fm_note(opl, keyon, 0, 0x44, 0x10);
    fm_field(opl, keyon, 0, voice);
    int v0 = fm_voiced(voice, 0);
    CHECK(v0 >= 0);
    fm_note(opl, keyon, 1, 0x44, 0x08);         /* a louder layer of the same note, later */
    fm_field(opl, keyon, 0, voice);
    CHECK_EQ(fm_voiced(voice, 0), v0);
    CHECK(!voice[v0].restart);
    CHECK(fm_voiced(voice, 1) < 0);

    memset(opl, 0, sizeof opl);
    memset(keyon, 0, sizeof keyon);
    fm_init(calloc(1, FM_POOL_BYTES), FM_POOL_BYTES);
    fm_note(opl, keyon, 0, 0x44, 0x08);
    fm_note(opl, keyon, 1, 0x60, 0x08);
    fm_note(opl, keyon, 2, 0x80, 0x08);
    fm_note(opl, keyon, 3, 0xa0, 0x08);
    fm_note(opl, keyon, 6, 0xc0, 0x30);         /* 36 dB down */
    fm_field(opl, keyon, 0, voice);
    CHECK(fm_voiced(voice, 0) >= 0 && fm_voiced(voice, 1) >= 0 && fm_voiced(voice, 2) >= 0);
    CHECK(fm_voiced(voice, 3) >= 0 && fm_voiced(voice, 6) < 0);
    puts("fmvoices: a unison takes one voice, keeps its voice on the held layer, the loudest notes win");
}

/* audio/fm_paula.c's feedback loops: rendered with the modulator at the chip's rate, so one
 * feedback-7 patch at two pitches of one loop length (chip samples per loop sample 1.75 and 2)
 * renders two different loops, where a patch without feedback reuses its loop at a new period;
 * a short loop (64 bytes) at the chip's rate with feedback 3 and a full modulator, at its own
 * with the modulator 27 dB down, at the chip's again with feedback 7. Feedback 7 with a loud
 * modulator is noise: its loop holds 8 periods (25 ms at least), each unlike the first, and serves
 * a new pitch of its loop length. */
static void test_fmfeedback(void)
{
    static uint8_t opl[256], keyon[FM_KEYS];
    static int8_t first[128];
    struct fm_voice voice[FM_VOICES];
    /* feedback, modulator total level, chip rate, a block up (64 bytes): a modulator loud
     * enough for its feedback */
    static const int fbs[8][4] = {{7, 0, 1, 0}, {4, 0, 1, 0}, {4, 12, 0, 0}, {3, 0, 0, 0}, {0, 0, 0, 0},
                                  {3, 0, 1, 1}, {3, 36, 0, 1}, {7, 36, 1, 1}};
    for (int f = 0; f < 8; ++f) {
        int up = fbs[f][3] << 2, bytes = 128 >> fbs[f][3];
        int fb = fbs[f][0], noise = fb >= 6 && fbs[f][1] < 16;
        if (noise) bytes <<= 5;                 /* 32 periods of 126 clocks: 100 ms */
        memset(opl, 0, sizeof opl);
        memset(keyon, 0, sizeof keyon);
        fm_init(calloc(1, FM_POOL_BYTES), FM_POOL_BYTES);
        opl[0x20] = opl[0x23] = 0x21;           /* sustained, multiple 1 */
        opl[0x60] = opl[0x63] = 0xf0;           /* the fastest attack, full levels */
        opl[0x80] = opl[0x83] = 0x0f;
        opl[0xc0] = (uint8_t)(fb << 1);
        opl[0x40] = (uint8_t)fbs[f][1];         /* 9 dB: feedback 4 at the loop's own rate */
        opl[0xa0] = 0x24;
        opl[0xb0] = (uint8_t)(0x31 + up);       /* F-number 124h, block 4: 221 Hz, period 126 */
        keyon[0] = 1;
        fm_field(opl, keyon, 0, voice);
        int v = fm_voiced(voice, 0);
        CHECK(v >= 0);
        CHECK_EQ(voice[v].bytes, bytes);
        if (noise) {
            /* 32 periods: its energy about the 32nd of the loop's harmonics, not under the 4th */
            double lo = 0, hi = 0;
            for (int k = 1; k < 48; ++k) {
                double re = 0, im = 0;
                for (int n = 0; n < bytes; ++n) {
                    re += voice[v].loop[n] * cos(2 * 3.14159265358979 * k * n / bytes);
                    im += voice[v].loop[n] * sin(2 * 3.14159265358979 * k * n / bytes);
                }
                if (k < 4) lo += re * re + im * im; else hi += re * re + im * im;
            }
            CHECK(hi > 4 * lo);
            for (int k = 1; k < 32; ++k) CHECK(memcmp(voice[v].loop, voice[v].loop + 128 * k, 128) != 0);
        }
        memcpy(first, voice[v].loop, sizeof first);
        const int8_t *loop = voice[v].loop;
        uint32_t renders = fm_renders;
        opl[0xa0] = 0x00;                       /* F-number 100h: 194 Hz, period 143 */
        fm_field(opl, keyon, 0, voice);
        v = fm_voiced(voice, 0);
        CHECK(v >= 0);
        CHECK_EQ(voice[v].bytes, bytes);
        if (fbs[f][2] && !noise) {
            /* period 143: two chip samples a loop sample (RATE8_MAX), as loud as at 126 */
            long e0 = 0, e1 = 0;
            CHECK(fm_renders > renders);
            CHECK(memcmp(first, voice[v].loop, sizeof first) != 0);
            for (int n = 0; n < bytes; ++n) {
                e0 += first[n] * first[n];
                e1 += voice[v].loop[n] * voice[v].loop[n];
            }
            CHECK(e1 * 2 > e0 && e0 * 2 > e1);
        } else {
            CHECK_EQ(fm_renders, renders);
            CHECK(voice[v].loop == loop);
        }
    }
    {
        /* an additive noise loop whose carrier, multiple 15, turns hundreds of cycles a loop
         * (past 32 bits in the phase step's arithmetic): its sine at its pitch, 3323 Hz */
        static double cs[4096];
        memset(opl, 0, sizeof opl);
        memset(keyon, 0, sizeof keyon);
        fm_init(calloc(1, FM_POOL_BYTES), FM_POOL_BYTES);
        opl[0x20] = 0x21;
        opl[0x23] = 0x2f;
        opl[0x60] = opl[0x63] = 0xf0;
        opl[0x80] = opl[0x83] = 0x0f;
        opl[0xc0] = 0x0f;                       /* feedback 7, additive */
        opl[0xa0] = 0x24;
        opl[0xb0] = 0x31;
        keyon[0] = 1;
        fm_field(opl, keyon, 0, voice);
        int v = fm_voiced(voice, 0), bytes = voice[v].bytes, kmax = 0;
        CHECK(v >= 0 && bytes >= 1024 && bytes <= 4096);
        double best = 0, total = 0, want = 292.0 * 16 * 49716 / 1048576 * 15 * voice[v].period * bytes / 3546895;
        for (int n = 0; n < bytes; ++n) cs[n] = cos(2 * 3.14159265358979 * n / bytes);
        for (int k = 1; k < bytes / 2; ++k) {
            double re = 0, im = 0;
            for (int n = 0; n < bytes; ++n) {
                re += voice[v].loop[n] * cs[(long)k * n % bytes];
                im += voice[v].loop[n] * cs[((long)k * n + bytes * 3 / 4) % bytes];
            }
            total += re * re + im * im;
            if (re * re + im * im > best) {
                best = re * re + im * im;
                kmax = k;
            }
        }
        CHECK(fabs(kmax - want) <= 1);
        CHECK(best > 0.2 * total);
    }
    puts("fmfeedback: a feedback loop with a loud modulator follows the chip's rate; feedback 4 with a 9 dB softer one, feedback 3, and no feedback, a new period; a short loop's feedback 3 with its modulator 27 dB down too, feedback 7 not; feedback 7 loud, 32 unlike periods (100 ms), at a new pitch too; a chip-rate loop two chip samples a sample as loud as at less; an additive noise loop's carrier at multiple 15 at its pitch");
}

/* Channel c's pitch: F-number fnum (10 bits) and block, keyed on. */
static void fm_pitch(uint8_t *opl, int c, int fnum, int block)
{
    opl[0xa0 + c] = (uint8_t)fnum;
    opl[0xb0 + c] = (uint8_t)(0x20 | block << 2 | fnum >> 8);
}

static int fm_voices_on(const struct fm_voice *voice)
{
    int n = 0;
    for (int i = 0; i < FM_VOICES; ++i) n += voice[i].loop != 0;
    return n;
}

/* audio/fm_paula.c's noise hits: a noise note (feedback 7, its modulator loud) keyed in the last
 * HIT_FIELDS fields takes a voice before louder notes, the melody kept; past them and a fresh
 * note's fields a quieter hit competes by level, and the note it displaced comes back (not
 * late); of two hits struck together only the louder goes first. */
static void fm_hit(uint8_t *opl, uint8_t *keyon, int c, uint8_t fnum, uint8_t tl)
{
    static const uint8_t op[9] = {0, 1, 2, 8, 9, 10, 16, 17, 18};
    fm_note(opl, keyon, c, fnum, tl);
    opl[0x40 + op[c]] = 0x00;                   /* the modulator at full level */
    opl[0xc0 + c] = 0x0e;                       /* feedback 7, FM */
}

static void test_fmhits(void)
{
    static uint8_t opl[256], keyon[FM_KEYS];
    struct fm_voice voice[FM_VOICES];
    int d = -1;
    memset(opl, 0, sizeof opl);
    memset(keyon, 0, sizeof keyon);
    fm_init(calloc(1, FM_POOL_BYTES), FM_POOL_BYTES);
    fm_note(opl, keyon, 0, 0xc0, 0x00);         /* the melody */
    fm_note(opl, keyon, 1, 0x50, 0x00);
    fm_note(opl, keyon, 2, 0x60, 0x00);
    fm_note(opl, keyon, 3, 0x70, 0x00);
    for (int f = 0; f < 6; ++f) fm_field(opl, keyon, 0, voice);
    CHECK_EQ(fm_voices_on(voice), 4);
    fm_hit(opl, keyon, 4, 0x80, 0x08);          /* 6 dB under the notes */
    for (int f = 0; f < 3; ++f) {
        fm_field(opl, keyon, 0, voice);
        CHECK(fm_voiced(voice, 4) >= 0 && fm_voiced(voice, 0) >= 0);
    }
    for (int c = 1; c < 4; ++c) if (fm_voiced(voice, c) < 0) d = c;
    CHECK(d > 0);
    fm_field(opl, keyon, 0, voice);             /* then a fresh note's two fields (FRESH_FIELDS) */
    fm_field(opl, keyon, 0, voice);
    CHECK(fm_voiced(voice, 4) >= 0);
    fm_field(opl, keyon, 0, voice);             /* past them: the displaced note back */
    CHECK(fm_voiced(voice, 4) < 0 && fm_voiced(voice, d) >= 0);

    memset(opl, 0, sizeof opl);
    memset(keyon, 0, sizeof keyon);
    fm_init(calloc(1, FM_POOL_BYTES), FM_POOL_BYTES);
    fm_note(opl, keyon, 0, 0xc0, 0x00);
    fm_note(opl, keyon, 1, 0x50, 0x00);
    fm_note(opl, keyon, 2, 0x60, 0x00);
    fm_note(opl, keyon, 3, 0x70, 0x00);
    for (int f = 0; f < 6; ++f) fm_field(opl, keyon, 0, voice);
    fm_hit(opl, keyon, 4, 0x80, 0x08);          /* two hits at once (not one note's layers): the louder first */
    fm_hit(opl, keyon, 5, 0xa0, 0x0c);
    fm_field(opl, keyon, 0, voice);
    CHECK(fm_voiced(voice, 4) >= 0 && fm_voiced(voice, 5) < 0 && fm_voiced(voice, 0) >= 0);
    puts("fmhits: a noise hit 6 dB under four notes voiced for its three fields and two fresh, the melody kept, then the note it displaced back; of two hits the louder first");
}

/* audio/fm_paula.c's selection beyond level: the melody (the highest keyed note) keeps its voice
 * against a note 5 dB louder; a note that lost its voice and is no longer new does not come back
 * 7.5 dB louder than playing ones, nor with the melody's bonus, only 12 dB louder; a note keyed a
 * field before keeps its voice against a new one 5 dB louder; the melody quiet in its key-on's
 * field takes a voice the next field from fresh notes as loud; one instrument's sub-bass notes
 * (under 60 Hz) take one voice, the newest key-on's, its notes at 80 and 100 Hz two; of layers
 * keyed together the one loudest once the attacks end leads; a note's attack is judged half a
 * field on, a moderate attack voiced in its key-on's field. */
static void test_fmselect(void)
{
    static uint8_t opl[256], keyon[FM_KEYS];
    struct fm_voice voice[FM_VOICES];
#define FRESH_START() do { memset(opl, 0, sizeof opl); memset(keyon, 0, sizeof keyon); \
        fm_init(calloc(1, FM_POOL_BYTES), FM_POOL_BYTES); } while (0)
    /* the melody kept */
    FRESH_START();
    fm_note(opl, keyon, 0, 0xc0, 0x10);
    fm_note(opl, keyon, 1, 0x40, 0x06);
    fm_note(opl, keyon, 2, 0x50, 0x06);
    fm_note(opl, keyon, 3, 0x60, 0x06);
    for (int f = 0; f < 6; ++f) fm_field(opl, keyon, 0, voice);
    CHECK(fm_voiced(voice, 0) >= 0);
    fm_note(opl, keyon, 4, 0x80, 0x09);         /* 5 dB over the melody, lower */
    fm_field(opl, keyon, 0, voice);
    CHECK(fm_voiced(voice, 0) >= 0 && fm_voiced(voice, 4) < 0);

    /* a note no longer new does not come in late, melody or not, unless well louder */
    FRESH_START();
    fm_note(opl, keyon, 0, 0x40, 0x10);
    fm_note(opl, keyon, 1, 0x50, 0x10);
    fm_note(opl, keyon, 2, 0x60, 0x10);
    fm_note(opl, keyon, 3, 0x70, 0x10);
    fm_note(opl, keyon, 4, 0xc0, 0x1a);         /* the highest, 7.5 dB under the rest */
    for (int f = 0; f < 6; ++f) {
        fm_field(opl, keyon, 0, voice);
        CHECK(fm_voiced(voice, 4) < 0);
    }
    for (int tl = 0x19; tl >= 0x06; --tl) {     /* to 7.5 dB over them, 0.75 dB a field (no ramp's jump) */
        opl[0x43 + 9] = (uint8_t)tl;
        fm_field(opl, keyon, 0, voice);
        CHECK(fm_voiced(voice, 4) < 0);
    }
    opl[0x43 + 9] = 0x00;                       /* 12 dB over them */
    fm_field(opl, keyon, 0, voice);
    CHECK(fm_voiced(voice, 4) >= 0);

    /* a fresh note kept */
    FRESH_START();
    fm_note(opl, keyon, 0, 0xc0, 0x00);
    fm_note(opl, keyon, 1, 0x50, 0x00);
    fm_note(opl, keyon, 2, 0x60, 0x00);
    for (int f = 0; f < 6; ++f) fm_field(opl, keyon, 0, voice);
    fm_note(opl, keyon, 3, 0x40, 0x10);
    fm_field(opl, keyon, 0, voice);
    CHECK(fm_voiced(voice, 3) >= 0);
    fm_note(opl, keyon, 4, 0x48, 0x09);         /* a field on, 5 dB louder */
    fm_field(opl, keyon, 0, voice);
    CHECK(fm_voiced(voice, 3) >= 0 && fm_voiced(voice, 4) < 0);

    /* the melody quiet in its key-on's field (a driver's update split by the field read) voiced
     * the next field against fresh notes as loud */
    FRESH_START();
    fm_note(opl, keyon, 0, 0x50, 0x00);
    fm_note(opl, keyon, 1, 0x60, 0x00);
    fm_note(opl, keyon, 2, 0x70, 0x00);
    fm_note(opl, keyon, 3, 0x80, 0x00);
    fm_note(opl, keyon, 4, 0xc0, 0x0c);         /* the highest, 9 dB under them: not voiced */
    fm_field(opl, keyon, 0, voice);
    CHECK(fm_voiced(voice, 4) < 0);
    opl[0x43 + 9] = 0x00;                       /* a field on, as loud as them */
    fm_field(opl, keyon, 0, voice);
    CHECK(fm_voiced(voice, 4) >= 0);
    for (int f = 0; f < 4; ++f) fm_field(opl, keyon, 0, voice);
    CHECK(fm_voiced(voice, 4) >= 0);

    /* sub-bass: one voice, the newest note's */
    FRESH_START();
    fm_note(opl, keyon, 0, 0, 0x00);
    fm_note(opl, keyon, 1, 0, 0x00);
    fm_pitch(opl, 0, 422, 1);                   /* 40 Hz */
    fm_pitch(opl, 1, 527, 1);                   /* 50 Hz */
    fm_field(opl, keyon, 0, voice);
    CHECK_EQ(fm_voices_on(voice), 1);
    CHECK((fm_layers[0] | fm_layers[1]) == 3);
    fm_field(opl, keyon, 0, voice);
    fm_note(opl, keyon, 2, 0, 0x00);
    fm_pitch(opl, 2, 474, 1);                   /* 45 Hz */
    fm_field(opl, keyon, 0, voice);
    CHECK_EQ(fm_voices_on(voice), 1);
    CHECK(fm_voiced(voice, 2) >= 0 && voice[fm_voiced(voice, 2)].restart);
    FRESH_START();
    fm_note(opl, keyon, 0, 0, 0x00);
    fm_note(opl, keyon, 1, 0, 0x00);
    fm_pitch(opl, 0, 843, 1);                   /* 80 Hz */
    fm_pitch(opl, 1, 527, 2);                   /* 100 Hz */
    fm_field(opl, keyon, 0, voice);
    CHECK_EQ(fm_voices_on(voice), 2);

    /* layers keyed together: the one loudest past the attacks leads */
    FRESH_START();
    fm_note(opl, keyon, 0, 0x44, 0x08);
    fm_note(opl, keyon, 1, 0x44, 0x00);         /* 6 dB louder... */
    opl[0x63 + 1] = 0x60;                       /* ...its attack slower: under the other in its key-on's field */
    fm_field(opl, keyon, 0, voice);
    CHECK(fm_voiced(voice, 1) >= 0 && fm_voiced(voice, 0) < 0 && (fm_layers[1] & 1));

    /* an attack judged half a field on: voiced in its key-on's field, its loop with its
     * modulator's (a pure sine without) */
    FRESH_START();
    fm_note(opl, keyon, 0, 0x44, 0x00);
    opl[0x40] = 0x00;
    opl[0x60] = opl[0x63] = 0x60;
    fm_field(opl, keyon, 0, voice);
    int v = fm_voiced(voice, 0);
    CHECK(v >= 0 && voice[v].volume > 0);
    {
        double best = 0, total = 0;
        int n = voice[v].bytes;
        for (int k = 1; k < n / 2; ++k) {
            double re = 0, im = 0;
            for (int i = 0; i < n; ++i) {
                re += voice[v].loop[i] * cos(2 * 3.14159265358979 * k * i / n);
                im += voice[v].loop[i] * sin(2 * 3.14159265358979 * k * i / n);
            }
            total += re * re + im * im;
            best = re * re + im * im > best ? re * re + im * im : best;
        }
        CHECK(best < 0.9 * total);
    }
#undef FRESH_START
    puts("fmselect: the melody kept against a note 5 dB louder; a note no longer new not late unless 12 dB louder; a fresh note kept; the melody quiet at its key-on voiced the next field; sub-bass one voice, the newest's, 80 and 100 Hz two; layers led by the loudest past the attacks; an attack judged half a field on");
}

/* Energy of loop bin k (cycles a loop). */
static double fm_bin(const struct fm_voice *v, int k)
{
    double re = 0, im = 0;
    for (int i = 0; i < v->bytes; ++i) {
        re += v->loop[i] * cos(2 * 3.14159265358979 * k * i / v->bytes);
        im += v->loop[i] * sin(2 * 3.14159265358979 * k * i / v->bytes);
    }
    return re * re + im * im;
}

/* audio/fm_paula.c's octave pairs: one instrument keyed on two channels an octave apart in one
 * field takes one voice, the lower's, its loop both notes at their levels (the upper's 6 dB
 * under: its partial 6 dB under), the louder's level 6 dB up for the composite's halving; two
 * octaves apart too; not a fifth apart, another instrument (another attack) or keyed a field
 * apart; the pair ends when one is keyed without the other. */
static void test_fmoctave(void)
{
    static uint8_t opl[256], keyon[FM_KEYS];
    struct fm_voice voice[FM_VOICES];
    for (int t = 0; t < 7; ++t) {
        memset(opl, 0, sizeof opl);
        memset(keyon, 0, sizeof keyon);
        fm_init(calloc(1, FM_POOL_BYTES), FM_POOL_BYTES);
        fm_note(opl, keyon, 0, 0x44, 0x08);
        if (t != 5) fm_note(opl, keyon, 1, 0x44, t == 1 ? 0x10 : 0x08);
        fm_pitch(opl, 1, t == 3 ? 0x1e6 : 0x144, t == 3 ? 4 : t == 2 ? 6 : 5);
        if (t == 4) opl[0x63 + 1] = 0xe0;       /* another attack: another instrument */
        if (t == 5) opl[0xb1] = 0;
        fm_field(opl, keyon, 0, voice);
        if (t == 5) {                           /* keyed a field later */
            fm_note(opl, keyon, 1, 0x44, 0x08);
            fm_pitch(opl, 1, 0x144, 5);
            fm_field(opl, keyon, 0, voice);
        }
        int v = fm_voiced(voice, 0);
        CHECK(v >= 0);
        if (t >= 3 && t <= 5) {
            CHECK_EQ(fm_voices_on(voice), 2);
            continue;
        }
        CHECK_EQ(fm_voices_on(voice), 1);
        CHECK(fm_layers[0] == 3 && fm_layers[1] == 0);
        double e1 = fm_bin(&voice[v], 1), eu = fm_bin(&voice[v], t == 2 ? 4 : 2);
        if (t == 1) CHECK(eu > 0.2 * e1 && eu < 0.32 * e1);
        else CHECK(eu > 0.8 * e1 && eu < 1.25 * e1);
        if (t == 0) CHECK_EQ(voice[v].volume, 64);       /* both 6 dB down, the composite halved */
        if (t == 6) {
            keyon[0]++;                         /* the lower keyed alone: two notes again */
            fm_field(opl, keyon, 0, voice);
            CHECK_EQ(fm_voices_on(voice), 2);
            CHECK(fm_layers[0] == 1 && fm_layers[1] == 2);
        }
    }
    puts("fmoctave: an octave pair one voice, both notes in its loop at their levels, 6 dB up for the halving; two octaves too; not a fifth, another instrument or a field apart; ended by a key-on alone");
}

/* audio/fm_paula.c's loop lengths: a carrier with vibrato takes a loop 3 clocks above PERIOD_MIN;
 * a held note's falling pitch keeps its loop to 8 clocks past twice PERIOD_MIN; a chip-rate loop
 * keeps its render through an eighth's move of its rate; a noise loop through 2.25 dB of its
 * modulator's level (6 dB steps), not 9 dB. */
static void test_fmlooplen(void)
{
    static uint8_t opl[256], keyon[FM_KEYS];
    struct fm_voice voice[FM_VOICES];
    for (int f = 0; f < 4; ++f) {
        static const uint8_t fbs[4] = {0, 0, 4, 7};
        memset(opl, 0, sizeof opl);
        memset(keyon, 0, sizeof keyon);
        fm_init(calloc(1, FM_POOL_BYTES), FM_POOL_BYTES);
        opl[0x20] = opl[0x23] = 0x21;           /* sustained, multiple 1 */
        if (f == 0) opl[0x23] |= 0x40;          /* the carrier's vibrato */
        opl[0x60] = opl[0x63] = 0xf0;
        opl[0x80] = opl[0x83] = 0x0f;
        opl[0xc0] = (uint8_t)(fbs[f] << 1);
        opl[0xa0] = 0x24;
        opl[0xb0] = 0x31;                       /* F-number 124h, block 4: period 126 at 128 bytes */
        keyon[0] = 1;
        fm_field(opl, keyon, 0, voice);
        int v = fm_voiced(voice, 0);
        CHECK(v >= 0);
        if (f == 0) {                           /* 126 under PERIOD_MIN + 3: a loop of half the length */
            CHECK_EQ(voice[v].bytes, 64);
            CHECK(voice[v].period >= 248 && voice[v].period <= 256);
            continue;
        }
        CHECK_EQ(voice[v].bytes, f == 3 ? 4096 : 128);
        const int8_t *loop = voice[v].loop;
        uint32_t renders = fm_renders;
        if (f == 1) {
            opl[0xa0] = 0x93;                   /* F-number 93h... */
            opl[0xb0] = 0x30;                   /* ...period 248: kept, under 2 * 124 + 8 */
            fm_field(opl, keyon, 0, voice);
            v = fm_voiced(voice, 0);
            CHECK(v >= 0 && voice[v].loop == loop && voice[v].bytes == 128 && voice[v].period == 248);
            opl[0xa0] = 0x8c;                   /* period 260: twice as long a loop */
            fm_field(opl, keyon, 0, voice);
            v = fm_voiced(voice, 0);
            CHECK(v >= 0 && voice[v].bytes == 256);
        } else if (f == 2) {
            opl[0xa0] = 0x15;                   /* F-number 115h: period 132, an eighth more chip rate */
            fm_field(opl, keyon, 0, voice);
            v = fm_voiced(voice, 0);
            CHECK(v >= 0 && voice[v].loop == loop && voice[v].period == 132);
            CHECK_EQ(fm_renders, renders);
        } else {
            opl[0x40] = 3;                      /* the noise's modulator 2.25 dB down: its loop */
            fm_field(opl, keyon, 0, voice);
            v = fm_voiced(voice, 0);
            CHECK(v >= 0 && voice[v].loop == loop);
            CHECK_EQ(fm_renders, renders);
            opl[0x40] = 12;                     /* 9 dB down: another */
            fm_field(opl, keyon, 0, voice);
            v = fm_voiced(voice, 0);
            CHECK(v >= 0 && voice[v].loop != loop);
            CHECK(fm_renders > renders);
        }
    }
    puts("fmlooplen: a vibrato carrier's loop 3 clocks above PERIOD_MIN, a falling pitch's kept to 2 * PERIOD_MIN + 8, a chip-rate loop through an eighth of its rate, a noise loop through 2.25 dB of its modulator");
}

/* audio/fm_paula.c's key-on field: a note with an instant attack plays its first field at its
 * envelope's power mean from the peak (the stretch between its key-on and the field), not at
 * the level it has decayed to by mid-field, nor the whole field at its peak; the next field at
 * that one's middle. A hit falling 21 dB to its sustain level within a few ms: well under. */
static void test_fmpeak(void)
{
    static uint8_t opl[256], keyon[FM_KEYS];
    struct fm_voice voice[FM_VOICES];
    fm_init(calloc(1, FM_POOL_BYTES), FM_POOL_BYTES);
    opl[0x20] = opl[0x23] = 0x01;               /* percussive, multiple 1 */
    opl[0x40] = 0x3f;                           /* the modulator silent */
    opl[0x60] = opl[0x63] = 0xf8;               /* instant attack, decay 8: about 6 dB a field */
    opl[0x80] = opl[0x83] = 0xff;
    opl[0xa0] = 0x44;
    opl[0xb0] = 0x31;
    keyon[0] = 1;
    fm_field(opl, keyon, 0, voice);
    int v = fm_voiced(voice, 0);
    CHECK(v >= 0);
    int first = voice[v].volume;
    CHECK(first > 36 && first < 56);
    fm_field(opl, keyon, 0, voice);
    v = fm_voiced(voice, 0);
    CHECK(v >= 0 && voice[v].volume < first && voice[v].volume < 36);
    /* the hit: decay 12 to sustain level 7 (21 dB), then released at rate 1 */
    fm_init(calloc(1, FM_POOL_BYTES), FM_POOL_BYTES);
    opl[0x60] = opl[0x63] = 0xfc;
    opl[0x80] = opl[0x83] = 0x71;
    keyon[0] = 1;
    fm_field(opl, keyon, 0, voice);
    v = fm_voiced(voice, 0);
    CHECK(v >= 0 && voice[v].volume > 8 && voice[v].volume < 28);
    puts("fmpeak: a fast-decaying note's key-on field at its power mean from the peak, the next at its middle; a hit's few ms at its peak well under the peak");
}

/* FM_FIELD_LFO: a sustained note under deep tremolo and vibrato (BDh C0h) moves its period with
 * the carrier's VIB and its volume with its AM over the fields; without them both hold. */
static void fmlfo_note(int am, int vib, int *periods, int *volumes)
{
    static uint8_t opl[256], keyon[FM_KEYS];
    struct fm_voice voice[FM_VOICES];
    int pmin = 1 << 30, pmax = 0, vmin = 1 << 30, vmax = 0;
    memset(opl, 0, sizeof opl);
    memset(keyon, 0, sizeof keyon);
    fm_init(calloc(1, FM_POOL_BYTES), FM_POOL_BYTES);
    opl[0x20] = 0x21;
    opl[0x23] = (uint8_t)(0x21 | (am ? 0x80 : 0) | (vib ? 0x40 : 0));
    opl[0x40] = 0x3f;
    opl[0x60] = opl[0x63] = 0xf0;               /* instant attack, no decay: the level holds */
    opl[0x80] = opl[0x83] = 0x0f;
    opl[0xa0] = 0xff;
    opl[0xb0] = 0x33;                           /* F-number 3FFh: the vibrato's widest range */
    opl[0xbd] = 0xc0;
    keyon[0] = 1;
    for (int f = 0; f < 50; ++f) {
        fm_field(opl, keyon, 0, voice);
        int v = fm_voiced(voice, 0);
        CHECK(v >= 0);
        if (f < 2) continue;
        if (voice[v].period < pmin) pmin = voice[v].period;
        if (voice[v].period > pmax) pmax = voice[v].period;
        if (voice[v].volume < vmin) vmin = voice[v].volume;
        if (voice[v].volume > vmax) vmax = voice[v].volume;
    }
    *periods = pmax - pmin;
    *volumes = vmax - vmin;
}

/* fm_layers: two channels in unison play as one voice whose layers are both; a third at another
 * pitch its own; the member another plays none. */
static void test_fmlayers(void)
{
    static uint8_t opl[256], keyon[FM_KEYS];
    struct fm_voice voice[FM_VOICES];
    fm_init(calloc(1, FM_POOL_BYTES), FM_POOL_BYTES);
    for (int c = 0; c < 3; ++c) {
        uint8_t m = (uint8_t)((c / 3) * 8 + c % 3);
        opl[0x20 + m] = opl[0x23 + m] = 0x21;
        opl[0x40 + m] = 0x3f;
        opl[0x60 + m] = opl[0x63 + m] = 0xf0;
        opl[0x80 + m] = opl[0x83 + m] = 0x0f;
        opl[0xa0 + c] = c == 2 ? 0x80 : 0x41;
        opl[0xb0 + c] = 0x32;
        keyon[c] = 1;
    }
    fm_field(opl, keyon, 0, voice);
    int a = fm_voiced(voice, 0) >= 0 ? 0 : 1, b = fm_voiced(voice, 2);
    CHECK(fm_voiced(voice, 0) < 0 || fm_voiced(voice, 1) < 0);
    CHECK_EQ(fm_layers[a], 3u);
    CHECK_EQ(fm_layers[1 - a], 0u);
    CHECK(b >= 0);
    CHECK_EQ(fm_layers[2], 4u);
    opl[0x23 + 1] = 0x22;                       /* channel 1 another instrument on the same note */
    fm_field(opl, keyon, 0, voice);
    CHECK_EQ(fm_layers[0], 1u);
    CHECK_EQ(fm_layers[1], 2u);
    puts("fmlayers: a unison voice's layers its group's channels, a single note's its own, another instrument on the note not a layer");
}

static void test_fmlfo(void)
{
#if FM_FIELD_LFO
    int dp, dv;
    fmlfo_note(0, 0, &dp, &dv);
    CHECK_EQ(dp, 0);
    CHECK_EQ(dv, 0);
    fmlfo_note(0, 1, &dp, &dv);
    CHECK(dp > 0);
    CHECK_EQ(dv, 0);
    fmlfo_note(1, 0, &dp, &dv);
    CHECK_EQ(dp, 0);
    CHECK(dv >= 8);                             /* deep tremolo: 4.8 dB, a third of the volume */
    puts("fmlfo: deep vibrato moves a VIB carrier's period, deep tremolo an AM operator's volume");
#else
    puts("fmlfo: FM_FIELD_LFO 0, nothing to check");
#endif
}

/* Rhythm-mode drum patches: bass drum (channel 6, connection 1), hi-hat (channel 7's
 * modulator), snare (its carrier), percussive with instant attacks; rhythm mode on. */
static void fm_drum_regs(uint8_t *opl)
{
    opl[0x20 + 0x10] = opl[0x20 + 0x13] = 0x01;
    opl[0x20 + 0x11] = opl[0x20 + 0x14] = 0x01;
    opl[0x40 + 0x10] = 0x3f;
    opl[0x40 + 0x13] = opl[0x40 + 0x11] = opl[0x40 + 0x14] = 0x00;
    opl[0x60 + 0x10] = opl[0x60 + 0x13] = opl[0x60 + 0x11] = opl[0x60 + 0x14] = 0xf6;
    opl[0x80 + 0x10] = opl[0x80 + 0x13] = opl[0x80 + 0x11] = opl[0x80 + 0x14] = 0x48;
    opl[0xc6] = 0x01;
    opl[0xa6] = 0x50;
    opl[0xb6] = 0x05;
    opl[0xa7] = 0x00;
    opl[0xb7] = 0x0a;
    opl[0xa8] = 0x00;
    opl[0xb8] = 0x0a;
    opl[0xbd] = 0x20;
}

/* Drum bits m (hi-hat 1, cymbal 2, tom 4, snare 8, bass drum 10h) struck: BDh's bits rising,
 * counted as rt_entry.s counts them. */
static void fm_strike(uint8_t *opl, uint8_t *keyon, uint8_t m)
{
    opl[0xbd] = (uint8_t)(0x20 | m);
    keyon[FM_DRUMS]++;
    for (int b = 0; b < 5; ++b) {
        if (m >> b & 1) keyon[FM_DRUMS + 1 + b]++;
    }
}

#if FM_RHYTHM && FM_DRUM_LEVEL_SHIFT
/* FM_DRUM_LEVEL_SHIFT 1 (the EMS build's config): a drum's sample at half fmdrums' level (the
 * soft clip's 127 halved), drums struck together summed below the int8 limits */
static void test_fmdrumlevel(void)
{
    static uint8_t opl[256], keyon[FM_KEYS];
    struct fm_voice voice[FM_VOICES];
    fm_init(calloc(1, FM_POOL_BYTES), FM_POOL_BYTES);
    fm_drum_regs(opl);
    fm_strike(opl, keyon, 0x10);
    fm_field(opl, keyon, 0, voice);
    int v = fm_voiced(voice, FM_DRUMS), peak = 0;
    CHECK(v >= 0);
    for (int i = 0; i < voice[v].bytes; ++i) peak = abs(voice[v].loop[i]) > peak ? abs(voice[v].loop[i]) : peak;
    CHECK(peak > 32 && peak <= 127 >> FM_DRUM_LEVEL_SHIFT);
    opl[0xbd] = 0x20;
    fm_field(opl, keyon, 0, voice);
    fm_strike(opl, keyon, 0x11);
    fm_field(opl, keyon, 0, voice);
    v = fm_voiced(voice, FM_DRUMS);
    CHECK(v >= 0 && voice[v].restart);
    peak = 0;
    for (int i = 0; i < voice[v].bytes; ++i) peak = abs(voice[v].loop[i]) > peak ? abs(voice[v].loop[i]) : peak;
    CHECK(peak > 32 && peak < 127);
    puts("fmdrumlevel: FM_DRUM_LEVEL_SHIFT 1 halves a drum's sample, drums struck together sum unclipped");
}
#endif

/* FM_RHYTHM 0: rhythm mode set in BDh and drums struck play nothing, and channel 7 keyed on
 * plays its note as a melodic channel (the DSP build's config) */
static void test_fmnorhythm(void)
{
#if FM_RHYTHM
    puts("fmnorhythm: FM_RHYTHM 1, nothing to check");
#else
    static uint8_t opl[256], keyon[FM_KEYS];
    struct fm_voice voice[FM_VOICES];
    fm_init(calloc(1, FM_POOL_BYTES), FM_POOL_BYTES);
    fm_drum_regs(opl);
    fm_strike(opl, keyon, 0x11);
    fm_field(opl, keyon, 0, voice);
    CHECK(fm_voiced(voice, FM_DRUMS) < 0);
    opl[0xb7] |= 0x20;
    keyon[7]++;
    fm_field(opl, keyon, 0, voice);
    CHECK(fm_voiced(voice, FM_DRUMS) < 0);
    CHECK(fm_voiced(voice, 7) >= 0);
    puts("fmnorhythm: FM_RHYTHM 0, rhythm mode's drums silent, channel 7 melodic");
#endif
}

/* audio/fm_paula.c's rhythm mode: drums struck in one field play as one sample on one voice
 * (channel FM_DRUMS) at the chip's rate / 3, once (silent samples after its sound, the voice
 * silenced before Paula would wrap), continuing without a restart; a drum struck at another
 * level reuses its sample at a lower volume; the samples the doubled drums' (four times the peak,
 * soft-clipped), drums struck together summed, a drum ranked for a voice at its doubled level;
 * five drums beside three notes take one voice; without rhythm mode no drums. */
static void test_fmdrums(void)
{
    static uint8_t opl[256], keyon[FM_KEYS];
    struct fm_voice voice[FM_VOICES];
    fm_init(calloc(1, FM_POOL_BYTES), FM_POOL_BYTES);
    fm_drum_regs(opl);
    fm_strike(opl, keyon, 0x11);
    fm_field(opl, keyon, 0, voice);
    int v = fm_voiced(voice, FM_DRUMS), n = 0;
    CHECK(v >= 0);
    for (int i = 0; i < FM_VOICES; ++i) n += voice[i].loop != 0;
    CHECK_EQ(n, 1);
    CHECK(voice[v].restart);
    CHECK_EQ(voice[v].period, 214);
    CHECK(voice[v].bytes > 2000);
    int peak = 0, tail = 0;
    for (int i = 0; i < 400; ++i) peak = abs(voice[v].loop[i]) > peak ? abs(voice[v].loop[i]) : peak;
    for (int i = voice[v].bytes - 600; i < voice[v].bytes; ++i) tail |= voice[v].loop[i];
    CHECK(peak > 64);
    CHECK_EQ(tail, 0);
    long mean = 0;                              /* the doubled drums, a sample at four times its peak (soft-clipped) */
    for (int i = 0; i < 2000; ++i) mean += abs(voice[v].loop[i]);
    CHECK(mean / 2000 > 62);
    int lf = 0;                                 /* summed, not one drum: the bass drum's low frequencies */
    for (int i = 0; i + 32 <= 2000; i += 32) {
        int w = 0;
        for (int j = 0; j < 32; ++j) w += voice[v].loop[i + j];
        lf = abs(w) > lf ? abs(w) : lf;
    }
    CHECK(lf > 3200);
    const int8_t *loop = voice[v].loop;
    int fields = 1, bytes = voice[v].bytes;
    for (;;) {                                  /* the keys held: its whole sample */
        fm_field(opl, keyon, 0, voice);
        if (fm_voiced(voice, FM_DRUMS) < 0) {
            for (int i = 0; i < FM_VOICES; ++i) CHECK(voice[i].channel != FM_DRUMS);   /* no voice held */
            break;
        }
        CHECK(!voice[fm_voiced(voice, FM_DRUMS)].restart && voice[fm_voiced(voice, FM_DRUMS)].loop == loop);
        CHECK(++fields < 200);
    }
    CHECK(fields * 331 >= bytes - 666 - 3 * 331 && fields * 331 < bytes);   /* silent before Paula wraps */
    opl[0xbd] = 0x20;

    fm_strike(opl, keyon, 0x01);
    fm_field(opl, keyon, 0, voice);
    v = fm_voiced(voice, FM_DRUMS);
    CHECK(v >= 0 && voice[v].restart);
    loop = voice[v].loop;
    uint8_t loud = voice[v].volume;
    uint32_t renders = fm_renders;
    opl[0xbd] = 0x20;
    fm_field(opl, keyon, 0, voice);
    opl[0x40 + 0x11] = 0x10;                    /* 12 dB down: the volume 12 dB (the doubling the sample's) */
    fm_strike(opl, keyon, 0x01);
    fm_field(opl, keyon, 0, voice);
    v = fm_voiced(voice, FM_DRUMS);
    CHECK(v >= 0 && voice[v].restart && voice[v].loop == loop);
    CHECK_EQ(fm_renders, renders);
    CHECK(voice[v].volume < loud / 3 && voice[v].volume > loud / 5);

    memset(opl, 0, sizeof opl);
    memset(keyon, 0, sizeof keyon);
    fm_init(calloc(1, FM_POOL_BYTES), FM_POOL_BYTES);
    fm_note(opl, keyon, 0, 0x44, 0x10);
    fm_note(opl, keyon, 1, 0x60, 0x10);
    fm_note(opl, keyon, 2, 0x80, 0x10);
    fm_drum_regs(opl);
    fm_strike(opl, keyon, 0x1f);
    fm_field(opl, keyon, 0, voice);
    CHECK(fm_voiced(voice, 0) >= 0 && fm_voiced(voice, 1) >= 0 && fm_voiced(voice, 2) >= 0);
    CHECK(fm_voiced(voice, FM_DRUMS) >= 0);

    /* a sustained hi-hat held: its sample ends at its longest, the voice silent before Paula wraps */
    memset(opl, 0, sizeof opl);
    memset(keyon, 0, sizeof keyon);
    fm_init(calloc(1, FM_POOL_BYTES), FM_POOL_BYTES);
    fm_drum_regs(opl);
    opl[0x20 + 0x11] = 0x21;
    fm_strike(opl, keyon, 0x01);
    fm_field(opl, keyon, 0, voice);
    v = fm_voiced(voice, FM_DRUMS);
    CHECK(v >= 0);
    bytes = voice[v].bytes;
    for (fields = 1; fm_voiced(voice, FM_DRUMS) >= 0 && fields < 200; ++fields) fm_field(opl, keyon, 0, voice);
    CHECK(fields * 331 < bytes + 331);

    /* a drum's level for a voice is its doubled output's: the hi-hat at a note's total level
     * sounds 6 dB over it and takes a voice from four held notes (held past the fresh notes'
     * fields) */
    memset(opl, 0, sizeof opl);
    memset(keyon, 0, sizeof keyon);
    fm_init(calloc(1, FM_POOL_BYTES), FM_POOL_BYTES);
    fm_note(opl, keyon, 0, 0x44, 0x08);
    fm_note(opl, keyon, 1, 0x60, 0x08);
    fm_note(opl, keyon, 2, 0x80, 0x08);
    fm_note(opl, keyon, 3, 0xa0, 0x08);
    fm_drum_regs(opl);
    opl[0x40 + 0x11] = 0x08;
    opl[0xbd] = 0x20;
    for (int f = 0; f < 6; ++f) fm_field(opl, keyon, 0, voice);
    CHECK(fm_voiced(voice, FM_DRUMS) < 0);
    fm_strike(opl, keyon, 0x01);
    fm_field(opl, keyon, 0, voice);
    CHECK(fm_voiced(voice, FM_DRUMS) >= 0);

    /* drums that lost their voice to a louder note do not come back in mid-sample */
    memset(opl, 0, sizeof opl);
    memset(keyon, 0, sizeof keyon);
    fm_init(calloc(1, FM_POOL_BYTES), FM_POOL_BYTES);
    fm_note(opl, keyon, 0, 0x44, 0x08);
    fm_note(opl, keyon, 1, 0x60, 0x08);
    fm_note(opl, keyon, 2, 0x80, 0x08);
    fm_drum_regs(opl);
    opl[0x40 + 0x11] = 0x18;                    /* the hi-hat 12 dB under the notes */
    fm_strike(opl, keyon, 0x01);
    fm_field(opl, keyon, 0, voice);
    CHECK(fm_voiced(voice, FM_DRUMS) >= 0);
    fm_note(opl, keyon, 3, 0xa0, 0x08);
    fm_field(opl, keyon, 0, voice);
    CHECK(fm_voiced(voice, FM_DRUMS) < 0 && fm_voiced(voice, 3) >= 0);
    opl[0xb3] = 0x11;                           /* that note off: released at once */
    for (int f = 0; f < 4; ++f) {
        fm_field(opl, keyon, 0, voice);
        CHECK(fm_voiced(voice, FM_DRUMS) < 0);
    }

    memset(opl, 0, sizeof opl);
    memset(keyon, 0, sizeof keyon);
    fm_init(calloc(1, FM_POOL_BYTES), FM_POOL_BYTES);
    fm_drum_regs(opl);
    fm_strike(opl, keyon, 0x11);
    opl[0xbd] = 0x11;                           /* rhythm mode off */
    fm_field(opl, keyon, 0, voice);
    CHECK(fm_voiced(voice, FM_DRUMS) < 0);
    puts("fmdrums: drums struck together one sample on one voice, played once, a softer strike its sample quieter");
}

/* audio/fm_paula.c's drum kit: sounds rendered at startup (fm_drum_kit) are the samples a
 * strike plays, the same bytes a strike would render, with no render or miss at the strike,
 * whatever its level; a sound the kit lacks its sound of that drum (a miss, no render); a
 * repeated sound kept once; a store too small keeps fewer; fm_drum_bytes
 * the store a sound takes; fm_init empties the kit. */
static void test_fmdrumkit(void)
{
    static uint8_t opl[256], keyon[FM_KEYS];
    static int8_t made[16384], store[32768];
    struct fm_voice voice[FM_VOICES];
    struct fm_drum_patch kit[3];
    int8_t *pool = calloc(1, FM_POOL_BYTES);
    fm_init(pool, FM_POOL_BYTES);
    fm_drum_regs(opl);
    fm_strike(opl, keyon, 0x01);
    fm_field(opl, keyon, 0, voice);
    int v = fm_voiced(voice, FM_DRUMS);
    CHECK(v >= 0);
    CHECK_EQ(fm_drum_misses, 1u);
    CHECK_EQ(fm_drum_renders, 1u);
    uint16_t hh = voice[v].bytes;
    CHECK(hh > 0 && hh <= sizeof made);
    memcpy(made, voice[v].loop, hh);
    fm_drum_patch_of(opl, 0, &kit[0]);
    kit[1] = kit[0];
    fm_drum_patch_of(opl, 4, &kit[2]);

    fm_init(pool, FM_POOL_BYTES);
    CHECK_EQ(fm_drum_bytes(&kit[0]), hh);
    uint16_t bd = fm_drum_bytes(&kit[2]);
    CHECK((uint32_t)hh + bd <= sizeof store);
    CHECK_EQ(fm_drum_kit(kit, 3, store, (uint32_t)hh + bd), 2);
    uint32_t renders = fm_renders;
    fm_strike(opl, keyon, 0x01);
    fm_field(opl, keyon, 0, voice);
    v = fm_voiced(voice, FM_DRUMS);
    CHECK(v >= 0);
    CHECK(voice[v].loop == store);
    CHECK_EQ(voice[v].bytes, hh);
    CHECK(!memcmp(store, made, hh));
    CHECK_EQ(fm_renders, renders);
    CHECK_EQ(fm_drum_misses, 0u);
    opl[0x40 + 0x11] = 0x10;                    /* the hi-hat softer: its level aside, the same sound */
    fm_strike(opl, keyon, 0x01);
    fm_field(opl, keyon, 0, voice);
    v = fm_voiced(voice, FM_DRUMS);
    CHECK(v >= 0 && voice[v].loop == store);
    fm_strike(opl, keyon, 0x10);
    fm_field(opl, keyon, 0, voice);
    v = fm_voiced(voice, FM_DRUMS);
    CHECK(v >= 0 && voice[v].loop == store + hh);
    CHECK_EQ(fm_renders, renders);
    CHECK_EQ(fm_drum_misses, 0u);
    opl[0x20 + 0x11] ^= 0x02;                   /* a hi-hat the kit lacks: its hi-hat, a miss, no render */
    fm_strike(opl, keyon, 0x01);
    fm_field(opl, keyon, 0, voice);
    v = fm_voiced(voice, FM_DRUMS);
    CHECK(v >= 0 && voice[v].loop == store);
    CHECK_EQ(fm_renders, renders);
    CHECK_EQ(fm_drum_misses, 1u);
    CHECK_EQ(fm_drum_renders, 0u);
    opl[0x20 + 0x11] ^= 0x02;

    fm_init(pool, FM_POOL_BYTES);
    CHECK_EQ(fm_drum_kit(kit, 3, store, (uint32_t)hh - 2), 0);
    CHECK_EQ(fm_drum_kit(kit, 3, store, hh), 1);
    fm_init(pool, FM_POOL_BYTES);
    memset(keyon, 0, sizeof keyon);
    fm_strike(opl, keyon, 0x01);
    fm_field(opl, keyon, 0, voice);
    CHECK_EQ(fm_drum_misses, 1u);
    CHECK_EQ(fm_drum_renders, 1u);
    free(pool);
    puts("fmdrumkit: the kit's samples a strike's, rendered at startup, no render at the strike, a sound it lacks its drum's");
}

/* audio/paula_out.c: the platform's Paula, recorded */
static struct po_channel po_regs[FM_VOICES];
static uint16_t po_dma_on, po_dma_log[16], po_dma_n, po_waited;
void plat_paula_dma(uint16_t dmacon)
{
    if (po_dma_n < 16) po_dma_log[po_dma_n++] = dmacon;
    if (dmacon & 0x8000) po_dma_on |= (uint16_t)(dmacon & 15);
    else po_dma_on &= (uint16_t)~dmacon;
}
void plat_paula_wait(uint16_t lines)
{
    po_waited = lines;
}

static void po_cmd(struct fm_voice *v, const int8_t *loop, uint8_t vol, uint8_t restart, int8_t ch)
{
    memset(v, 0, sizeof *v);
    v->loop = loop;
    v->bytes = 64;
    v->period = 200;
    v->volume = vol;
    v->restart = restart;
    v->channel = ch;
}

/* audio/paula_out.c: a field's commands at the vertical blank delay + 1 on; a key-on's restart
 * at its tick's time plus delay + 1.5 fields, from the first tick less than half a tick before
 * it (a slow timer: the tick nearest) or other interrupt at or after it, in a
 * DMA-off wait; deliveries held behind the ticks still find the tick they ran in; a restart
 * without an edge or without a kept tick at its field, one past its time late; a restart its
 * time never reached restarted with the newer command; steps a quarter field apart from the
 * start or the vertical blank; a sample's voice at the next vertical blank, the FM commands
 * made while it was lent never on it; a tick before its field's vertical blank ran counted in
 * the next field. */
static void test_paulaout(void)
{
    static int8_t silence[PO_SILENCE_BYTES], a[64], b[64], c[64], d[64], e[64];
    struct fm_voice v[FM_VOICES];
    uint8_t keyon[FM_KEYS] = {0};
    uint32_t at[FM_SOURCES] = {0};
    const uint16_t L = PO_LINES_PAL;
    memset(&po_stats, 0, sizeof po_stats);
    po_dma_n = 0;
    po_init(po_regs, silence, 1, 1);
    CHECK_EQ(fm_steps, 1);
    CHECK_EQ(fm_keep, 2);
    po_start();
    CHECK_EQ(po_dma_on, 15);
    CHECK(po_regs[0].lc == silence);
    for (int i = 0; i < FM_VOICES; ++i) po_cmd(&v[i], 0, 0, 0, -1);
    /* field 1: ticks 0-2 entered with deliveries 0-2, then the key-on in tick 1's delivery */
    po_vblank();                               /* T 313 */
    po_tick(0, 20);
    po_tick(1, 100);                           /* T 413 */
    po_tick(2, 180);
    po_cmd(&v[0], a, 40, 1, 2);
    v[0].steps = FM_STEPS;
    v[0].step[0] = (struct fm_step){a, 64, 40};
    v[0].step[1] = (struct fm_step){b, 64, 36};
    v[0].step[2] = (struct fm_step){b, 64, 32};
    v[0].step[3] = (struct fm_step){c, 64, 30};
    keyon[2] = 1;
    at[2] = 2;
    po_field(v, 0, keyon, at);                 /* window 3, start 413 + 2 L + L / 2 = 1195 */
    po_vblank();
    po_vblank();                               /* T 939: its window, not its time */
    CHECK_EQ(po_stats.restarts, 0u);
    po_tick(3, 150);                           /* T 1089: 106 lines before its time */
    CHECK_EQ(po_stats.restarts, 0u);
    po_dma_n = 0;
    po_tick(4, 250);                           /* T 1189: 6 lines before, within half a tick */
    CHECK_EQ(po_stats.restarts, 1u);
    CHECK_EQ(po_stats.timed, 1u);
    CHECK_EQ(po_stats.lines_max, 0u);
    CHECK_EQ(po_dma_n, 2);
    CHECK_EQ(po_dma_log[0], 1);
    CHECK_EQ(po_dma_log[1], 0x8001);
    CHECK(po_regs[0].lc == a);
    CHECK_EQ(po_regs[0].vol, 40);
    CHECK_EQ(po_regs[0].per, 200);
    /* steps a quarter field apart from the start */
    po_vblank();                               /* T 1252: 63 lines in, step 0 */
    CHECK(po_regs[0].lc == a);
    po_step(30);                               /* T 1282: step 1 */
    CHECK(po_regs[0].lc == b);
    CHECK_EQ(po_regs[0].vol, 36);
    po_step(200);                              /* T 1452: 263 lines in, step 3 */
    CHECK(po_regs[0].lc == c);
    CHECK_EQ(po_regs[0].vol, 30);
    {   /* nothing queued or due: a step or tick does not scan the queue */
        uint32_t scans = po_stats.scans;
        po_step(230);
        po_tick(5, 260);
        CHECK_EQ(po_stats.scans, scans);
    }
    /* field 4: a continuing command, at the vertical blank of field 6; its steps from there */
    po_cmd(&v[0], d, 20, 0, 2);
    v[0].steps = FM_STEPS;
    for (int k = 0; k < FM_STEPS; ++k) v[0].step[k] = (struct fm_step){k < 2 ? d : e, 64, (uint8_t)(20 - k)};
    po_field(v, 0, keyon, at);
    po_vblank();
    CHECK(po_regs[0].lc == c);
    po_vblank();                               /* T 1878 */
    CHECK(po_regs[0].lc == d);
    CHECK_EQ(po_regs[0].vol, 20);
    CHECK_EQ(po_stats.restarts, 1u);
    po_step(160);
    CHECK(po_regs[0].lc == e);
    CHECK_EQ(po_regs[0].vol, 18);
    /* a restart without an edge (a voice on a new channel): at its window's vertical blank */
    po_cmd(&v[0], a, 50, 1, 5);
    po_field(v, 0, keyon, at);
    po_vblank();
    CHECK_EQ(po_stats.restarts, 1u);
    po_vblank();
    CHECK_EQ(po_stats.restarts, 2u);
    CHECK(po_regs[0].lc == a);
    CHECK_EQ(po_regs[0].vol, 50);
    /* a key-on whose time has passed when it comes (its tick 60 fields ago is still kept, the
     * one before it is not): late, at the next interrupt; no tick kept at all: untimed */
    keyon[2] = 2;
    at[2] = 4;                                 /* tick 3's delivery, T 1189 */
    po_cmd(&v[0], b, 50, 1, 2);
    po_field(v, 0, keyon, at);
    CHECK_EQ(po_stats.late, 1u);
    po_step(10);
    CHECK_EQ(po_stats.restarts, 3u);
    CHECK(po_regs[0].lc == b);
    keyon[2] = 3;
    at[2] = 0;
    po_cmd(&v[0], c, 50, 1, 2);
    po_field(v, 0, keyon, at);
    CHECK_EQ(po_stats.untimed, 1u);
    po_vblank();
    po_vblank();
    CHECK_EQ(po_stats.restarts, 4u);
    CHECK(po_regs[0].lc == c);
    /* deliveries held for three ticks, then caught up in one: a key-on in the burst finds the
     * tick the burst ran in */
    po_tick(5, 10);
    po_tick(6, 60);
    po_tick(6, 110);
    po_tick(6, 160);                           /* deliveries 7-9 run in this tick, T 160 in */
    keyon[2] = 4;
    at[2] = 8;
    po_cmd(&v[0], d, 50, 1, 2);
    po_field(v, 0, keyon, at);
    po_vblank();
    po_vblank();
    po_tick(7, 160 + L / 2 - 100);             /* more than half a tick early */
    CHECK_EQ(po_stats.restarts, 4u);
    po_vblank();
    po_tick(8, 160 + L / 2 - 1 - L);           /* 1 line early: the tick nearest */
    CHECK_EQ(po_stats.restarts, 5u);
    /* a key-on late in the field its field task ran in: its time after the next window's
     * vertical blank; the newer command waits and the restart starts with it */
    keyon[2] = 5;
    at[2] = 9;
    po_cmd(&v[0], e, 50, 1, 2);
    po_tick(8, 300);
    po_field(v, 0, keyon, at);                 /* window +2, start +3 fields, 143 lines in */
    po_cmd(&v[0], a, 33, 0, 2);
    po_vblank();
    po_field(v, 0, keyon, at);                 /* window +3 */
    po_vblank();
    po_vblank();
    CHECK_EQ(po_stats.restarts, 5u);
    CHECK(po_regs[0].lc == d);
    po_step(142);
    CHECK_EQ(po_stats.restarts, 5u);
    po_step(143);
    CHECK_EQ(po_stats.restarts, 6u);
    CHECK(po_regs[0].lc == a);
    CHECK_EQ(po_regs[0].vol, 33);
    /* a restart no interrupt reached by the next window's vertical blank: started there, with
     * the newer command */
    keyon[2] = 6;
    at[2] = 9;
    po_cmd(&v[0], e, 50, 1, 2);
    po_tick(8, 10);
    po_field(v, 0, keyon, at);                 /* window +2, start there 166 lines in */
    po_cmd(&v[0], b, 34, 0, 2);
    po_vblank();
    po_field(v, 0, keyon, at);                 /* window +3 */
    po_vblank();                               /* the restart's window: not its time */
    CHECK_EQ(po_stats.restarts, 6u);
    po_vblank();                               /* the newer window: the restart, with it */
    CHECK_EQ(po_stats.restarts, 7u);
    CHECK(po_regs[0].lc == b);
    CHECK_EQ(po_regs[0].vol, 34);
    /* a voice lent to a sample: at the next vertical blank; the FM commands made before it
     * (two fields' delay) never play on it, those made after it ended do */
    po_init(po_regs, silence, 2, 0);
    CHECK_EQ(fm_steps, 0);
    po_start();
    po_vblank();
    po_cmd(&v[3], a, 40, 1, 7);
    po_field(v, 0, keyon, at);                 /* FM, window 4 */
    po_vblank();
    po_cmd(&v[3], b, 64, 1, -1);
    po_field(v, 8, keyon, at);                 /* the sample, window 3 */
    po_vblank();
    CHECK(po_regs[3].lc == b);
    CHECK_EQ(po_regs[3].vol, 64);
    po_cmd(&v[3], 0, 0, 0, -1);
    po_field(v, 0, keyon, at);                 /* FM again (silent), window 6 */
    po_vblank();
    CHECK(po_regs[3].lc == b);                 /* the FM command made before the sample: skipped */
    CHECK_EQ(po_regs[3].vol, 64);
    po_cmd(&v[3], c, 30, 1, 7);
    po_field(v, 0, keyon, at);                 /* window 7 */
    po_vblank();
    po_vblank();
    CHECK_EQ(po_regs[3].vol, 0);
    po_vblank();
    CHECK(po_regs[3].lc == c);
    CHECK_EQ(po_regs[3].vol, 30);
    /* steps off, no restart queued: each vertical blank takes every channel's command of its
     * window, the delay's later one waiting, over more fields than the queue has slots */
    po_init(po_regs, silence, 1, 0);
    po_start();
    po_vblank();
    {
        const int8_t *loops[3] = {a, b, c};
        unsigned scans = po_stats.scans;
        for (int f = 0; f < 12; ++f) {
            for (int i = 0; i < FM_VOICES; ++i) po_cmd(&v[i], loops[(f + i) % 3], (uint8_t)(10 + f), 0, -1);
            po_field(v, 0, keyon, at);             /* its window two vertical blanks on */
            po_vblank();
            for (int i = 0; f && i < FM_VOICES; ++i) {
                CHECK(po_regs[i].lc == loops[(f - 1 + i) % 3]);
                CHECK_EQ(po_regs[i].vol, 10 + f - 1);
            }
        }
        CHECK_EQ(po_stats.scans - scans, 12u);
    }
    po_init(po_regs, silence, 2, 0);           /* the tests below: two fields' delay */
    po_start();
    po_vblank();
    /* a tick early in the next field, before its vertical blank ran: in the next field */
    po_tick(9, 300);
    po_tick(10, 2);
    keyon[4] = 1;
    at[4] = 11;                                /* the second tick's delivery */
    po_cmd(&v[1], d, 40, 1, 4);
    v[3].restart = 0;
    unsigned before = po_stats.restarts;
    po_vblank();                               /* the vertical blank that tick came before */
    po_field(v, 0, keyon, at);                 /* start (vfield + 1) L + 2 + 3 L + L / 2 */
    po_vblank();
    po_vblank();
    po_vblank();
    po_tick(11, 2 + L / 2 - 100);
    CHECK_EQ(po_stats.restarts, before);
    po_tick(12, 2 + L / 2);
    CHECK_EQ(po_stats.restarts, before + 1);
    /* the same less than half a field after the last tick (a 60 Hz timer, no po_step): a tick
     * at line 52, then one at line 1 before the vertical blank, is in the next field */
    po_vblank();
    po_tick(13, 52);
    po_tick(14, 1);
    keyon[4] = 2;
    at[4] = 15;
    po_cmd(&v[1], e, 40, 1, 4);
    before = po_stats.restarts;
    po_vblank();
    po_field(v, 0, keyon, at);                 /* start (vfield + 1) L + 1 + 3 L + L / 2 */
    po_vblank();
    po_vblank();
    po_vblank();
    CHECK_EQ(po_stats.restarts, before);
    po_tick(15, 1 + L / 2 - 100);
    CHECK_EQ(po_stats.restarts, before);
    po_tick(16, 1 + L / 2);
    CHECK_EQ(po_stats.restarts, before + 1);
    CHECK_EQ(po_stats.late, 1u);
    /* and a tick at line 1 after a po_step at line 250, before the vertical blank: the next field */
    po_vblank();
    po_step(250);                              /* the last tick a field back */
    po_tick(18, 1);
    keyon[4] = 3;
    at[4] = 19;
    po_cmd(&v[1], a, 40, 1, 4);
    before = po_stats.restarts;
    po_vblank();
    po_field(v, 0, keyon, at);
    po_vblank();
    po_vblank();
    po_vblank();
    CHECK_EQ(po_stats.restarts, before);
    po_tick(19, 1 + L / 2 - 100);
    CHECK_EQ(po_stats.restarts, before);
    po_tick(20, 1 + L / 2);
    CHECK_EQ(po_stats.restarts, before + 1);
    /* a tick a field ahead (its line read before a vertical blank that ran first) pushes the
     * ticks after it in its field into the next; at the next vertical blank they are a field
     * back again, not each tick after it a field ahead too: two fields on, a key-on's restart
     * at its tick's time plus 2.5 fields (a 291 Hz timer, six ticks a field), not a field later
     * once the timer slows (one tick a field, late in it: its times the true ones again) */
    po_init(po_regs, silence, 1, 0);
    po_start();
    {
        uint32_t runs = 100, key_runs = 0, before = po_stats.restarts, by6 = 0;
        for (int f = 0; f < 8; ++f) {
            for (int i = 0; i < FM_VOICES; ++i) po_cmd(&v[i], a, 40, 0, -1);
            if (f == 5) {
                po_cmd(&v[0], a, 40, 1, 0);     /* key-on at field 4's third tick, line 128 */
                keyon[0] = 1;
                at[0] = key_runs;
            }
            po_vblank();
            if (f == 2) po_tick(runs++, 300);
            po_field(v, 0, keyon, at);
            for (int k = 0; k < (f < 5 ? 6 : 1); ++k) {
                if (f == 4 && k == 2) key_runs = runs + 1;
                po_tick(runs++, (uint16_t)(f < 5 ? 20 + 54 * k : 300));
            }
            if (f == 6) by6 = po_stats.restarts - before;
        }
        CHECK_EQ(by6, 1);       /* due at 6 fields + 284 lines: field 6's tick at line 300 */
        keyon[0] = 0;
    }
    /* a slow timer (60 Hz, 260 lines a tick) and a latency of 2.5 fields, a line more than three
     * ticks: the start at the third tick after its key-on's, not the fourth */
    po_init(po_regs, silence, 1, 0);
    po_start();
    keyon[1] = 1;
    {
        uint32_t tick_t = 0;
        unsigned at_start = 0;
        for (uint32_t k = 0; k < 12; ++k) {
            uint32_t tt = 20 + k * 260;
            while (tick_t + L <= tt) {
                tick_t += L;
                po_vblank();
            }
            po_tick(k, (uint16_t)(tt - tick_t));
            if (k == 1) {
                at[1] = 2;                     /* tick 1's delivery */
                po_cmd(&v[2], e, 40, 1, 1);
                v[1].restart = 0;
                v[0].restart = 0;
                v[3].restart = 0;
                before = po_stats.restarts;
                po_field(v, 0, keyon, at);
            }
            if (!at_start && po_stats.restarts > before) {
                at_start = k;
            }
        }
        CHECK_EQ(at_start, 4u);                /* tick 1 + 3 ticks */
    }
    /* a key-on's start whose time passes with no tick (interrupts held off): the vertical blank
     * after it starts it, its lateness, field, line and the lines since the last tick kept */
    po_init(po_regs, silence, 1, 0);
    po_start();
    memset(&po_stats, 0, sizeof po_stats);
    po_vblank();                               /* field 1 */
    po_tick(500, 20);                          /* T L + 20 */
    for (int i = 0; i < FM_VOICES; ++i) po_cmd(&v[i], 0, 0, 0, -1);
    po_cmd(&v[0], a, 40, 1, 0);
    keyon[0] = 7;
    at[0] = 501;
    po_field(v, 0, keyon, at);                 /* start L + 20 + 2 L + L / 2 */
    po_vblank();
    po_vblank();
    CHECK_EQ(po_stats.restarts, 0u);
    po_vblank();                               /* field 4: past its time, no tick since */
    CHECK_EQ(po_stats.restarts, 1u);
    CHECK_EQ(po_stats.timed, 1u);
    CHECK_EQ(po_stats.lines_max, (uint32_t)(4 * L - (3 * L + 20 + L / 2)));
    CHECK_EQ(po_stats.max_field, 4u);
    CHECK_EQ(po_stats.max_line, 0u);
    CHECK_EQ(po_stats.max_gap, (uint32_t)(3 * L - 20));
    keyon[0] = 0;
    po_stop();
    CHECK_EQ(po_dma_on, 0);
    fm_steps = 0;
    fm_keep = 1;
    puts("paulaout: commands at the delay's field, key-ons at their tick's time plus the delay, held deliveries, late and untimed, superseded restarts, steps, lent voices, ticks before the vertical blank, nothing due no scan");
}

#if RT_DEV_DSP && !RT_DSP_CARD
/* The DSP's write status at 22Ch: with RT_DSP_BUSY_ALTERNATE busy (bit 7) on every second
 * read, otherwise always ready. */
static void test_dsp(void)
{
    start();
    uint8_t busy = 0, ready = 0;
    for (int k = 0; k < 6; ++k) {
        uint8_t v = in8(0x22c);
#if RT_DSP_BUSY_ALTERNATE
        CHECK_EQ(v & 0x80, k & 1 ? 0x80 : 0);
#endif
        busy += (v & 0x80) != 0;
        ready += !(v & 0x80);
    }
    CHECK(ready > 0);
    CHECK_EQ(busy, RT_DSP_BUSY_ALTERNATE ? 3 : 0);
    puts("dsp: the write status alternating busy and ready");
}
#endif

/* audio/file_buffer.c over a file in memory: its raw calls counted. */
static uint8_t fb_file[FILE_BUFFER_BYTES + 100];
static uint32_t fb_at, fb_reads, fb_frees;
static int fb_fail;
int32_t file_buffer_raw_read(int32_t f, void *dst, uint32_t n)
{
    (void)f;
    ++fb_reads;
    if (fb_fail) {
        return -1;
    }
    uint32_t left = (uint32_t)sizeof fb_file - fb_at, k = n < left ? n : left;
    memcpy(dst, fb_file + fb_at, k);
    fb_at += k;
    return (int32_t)k;
}
int32_t file_buffer_raw_seek(int32_t f, int32_t offset, int32_t whence)
{
    (void)f;
    int64_t to = whence == 0 ? offset : whence == 1 ? (int64_t)fb_at + offset : (int64_t)sizeof fb_file + offset;
    if (to < 0 || to > (int64_t)sizeof fb_file) {
        return -1;
    }
    fb_at = (uint32_t)to;
    return (int32_t)fb_at;
}
uint8_t *file_buffer_raw_alloc(void) { return malloc(FILE_BUFFER_BYTES); }
void file_buffer_raw_free(uint8_t *data) { ++fb_frees; free(data); }

/* A read as a platform's plat_read makes it: the buffer's bytes, the end mark, the fill. */
static int32_t fb_read(struct file_buffer *b, uint8_t *dst, uint32_t n)
{
    uint32_t got = file_buffer_take(b, dst, n);
    if (got == n || file_buffer_ended(b)) {
        return (int32_t)got;
    }
    return file_buffer_fill(b, 0, dst, got, n);
}

/* The read-ahead: a read the buffer finishes at the file's end makes one raw read
 * (FILE_BUFFER_EOF_STOP: none for 0 bytes past the end), and later reads there none; a
 * failed direct read leaves no end mark; file_buffer_release puts the real position back
 * at the game's and frees the memory (FILE_BUFFER_RELEASE). */
static void test_filebuf(void)
{
    static uint8_t dst[FILE_BUFFER_BYTES];
    struct file_buffer b = {0};
    for (uint32_t k = 0; k < sizeof fb_file; ++k) {
        fb_file[k] = (uint8_t)(k * 7 + 1);
    }
    file_buffer_open(&b);
    CHECK_EQ(fb_read(&b, dst, 200), 200);
    CHECK_EQ(fb_reads, 1);
    CHECK(dst[199] == fb_file[199]);
    CHECK_EQ(file_buffer_seek(&b, 0, (int32_t)sizeof fb_file - 50, 0), sizeof fb_file - 50);
    CHECK_EQ(fb_read(&b, dst, 200), 50);
    CHECK(dst[49] == fb_file[sizeof fb_file - 1]);
#if FILE_BUFFER_EOF_STOP
    CHECK_EQ(fb_reads, 2);          /* the short read only, no read of 0 bytes after it */
#endif
    uint32_t reads = fb_reads;
    CHECK_EQ(fb_read(&b, dst, 10), 0);
    CHECK_EQ(fb_reads, reads);      /* at the end: no raw read */
    CHECK(file_buffer_ended(&b));
#if FILE_BUFFER_EOF_STOP
    fb_fail = 1;
    CHECK_EQ(file_buffer_fill(&b, 0, dst, 0, FILE_BUFFER_BYTES), -1);
    CHECK(!file_buffer_ended(&b));  /* an error is not the end */
    fb_fail = 0;
#endif
#if FILE_BUFFER_RELEASE
    CHECK_EQ(file_buffer_seek(&b, 0, 0, 0), 0);
    CHECK_EQ(fb_read(&b, dst, 300), 300);
    CHECK(fb_at > 300);             /* the raw position ahead of the game's */
    uint32_t frees = fb_frees;
    CHECK_EQ(file_buffer_release(&b, 0), 0);
    CHECK_EQ(fb_at, 300);
    CHECK_EQ(fb_frees, frees + 1);
    CHECK(b.data == 0);
    CHECK_EQ(fb_read(&b, dst, 10), 10);
    CHECK(dst[9] == fb_file[309]);
#endif
    file_buffer_close(&b);
    puts("filebuf: the read-ahead stops at the file's end, releases its memory");
}

#if RT_DEV_EGA
static void ega_out16(uint32_t port, uint8_t index, uint8_t v) { rt_port_out(port, (uint32_t)v << 8 | index, 16); }
static void ega_put(uint32_t off, uint8_t v) { wr8(0xa0000 + off, v); rt_ega_write_c(0xa0000 + off, 1); }
static uint8_t ega_get(uint32_t off) { rt_ega_read_c(0xa0000 + off, 1); return rd8(0xa0000 + off); }

/* The EGA's mode 0Eh (ega.c, video.c): the mode set's registers, DAC and 16 colours; write
 * modes 0-2 through the map mask, the bit mask and the latches a read loads; read modes 0
 * and 1; a store marks page 0's row in bytes and none past it; a rep stosb; the present of
 * the marked bytes in words, from the planes; the attribute palette (AX=1002h) after the
 * stored rows; a register outside the surface and a store outside a driver call stop. */
static void test_ega(void)
{
    start();
    rt_ega = 1;
    rt_r.ax = 0x000e;
    rt_int10();
    CHECK_EQ(rd8(0x449), 0x0e);
    CHECK_EQ(rt_ega_regs.map_mask, 0x0f);
    CHECK_EQ(rt_ega_regs.attr[9], 0x11);
    CHECK(last_colours[6 * 3] == 0x2a && last_colours[6 * 3 + 1] == 0x15 && last_colours[6 * 3 + 2] == 0);
    CHECK(last_colours[8 * 3] == 0x15 && last_colours[8 * 3 + 1] == 0x15 && last_colours[8 * 3 + 2] == 0x15);
    rt_video_flush();
    rt_vram_top = 200;
    rt_vram_bottom = 0;
    for (int r = 0; r < 200; ++r) {
        rt_vram_rows[r].hi = 0;
    }
    rt_vdrv_depth = 1;
    ega_out16(0x3c4, 2, 0x05);                  /* write mode 0, planes 0 and 2 */
    ega_put(0, 0xaa);
    CHECK(rt_ega_planes[0] == 0xaa && rt_ega_planes[0x10000] == 0 && rt_ega_planes[0x20000] == 0xaa &&
          rt_ega_planes[0x30000] == 0);
    ega_out16(0x3c4, 2, 0x0f);
    ega_out16(0x3ce, 8, 0x0f);                  /* bit mask: the latches elsewhere */
    CHECK_EQ(ega_get(0), 0xaa);
    ega_put(0, 0xff);
    CHECK(rt_ega_planes[0] == 0xaf && rt_ega_planes[0x10000] == 0x0f && rt_ega_planes[0x20000] == 0xaf &&
          rt_ega_planes[0x30000] == 0x0f);
    ega_out16(0x3ce, 5, 1);                     /* write mode 1: the latches */
    (void)ega_get(0);
    ega_put(1, 0x00);
    CHECK(rt_ega_planes[1] == 0xaf && rt_ega_planes[0x10001] == 0x0f && rt_ega_planes[0x30001] == 0x0f);
    ega_out16(0x3ce, 5, 2);                     /* write mode 2: colour 9 */
    ega_out16(0x3ce, 8, 0xff);
    ega_put(2, 0x09);
    CHECK(rt_ega_planes[2] == 0xff && rt_ega_planes[0x10002] == 0 && rt_ega_planes[0x20002] == 0 &&
          rt_ega_planes[0x30002] == 0xff);
    ega_out16(0x3ce, 4, 3);                     /* read map 3 */
    CHECK_EQ(ega_get(2), 0xff);
    ega_out16(0x3ce, 4, 1);
    CHECK_EQ(ega_get(2), 0x00);
    rt_ega_regs.mode = 8;                       /* read mode 1: colour compare (not a guest value) */
    rt_ega_regs.color_compare = 0x09;
    rt_ega_regs.color_dont_care = 0x0f;
    CHECK_EQ(ega_get(2), 0xff);
    CHECK_EQ(ega_get(0), 0x00);
    rt_ega_regs.color_dont_care = 0x01;
    CHECK_EQ(ega_get(0), 0xaf);
    rt_ega_regs.mode = 0;
    rt_ega_regs.color_dont_care = 0x0f;
    ega_put(5 * 80 + 10, 0x81);
    ega_put(16000, 0x01);                       /* page 1: no mark */
    CHECK(rt_vram_rows[0].lo == 0 && rt_vram_rows[0].hi == 3);
    CHECK(rt_vram_rows[5].lo == 10 && rt_vram_rows[5].hi == 11);
    CHECK(rt_vram_top == 0 && rt_vram_bottom == 6);
    G_ES = 0xa000;                              /* rep stosb of 5Ah at A000:0100, 4 bytes */
    G_DF = 0;
    rt_r.ax = 0x5a;
    rt_r.cx = 4;
    rt_r.di = 0x100;
    CHECK_EQ(rt_ega_string_c(1 | 1 << 8 | 1 << 16), 1);
    CHECK(rt_r.cx == 0 && rt_r.di == 0x104 && rt_ega_planes[0x103] == 0x5a && rt_ega_planes[0x30103] == 0x5a);
    rt_r.cx = 4;
    rt_r.di = 0x100;
    G_ES = 0x1000;
    CHECK_EQ(rt_ega_string_c(1 | 1 << 8 | 1 << 16), 0);
    rt_vdrv_depth = 0;
    int seen = presents;
    rt_present_due = 1;
    rt_video_publish();
    CHECK_EQ(presents, seen + 1);
    CHECK_EQ(last_n, 3);
    CHECK(last_rects[0].x0 == 0 && last_rects[0].x1 == 4 && last_rects[0].y0 == 0 && last_rects[0].y1 == 1);
    CHECK(last_rects[1].x0 == 16 && last_rects[1].x1 == 20 && last_rects[1].y0 == 3 && last_rects[1].y1 == 4);
    CHECK(last_rects[2].x0 == 10 && last_rects[2].x1 == 12 && last_rects[2].y0 == 5 && last_rects[2].y1 == 6);
    CHECK(last_frame[0] == 0xaf && last_frame[16000] == 0x0f && last_frame[3 * 16000 + 2] == 0xff &&
          last_frame[5 * 80 + 10] == 0x81);
    rt_vdrv_depth = 1;
    ega_put(7 * 80, 0x10);
    rt_vdrv_depth = 0;
    for (uint32_t k = 0; k < 17; ++k) {
        wr8(0x600 + k, (uint8_t)(k < 8 ? k : k < 16 ? 0x30 + k : 0));
    }
    rt_r.ax = 0x1002;
    rt_r.dx = 0x600;
    G_ES = 0;
    int pal = palettes;
    rt_int10();
    CHECK_EQ(rt_ega_regs.attr[8], 0x38);
    CHECK_EQ(palettes, pal + 1);
#if RT_PALETTE_ROWS
    CHECK_EQ(presents, seen + 2);
    CHECK_EQ(present_palettes, pal);
#endif
    STOPS(ega_out16(0x3c4, 1, 0x01));
    STOPS(ega_put(3, 0x00));                    /* outside a driver call */
    puts("ega: write modes, latches, read modes, marks in bytes, the present, the attribute palette");
}

/* INT 33h AX=3 in mode 0Eh: the position as it is (no cell); mode 13h rounds x to even,
 * text mode to the 8-pixel cell. */
static void test_egamouse(void)
{
    start();
    rt_ega = 1;
    rt_r.ax = 0x000e;
    rt_int10();
    rt_r.ax = 0x0004;
    rt_r.cx = 13;
    rt_r.dx = 7;
    rt_int33();
    rt_r.ax = 0x0003;
    rt_int33();
    CHECK(rt_r.cx == 13 && rt_r.dx == 7);
    rt_r.ax = 0x0013;
    rt_int10();
    rt_r.ax = 0x0003;
    rt_int33();
    CHECK(rt_r.cx == 12 && rt_r.dx == 7);
    wr8(0x449, 0x03);
    rt_r.ax = 0x0003;
    rt_int33();
    CHECK(rt_r.cx == 8 && rt_r.dx == 0);
    puts("egamouse: mode 0Eh's position has no cell");
}

/* RT_PRESENT_PATCH, mode 13h: the marked rows presented as they are (whole 32-pixel groups,
 * changed or not), the view guest memory itself (pixel i at view[-1 - i]), no patch
 * without the pointer. */
static void test_patch(void)
{
    start();
    rt_r.ax = 0x0013;
    rt_int10();
    rt_video_flush();
    int seen = presents;
    wr8(0xa0000 + 10 * 320 + 40, 0x77);
    mark(10, 40, 41);
    mark(11, 0, 1);
    rt_video_flush();
    CHECK_EQ(presents, seen + 1);
    CHECK_EQ(last_n, 2);
    CHECK(last_rects[0].x0 == 32 && last_rects[0].x1 == 64 && last_rects[0].y0 == 10 && last_rects[0].y1 == 11);
    CHECK(last_rects[1].x0 == 0 && last_rects[1].x1 == 32 && last_rects[1].y0 == 11);
    CHECK_EQ(last_frame[-1 - (10 * 320 + 40)], 0x77);
    CHECK(last_patch == 0);
    puts("patch: marked rows from the view itself");
}
#endif

#if RT_DOS_EMM_DEVICE
/* EMMXXXX0 opened beside a file (the SFT entry it holds: RT_DOS_EMM_HOLDS_SFT), its output
 * status, both closed; INT 67h AH=4Ch's page count (RT_EMS_HANDLE_PAGES). */
static void test_emm(void)
{
    FILE *o = fopen("TEST.DAT", "wb");
    CHECK(o);
    fputc(7, o);
    fclose(o);
    start();
    const uint16_t ds = 0x2000;
    G_DS = ds;
    put_string(lin(ds, 0), "EMMXXXX0");
    rt_r.dx = 0;
    dos(0x3d00);
    CHECK(!cf());
    uint16_t emm = rt_r.ax;
    put_string(lin(ds, 0x20), "TEST.DAT");
    rt_r.dx = 0x20;
    dos(0x3d00);
    CHECK(!cf());
    uint16_t h = rt_r.ax;
#if RT_DOS_EMM_HOLDS_SFT
    CHECK(rd8(lin(PSP, 0x18) + emm) != rd8(lin(PSP, 0x18) + h));   /* another SFT entry */
#endif
    rt_r.bx = emm;
    dos(0x4407);
    CHECK(!cf());
    CHECK_EQ(rt_r.ax & 0xff, 0xff);
    rt_r.bx = h;
    rt_r.cx = 1;
    rt_r.dx = 0x100;
    dos(0x3f00);
    CHECK(!cf());
    CHECK_EQ(rt_r.ax, 1);
    CHECK_EQ(rd8(lin(ds, 0x100)), 7);
    rt_r.bx = emm;
    dos(0x3e00);
    CHECK(!cf());
    rt_r.bx = h;
    dos(0x3e00);
    CHECK(!cf());
#if RT_EMS_HANDLE_PAGES
    rt_r.ax = 0x4300;
    rt_r.bx = 4;
    rt_int67();
    CHECK_EQ(rt_r.ax >> 8, 0);
    uint16_t eh = rt_r.dx;
    rt_r.ax = 0x4c00;
    rt_r.dx = eh;
    rt_r.bx = 0;
    rt_int67();
    CHECK_EQ(rt_r.ax >> 8, 0);
    CHECK_EQ(rt_r.bx, 4);
    rt_r.ax = 0x4c00;
    rt_r.dx = 9;                /* not allocated */
    rt_int67();
    CHECK_EQ(rt_r.ax >> 8, 0x83);
#endif
    puts("emm: EMMXXXX0 beside a file, its output status, the close; a handle's pages");
}
#endif

#if RT_EXEC_EXEPACK
/* A synthetic EXEPACK root: the unpacked image is a 100h-byte prefix left in place, FE00h
 * bytes filled with 5Ah (B1h, the last command) and 200h bytes copied (B2h), 10100h bytes in
 * all, with a fixup in the prefix (section 0, offset 10h) and one in the copied bytes
 * (section 1, offset 20h); FFh padding to the stub's paragraph. The stub: the header (16
 * bytes, or 18 with skip_len 2 and a paragraph between the packed data and the stub), code
 * bytes, the message, the 16 sections' relocations. */
enum { XP_PREFIX = 0x100, XP_FILL = 0xfe00, XP_COPY = 0x200, XP_UNPACKED = XP_PREFIX + XP_FILL + XP_COPY };
static uint8_t xp_byte(uint32_t k)     /* the unpacked image, before its fixups */
{
    return k < XP_PREFIX ? (uint8_t)(k * 7 + 1) : k < XP_PREFIX + XP_FILL ? 0x5a : (uint8_t)(k * 13 + 3);
}

static uint32_t xp_stub(uint8_t *stub, int head18)
{
    static const char message[] = "Packed file is corrupt";
    uint32_t head = head18 ? 18 : 16, n = head;
    uint16_t skip = head18 ? 2 : 1;
    uint16_t fields[9] = {0x1234, 0x0005, 0, 0, 0x0200, 0x0ff0, (uint16_t)(XP_UNPACKED / 16 + skip - 1), skip,
                          0x4252};
    if (!head18) {
        fields[7] = 0x4252;
    }
    for (uint32_t k = 0; k < head / 2; ++k) {
        stub[2 * k] = (uint8_t)fields[k];
        stub[2 * k + 1] = (uint8_t)(fields[k] >> 8);
    }
    for (int k = 0; k < 9; ++k) {
        stub[n++] = 0x90;
    }
    memcpy(stub + n, message, sizeof message - 1);
    n += sizeof message - 1;
    for (int sec = 0; sec < 16; ++sec) {
        uint16_t off = sec == 0 ? 0x0010 : 0x0020;
        int count = sec < 2;
        stub[n++] = (uint8_t)count;
        stub[n++] = 0;
        if (count) {
            stub[n++] = (uint8_t)off;
            stub[n++] = (uint8_t)(off >> 8);
        }
    }
    stub[6] = (uint8_t)n;                       /* exepack_size */
    stub[7] = (uint8_t)(n >> 8);
    return n;
}

static uint32_t xp_write(int head18, uint8_t *stub)
{
    static uint8_t f[0x600];
    uint32_t n = 32;
    memset(f, 0, sizeof f);
    for (uint32_t k = 0; k < XP_PREFIX; ++k) {
        f[n++] = xp_byte(k);
    }
    f[n++] = 0x5a;
    f[n++] = (uint8_t)XP_FILL;
    f[n++] = (uint8_t)(XP_FILL >> 8);
    f[n++] = 0xb1;
    for (uint32_t k = 0; k < XP_COPY; ++k) {
        f[n++] = xp_byte(XP_PREFIX + XP_FILL + k);
    }
    f[n++] = (uint8_t)XP_COPY;
    f[n++] = (uint8_t)(XP_COPY >> 8);
    f[n++] = 0xb2;
    while ((n - 32) % 16) {
        f[n++] = 0xff;
    }
    if (head18) {                               /* skip_len 2: a paragraph before the stub */
        for (int k = 0; k < 16; ++k) {
            f[n++] = 0x77;
        }
    }
    uint16_t cs = (uint16_t)((n - 32) / 16);
    uint32_t size = xp_stub(stub, head18);
    memcpy(f + n, stub, size);
    n += size;
    uint16_t h[14] = {0x5a4d, (uint16_t)(n % 512), (uint16_t)((n + 511) / 512), 0, 2, 0, 0xffff, cs, 0x0080, 0,
                      (uint16_t)(head18 ? 18 : 16), cs, 0x1c, 0};
    for (int k = 0; k < 14; ++k) {
        f[2 * k] = (uint8_t)h[k];
        f[2 * k + 1] = (uint8_t)(h[k] >> 8);
    }
    FILE *o = fopen(RT_PORT_EXE, "wb");     /* whole pages (RT_EXEC_WHOLE_PAGES reads them) */
    CHECK(o && fwrite(f, 1, (n + 511) & ~511u, o) == ((n + 511) & ~511u));
    fclose(o);
    return size;
}

/* RT_EXEC_EXEPACK: both header layouts unpacked (the fill, the copy, the prefix in place),
 * the relocations of two sections, the stub left at the load segment + dest_len with
 * mem_start and real_CS set, the exit registers and FLAGS; a plain MZ root stops. */
static void test_exepack(void)
{
    for (int head18 = 0; head18 < 2; ++head18) {
        uint8_t stub[0x100];
        uint32_t size = xp_write(head18, stub);
        rt_start(mem);
        uint32_t base = lin(LOAD, 0);
        for (uint32_t k = 0; k < XP_UNPACKED; ++k) {
            if ((k | 1) != 0x11 && (k | 1) != 0x10021 && rd8(base + k) != xp_byte(k)) {
                fail("exepack (%d-byte header): unpacked byte %x = %x, want %x", head18 ? 18 : 16, k,
                     rd8(base + k), xp_byte(k));
            }
        }
        CHECK_EQ(rd16(base + 0x10), (uint16_t)(xp_byte(0x10) + (xp_byte(0x11) << 8) + LOAD));
        CHECK_EQ(rd16(base + 0x10020), (uint16_t)(xp_byte(0x10020) + (xp_byte(0x10021) << 8) + LOAD));
        uint32_t to = lin((uint16_t)(LOAD + XP_UNPACKED / 16 + head18), 0);
        for (uint32_t k = 0; k < size; ++k) {
            uint8_t want = k == 4 ? (uint8_t)LOAD : k == 5 ? (uint8_t)(LOAD >> 8) :
                           k == 2 ? (uint8_t)(5 + LOAD) : k == 3 ? (uint8_t)((5 + LOAD) >> 8) : stub[k];
            if (rd8(to + k) != want) {
                fail("exepack (%d-byte header): stub byte %x = %x, want %x", head18 ? 18 : 16, k, rd8(to + k), want);
            }
        }
        CHECK_EQ(rt_entry_cs, LOAD + 5);
        CHECK_EQ(rt_entry_ip, 0x1234);
        CHECK_EQ(rt_r.ax, PSP);
        CHECK_EQ(rt_r.bx, 0);
        CHECK_EQ(rt_r.cx, 0);
        CHECK_EQ(rt_r.dx, 0xf000);
        CHECK_EQ(rt_r.si, LOAD + 0x0ff0);
        CHECK_EQ(G_SS, LOAD + 0x0ff0);
        CHECK_EQ(rt_r.di, 0x0200);
        CHECK_EQ(rt_r.sp, 0x0200);
        CHECK_EQ(rt_r.bp, RT_EXEC_BP);
        CHECK_EQ(G_DS, PSP);
        CHECK_EQ(G_ES, PSP);
        /* SUB AX,10h of the load segment (PSP 0841h: even parity, PF) and STI */
        CHECK_EQ(rt_flags_word(), (RT_EXEC_FLAGS & ~0x0cd5) | 0x0206);
    }
    write_exe();
    STOPS(rt_start(mem));
    puts("exepack: both header layouts unpacked, two sections relocated, the stub left, its exit state");
}
#endif

#if RT_PIT_UNLATCHED
/* RT_PIT_UNLATCHED: counter reads with no latch command take the live count's bytes lo, hi
 * alternating (the measured use: channel 0 at 43h=36h, divisor 2000h, then 40h, 40h, 42h,
 * 42h; channel 2 never programmed, its count frozen); a latch interleaved with them wins
 * and shares the read flip-flop, a second latch is ignored, a control word resets the
 * flip-flop and drops the latch; access 1 and 2 read one byte; the timer 2 gate stops. */
static void test_unlatched(void)
{
    start();
    out8(0x43, 0x36);
    out8(0x40, 0x00);
    out8(0x40, 0x20);
    CHECK_EQ(rt_pit_divisor, 0x2000);
    pit_now[0] = 0x1234;
    pit_now[2] = 0xabcd;        /* gate off: the platform's held count */
    CHECK_EQ(in8(0x40), 0x34);
    pit_now[0] = 0x1100;        /* the count runs on between the two reads */
    CHECK_EQ(in8(0x40), 0x11);
    CHECK_EQ(in8(0x42), 0xcd);  /* unprogrammed: lo/hi from the reset flip-flop */
    CHECK_EQ(in8(0x42), 0xab);
    CHECK_EQ(in8(0x42), 0xcd);
    CHECK_EQ(in8(0x42), 0xab);
    /* A latch after a live low byte: its high byte, then its low, then the live count's. */
    pit_now[0] = 0x5678;
    CHECK_EQ(in8(0x40), 0x78);
    out8(0x43, 0x00);
    pit_now[0] = 0x0102;
    CHECK_EQ(in8(0x40), 0x56);
    CHECK_EQ(in8(0x40), 0x78);
    CHECK_EQ(in8(0x40), 0x01);  /* the live high byte, */
    CHECK_EQ(in8(0x40), 0x02);
    CHECK_EQ(in8(0x40), 0x01);  /* the flip-flop back at the low byte */
    /* A latch at the low byte; a second one before it is read is ignored. */
    pit_now[0] = 0x4321;
    out8(0x43, 0x00);
    pit_now[0] = 0x1111;
    out8(0x43, 0x00);
    CHECK_EQ(in8(0x40), 0x21);
    CHECK_EQ(in8(0x40), 0x43);
    CHECK_EQ(in8(0x40), 0x11);
    /* A control word resets the flip-flop and drops a latch not read. */
    pit_now[0] = 0x2468;
    out8(0x43, 0x00);
    out8(0x43, 0x36);
    pit_now[0] = 0x1357;
    CHECK_EQ(in8(0x40), 0x57);
    CHECK_EQ(in8(0x40), 0x13);
    /* Access 1 and 2: one byte per read, latched or live. */
    out8(0x43, 0x90);
    CHECK_EQ(in8(0x42), 0xcd);
    CHECK_EQ(in8(0x42), 0xcd);
    out8(0x43, 0x80);
    pit_now[2] = 0x5a5a;
    CHECK_EQ(in8(0x42), 0xcd);
    CHECK_EQ(in8(0x42), 0x5a);
    out8(0x43, 0xa0);
    pit_now[2] = 0xa55a;
    CHECK_EQ(in8(0x42), 0xa5);
    CHECK_EQ(in8(0x42), 0xa5);
    /* Channel 2's gate on (61h bit 0) stops where it is set. */
    CHECK_EQ(in8(0x61) & 0x21, 0x20);
    STOPS(out8(0x61, 0x01));
    drain_guard();                  /* this build's BIOS INT 09h without INT 15h */
    /* This build's OPL3 status (RT_OPL_STATUS_LOW 00h): the timer flags alone. */
    start();
    CHECK_EQ(in8(RT_OPL_BASE), 0x00);
    rt_opl[2] = 0xff;
    opl4(0x21);
    CHECK_EQ(in8(RT_OPL_BASE), 0xc0);
    puts("unlatched: live count lo/hi alternating, a latch wins and shares the flip-flop, the gate stops; "
         "an OPL3's status without low bits");
}
#endif

/* The generated entry rt_call_guest runs (rt_entry.s rt_call_guest_regs on the Amiga): a
 * callee that changes the guest registers, flags, DS and IF, stores to guest memory and
 * meets a posted tick. */
static int guest_call_runs;
static uint16_t guest_call_sp;
void rt_call_guest_regs(void (*entry)(void))
{
    ++guest_call_runs;
    CHECK_EQ(rt_guest_calls, 1);
    guest_call_sp = rt_r.sp;
    entry();
}

static void guest_callee(void)
{
    rt_r.ax = 0x1234;
    rt_r.sp = (uint16_t)(rt_r.sp - 6);
    G_CCR = 0x0f;
    G_DS = 0x2345;
    G_IF = 0;
    wr8(0x500, 0x77);
    RT_RAISE_IRQ();
}

#if !RT_EMS_GUARDS && !RT_EMS_MERGED_ALIASES
/* rt_call_guest: the callee runs on the caller's guest registers; rt_r and the state block
 * are back after it, its memory store stays, and a tick posted in it re-arms G_IRQ (with
 * IF set at the call; with it clear the tick stays posted, G_IRQ clear). */
static void test_guestcall(void)
{
    start();
    rt_r.ax = 0x1111;
    rt_r.sp = 0x0200;
    G_DS = 0x0700;
    G_CCR = 0;
    G_IF = 1;
    *(volatile uint8_t *)&G_IRQ = 0;
    rt_irq_pending = 0;
    uint8_t before[RT_STATE_BYTES];
    memcpy(before, rt_guest + 1, RT_STATE_BYTES);
    rt_call_guest(guest_callee);
    CHECK_EQ(guest_call_runs, 1);
    CHECK_EQ(guest_call_sp, 0x0200);
    CHECK_EQ(rt_guest_calls, 0);
    CHECK_EQ(rt_r.ax, 0x1111);
    CHECK_EQ(rt_r.sp, 0x0200);
    CHECK_EQ(G_DS, 0x0700);
    CHECK_EQ(G_CCR, 0);
    CHECK_EQ(G_IF, 1);
    CHECK_EQ(rd8(0x500), 0x77);
    CHECK_EQ(G_IRQ, 1);
    before[8] = 1;                      /* G_IRQ (rt_guest[9]) the one byte changed */
    CHECK(!memcmp(before, rt_guest + 1, RT_STATE_BYTES));
    G_IF = 0;
    *(volatile uint8_t *)&G_IRQ = 0;
    rt_call_guest(guest_callee);
    CHECK_EQ(G_IF, 0);
    CHECK_EQ(G_IRQ, 0);
    CHECK_EQ(rt_irq_pending, 1);
    puts("guestcall: the caller's registers and state block back after the callee, its store "
         "kept, a tick posted in it re-arms G_IRQ only with IF set");
}
#endif

#if RT_ASYNC_HANDLER_TABLE
const uint16_t irq0_async_handler[2] = {LOAD, 0x0010};

/* RT_ASYNC_HANDLER_TABLE: a posted tick for the proved handler runs asynchronously
 * (rt_irq_c 1); one for another guest handler is delivered at the poll as any guest
 * vector. Both are IRQ0 deliveries in rt_irq0_runs (the frame logic's and the key-on
 * record's tick count). */
static void test_asynctable(void)
{
    start();
    set_vector(8, LOAD, 0x0010);
    rt_irq_post(8);
    RT_RAISE_IRQ();
    CHECK_EQ(deliver_posted(), 1);
    CHECK_EQ(rt_irq0_runs, 1);
    set_vector(8, LOAD, 0x0020);
    rt_irq_post(8);
    RT_RAISE_IRQ();
    CHECK(rt_irq_c((uint32_t)LOAD << 16 | 1, 0x0200) != 1);
    CHECK_EQ(rt_irq0_runs, 2);
    puts("asynctable: the proved handler's tick asynchronous, another's delivered at the poll; "
         "both counted");
}
#endif

#if RT_CRTC_START_PLATFORM
static void crtc_start(uint16_t start)
{
    out8(0x3d4, 0x0c);
    out8(0x3d5, (uint8_t)(start >> 8));
    out8(0x3d4, 0x0d);
    out8(0x3d5, (uint8_t)start);
}

/* The shown pixel at VGA memory offset o in the last present: the frame's, or with
 * RT_PRESENT_PATCH the view's (byte-reversed: pixel o at view[-1 - o]). */
static uint8_t shown_pixel(uint32_t o)
{
#if RT_PRESENT_PATCH
    return last_frame[-1 - (int32_t)o];
#else
    return last_frame[o];
#endif
}

/* RT_CRTC_START_PLATFORM (also with RT_PRESENT_PATCH, as crtcpatch): a start change marks
 * no row but brings a present with no rects,
 * the start passed to plat_crtc_start before it; the frame stays VGA memory from byte 0
 * (a store presented at its memory row); an unchanged start presents nothing more, a
 * start back to the presented one before a present passes nothing. */
static void test_crtcplat(void)
{
    start();
    rt_r.ax = 0x0013;
    rt_int10();
    rt_video_flush();
    wr8(0xa0000 + 3 * 320 + 5, 0x44);
    mark(3, 0, 32);
    rt_video_flush();
    int seen = presents;
    CHECK_EQ(shown_pixel(3 * 320 + 5), 0x44);
    CHECK_EQ(crtc_starts, 0);
    crtc_start(0xf0);                   /* the measured shake's first step: 3 rows */
    for (int r = 0; r < 200; ++r) {
        CHECK_EQ(rt_vram_rows[r].hi, 0);
    }
    rt_video_flush();
    CHECK_EQ(presents, seen + 1);
    CHECK_EQ(last_n, 0);
    CHECK_EQ(crtc_starts, 1);
    CHECK_EQ(last_crtc_start, 0xf0);
    CHECK_EQ(crtc_start_presents, seen);        /* before its present */
    CHECK_EQ(shown_pixel(3 * 320 + 5), 0x44);
    CHECK_EQ(shown_pixel(0 * 320 + 5), 0x00);
    rt_video_flush();
    CHECK_EQ(presents, seen + 1);
    wr8(0xa0000 + 10 * 320 + 33, 0x55);
    mark(10, 32, 64);
    rt_video_flush();
    CHECK_EQ(presents, seen + 2);
    CHECK_EQ(crtc_starts, 1);
    CHECK(last_n == 1 && last_rects[0].y0 == 10 && last_rects[0].y1 == 11 && last_rects[0].x0 == 32);
    CHECK_EQ(shown_pixel(10 * 320 + 33), 0x55);
    crtc_start(0x50);
    crtc_start(0xf0);                   /* back before a present: nothing to pass */
    rt_video_flush();
    CHECK_EQ(presents, seen + 2);
    CHECK_EQ(crtc_starts, 1);
    crtc_start(0);
    rt_video_flush();
    CHECK_EQ(presents, seen + 3);
    CHECK_EQ(crtc_starts, 2);
    CHECK_EQ(last_crtc_start, 0);
    CHECK_EQ(last_n, 0);
    puts("crtcplat: a CRTC start change marks no row, presents once with no rects after "
         "plat_crtc_start; the frame from byte 0");
}
#endif

#if RT_PRESENT_PATCH_COMPARE
/* RT_PRESENT_PATCH_COMPARE: a marked group presents only when its pixels changed since the
 * last present (compared in the view's own order); rows with the same changed groups merge;
 * after a mode set every marked group presents once. */
static void test_patchcmp(void)
{
    start();
    rt_r.ax = 0x0013;
    rt_int10();
    mark(50, 0, 32);                    /* unchanged pixels, but the first present after a mode set */
    rt_video_flush();
    int seen = presents;
    CHECK(last_n >= 1);
    int found = 0;
    for (int32_t k = 0; k < last_n; ++k) {
        found |= last_rects[k].y0 <= 50 && 50 < last_rects[k].y1 && last_rects[k].x0 == 0;
    }
    CHECK(found);
    wr8(0xa0000 + 3 * 320 + 5, 0x44);
    mark(3, 0, 32);
    rt_video_flush();
    CHECK_EQ(presents, seen + 1);
    CHECK(last_n == 1 && last_rects[0].x0 == 0 && last_rects[0].x1 == 32 && last_rects[0].y0 == 3 &&
          last_rects[0].y1 == 4);
    CHECK_EQ(shown_pixel(3 * 320 + 5), 0x44);
    mark(3, 0, 64);                     /* rewritten with the same pixels */
    mark(50, 0, 32);
    rt_present_due = 1;
    rt_video_flush();
    CHECK_EQ(presents, seen + 1);
    CHECK_EQ(rt_present_due, 1);        /* a present that changes no group leaves the blank due */
    rt_present_due = 0;
    int pal = palettes;
    out8(0x3c8, 0x07);                  /* a DAC port write, no row marked */
    out8(0x3c9, 0x3f);
    out8(0x3c9, 0x00);
    out8(0x3c9, 0x11);
    rt_video_flush();
    CHECK_EQ(palettes, pal + 1);        /* reaches the platform at the next present */
    CHECK_EQ(presents, seen + 1);
    wr8(0xa0000 + 3 * 320 + 40, 0x11);
    mark(3, 0, 64);
    rt_video_flush();
    CHECK_EQ(presents, seen + 2);
    CHECK(last_n == 1 && last_rects[0].x0 == 32 && last_rects[0].x1 == 64);
    wr8(0xa0000 + 7 * 320 + 100, 0x22);
    wr8(0xa0000 + 8 * 320 + 101, 0x23);
    wr8(0xa0000 + 9 * 320 + 300, 0x24);
    mark(7, 96, 128);
    mark(8, 64, 128);
    mark(9, 288, 320);
    rt_video_flush();
    CHECK_EQ(presents, seen + 3);
    CHECK(last_n == 2 && last_rects[0].x0 == 96 && last_rects[0].x1 == 128 && last_rects[0].y0 == 7 &&
          last_rects[0].y1 == 9 && last_rects[1].x0 == 288 && last_rects[1].y0 == 9);
    seen = presents;
    rt_r.ax = 0x0013;
    rt_int10();
    mark(60, 0, 32);                    /* zero before and after the mode set: presented once */
    rt_video_flush();
    CHECK_EQ(presents, seen + 1);
    mark(60, 0, 32);
    rt_video_flush();
    CHECK_EQ(presents, seen + 1);
    puts("patchcmp: only changed groups present (the view's order, no swap), equal rows merge, "
         "every group once after a mode set");
}
#endif

static const struct { const char *name; void (*run)(void); } tests[] = {
    {"exec", test_exec}, {"pit", test_pit}, {"irq0", test_irq0}, {"kbc", test_kbc},
    {"gameport", test_gameport}, {"opl", test_opl}, {"dac", test_dac},
    {"chained", test_chained}, {"frame", test_frame}, {"files", test_files}, {"memory", test_memory},
    {"int20", test_int20}, {"fmfx", test_fmfx}, {"filebuf", test_filebuf}, {"palrows", test_palrows},
    {"fmloops", test_fmloops}, {"fmvoices", test_fmvoices}, {"fmfeedback", test_fmfeedback}, {"fmlooplen", test_fmlooplen}, {"fmselect", test_fmselect}, {"fmhits", test_fmhits}, {"fmoctave", test_fmoctave}, {"fmpeak", test_fmpeak}, {"fmdrums", test_fmdrums}, {"fmdrumkit", test_fmdrumkit}, {"fmsteps", test_fmsteps}, {"fmkeep", test_fmkeep}, {"fmlfo", test_fmlfo}, {"fmlayers", test_fmlayers}, {"fmnorhythm", test_fmnorhythm}, {"paulaout", test_paulaout}, {"cursor", test_cursor},
#if !RT_EMS_GUARDS && !RT_EMS_MERGED_ALIASES
    {"guestcall", test_guestcall},
#endif
#if RT_IRQ0_BIOS_TICK && RT_IRQ_POST_RAISES
    {"biostick", test_biostick},
#endif
#if RT_DEV_DSP && !RT_DSP_CARD
    {"dsp", test_dsp},
#endif
#if RT_DOS_EMM_DEVICE
    {"emm", test_emm},
#endif
#if FM_RHYTHM && FM_DRUM_LEVEL_SHIFT
    {"fmdrumlevel", test_fmdrumlevel},
#endif
#if RT_DEV_EGA
    {"ega", test_ega}, {"egamouse", test_egamouse}, {"patch", test_patch},
#endif
#if RT_EXEC_EXEPACK
    {"exepack", test_exepack},
#endif
#if RT_PIT_UNLATCHED
    {"unlatched", test_unlatched},
#endif
#if RT_CRTC_START_PLATFORM && RT_PRESENT_PATCH
    {"crtcpatch", test_crtcplat},
#if RT_PRESENT_PATCH_COMPARE
    {"patchcmp", test_patchcmp},
#endif
#elif RT_CRTC_START_PLATFORM
    {"crtcplat", test_crtcplat},
#endif
#if RT_ASYNC_HANDLER_TABLE
    {"asynctable", test_asynctable},
#endif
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
