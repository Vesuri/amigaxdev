/* fm-render: an OPL trace (the DOS reference's opl.csv: "ms,reg,value", reg and value hex)
 * played through a re-hoster (audio/fm_paula.c) and a modelled Paula into a mono WAV, on the
 * host, so a port can compare its audio before and after a change. Built and run by
 * tools/fm-render, which picks the audio directory (the shared one, or a port's older copy).
 *
 * The timeline is the Amiga's: fields of 313 lines (263 NTSC), the game's timer ticking at its
 * rate (each tick's entry counted as the runtime counts IRQ0 deliveries, the key-ons stamped
 * with that count), the field task `lag` after each vertical blank taking the registers and
 * key-on counts as they are then. Paula plays each channel's loop from its location and length,
 * reloads them at the loop's end, restarts a channel when its DMA is switched back on, and takes
 * period and volume at once; output is the channels' sum, zero-order held, at OUT_RATE.
 *
 * Backends:
 *   paula_out (audio/paula_out.c, when the directory has it): the shared backend, called as a
 *     platform does (po_tick at each tick's entry, po_vblank, po_field after fm_field).
 *   legacy N: a key-on's restart at its tick + N timer ticks (at once when that has passed), the
 *     voice's command held until then; every other command at the field task. N < 0: every
 *     command and restart at the field task. Approximates the ports' own backends. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fm_paula.h"
#ifdef FM_RENDER_PAULA_OUT
#include "paula_out.h"
#endif
#ifndef FM_KEYS
#define FM_KEYS 9                   /* an older re-hoster: the channels' key-ons only */
#endif

#define OUT_RATE 44100
#define MAX_WRITES 4000000

struct chan {
    volatile const int8_t *lc;
    volatile uint16_t len, per, vol;
};
static struct chan regs[FM_VOICES];
static struct {
    int on;
    const int8_t *cur;
    uint32_t bytes;
    double pos;
} pv[FM_VOICES];
static const int8_t zero4[4];
static double paula_clock;
static unsigned dma_starts;

static void restart_voice(int c)
{
    pv[c].on = 1;
    pv[c].cur = (const int8_t *)regs[c].lc;
    pv[c].bytes = 2u * regs[c].len;
    pv[c].pos = 0;
}

#ifdef FM_RENDER_PAULA_OUT
static struct po_channel po_regs[FM_VOICES];

void plat_paula_dma(uint16_t dmacon)
{
    int c;
    for (c = 0; c < FM_VOICES; ++c) {
        if (!(dmacon & (1u << c))) continue;
        if (dmacon & 0x8000u) {
            if (!pv[c].on) {
                regs[c].lc = po_regs[c].lc;
                regs[c].len = po_regs[c].len;
                restart_voice(c);
                ++dma_starts;
            }
        } else {
            pv[c].on = 0;
        }
    }
}

void plat_paula_wait(uint16_t lines)
{
    (void)lines;
}

/* The backend's register writes as Paula sees them. */
static void sync_regs(void)
{
    int c;
    for (c = 0; c < FM_VOICES; ++c) {
        regs[c].lc = po_regs[c].lc;
        regs[c].len = po_regs[c].len;
        regs[c].per = po_regs[c].per;
        regs[c].vol = po_regs[c].vol;
    }
}
#endif

static int16_t paula_sample(void)
{
    int32_t mix = 0;
    int c;
    for (c = 0; c < FM_VOICES; ++c) {
        uint16_t per = regs[c].per < 124 ? 124 : regs[c].per, vol = regs[c].vol > 64 ? 64 : regs[c].vol;
        if (!pv[c].on || !pv[c].cur || !pv[c].bytes) continue;
        mix += pv[c].cur[(uint32_t)pv[c].pos] * vol;
        pv[c].pos += paula_clock / per / OUT_RATE;
        while (pv[c].pos >= pv[c].bytes) {
            pv[c].pos -= pv[c].bytes;
            pv[c].cur = (const int8_t *)regs[c].lc;
            pv[c].bytes = 2u * regs[c].len;
            if (!pv[c].bytes || !pv[c].cur) {
                pv[c].on = 0;
                break;
            }
        }
    }
    if (mix > 32767) mix = 32767;
    if (mix < -32768) mix = -32768;
    return (int16_t)mix;
}

static void put32(FILE *f, uint32_t v)
{
    fputc(v & 255, f); fputc(v >> 8 & 255, f); fputc(v >> 16 & 255, f); fputc(v >> 24 & 255, f);
}

static void put16(FILE *f, uint16_t v)
{
    fputc(v & 255, f); fputc(v >> 8 & 255, f);
}

static struct { double ms; uint8_t reg, value; } *w;
static int8_t pool[FM_POOL_BYTES];

static void usage(void)
{
    fprintf(stderr, "usage: fm_render [-t TICK_HZ] [-d DELAY] [-s STEPS] [-l LEGACY_TICKS] [-g LAG_MS] "
            "[-f FROM_S] [-u TO_S] [-n] -o OUT.wav OPL.CSV\n");
    exit(2);
}

int main(int argc, char **argv)
{
    double tick_hz = 0, lag_ms = 2, from_s = 0, to_s = 1e9, line_s, t, next_tick = 0, next_sample = 0;
    int delay = 0, steps = 1, legacy = -1000, ntsc = 0, i, c;
    const char *out = 0, *in;
    unsigned n = 0, k = 0, lines, line = 0, lag_line, ticks = 0, field = 0;
    uint32_t runs = 0, keyon_at[10] = {0};
    double tick_t[64] = {0};
    uint8_t opl[256] = {0}, keyon[FM_KEYS > 15 ? FM_KEYS : 15] = {0}, snap[256], skey[sizeof keyon];
    struct fm_voice v[FM_VOICES];
    struct { int armed; double at; struct fm_voice cmd; } arm[FM_VOICES];
    unsigned long samples = 0, restarts = 0, armed_n = 0, late = 0;
    FILE *f, *o;
    char buf[256];

    for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; ++i) {
        char opt = argv[i][1];
        if (opt == 'n') { ntsc = 1; continue; }
        if (i + 1 >= argc) usage();
        switch (opt) {
        case 't': tick_hz = atof(argv[++i]); break;
        case 'd': delay = atoi(argv[++i]); break;
        case 's': steps = atoi(argv[++i]); break;
        case 'l': legacy = atoi(argv[++i]); break;
        case 'g': lag_ms = atof(argv[++i]); break;
        case 'f': from_s = atof(argv[++i]); break;
        case 'u': to_s = atof(argv[++i]); break;
        case 'o': out = argv[++i]; break;
        default: usage();
        }
    }
    if (i != argc - 1 || !out) usage();
    in = argv[i];
#ifndef FM_RENDER_PAULA_OUT
    if (legacy == -1000) legacy = -1;   /* no shared backend in this audio directory */
#endif
    if (legacy != -1000 && tick_hz <= 0 && legacy >= 0) {
        fprintf(stderr, "fm_render: legacy N needs the timer's rate (-t)\n");
        return 2;
    }
    if (!(f = fopen(in, "r"))) { perror(in); return 1; }
    if (!(w = malloc(sizeof *w * MAX_WRITES))) return 1;
    while (fgets(buf, sizeof buf, f)) {
        double ms;
        unsigned reg, value;
        if (sscanf(buf, "%lf,%x,%x", &ms, &reg, &value) != 3 || reg > 255) continue;
        if (n == MAX_WRITES) { fprintf(stderr, "fm_render: trace too long\n"); return 1; }
        w[n].ms = ms; w[n].reg = (uint8_t)reg; w[n].value = (uint8_t)value; ++n;
    }
    fclose(f);
    if (!n) { fprintf(stderr, "fm_render: no writes in %s\n", in); return 1; }

    fm_ntsc = (uint8_t)ntsc;
    lines = ntsc ? 263 : 313;
    paula_clock = ntsc ? 3579545.0 : 3546895.0;
    line_s = ntsc ? 227.5 / 3579545.0 : 227.0 / 3546895.0;
    lag_line = (unsigned)(lag_ms / 1000.0 / line_s);
    if (lag_line >= lines) lag_line = lines - 1;
#ifdef FM_RENDER_PAULA_OUT
    if (legacy == -1000) po_init(po_regs, zero4, (uint8_t)delay, (uint8_t)steps);
#endif
    fm_init(pool, sizeof pool);
#ifdef FM_RENDER_PAULA_OUT
    if (legacy == -1000) {
        po_start();
        sync_regs();
    }
#endif
    if (legacy != -1000) {
        for (c = 0; c < FM_VOICES; ++c) {
            regs[c].lc = zero4; regs[c].len = 2; regs[c].per = 124; regs[c].vol = 0;
            restart_voice(c);
        }
    }
    memset(arm, 0, sizeof arm);
    memset(v, 0, sizeof v);

    if (!(o = fopen(out, "wb"))) { perror(out); return 1; }
    fwrite("RIFF\0\0\0\0WAVEfmt ", 1, 16, o);
    put32(o, 16); put16(o, 1); put16(o, 1); put32(o, OUT_RATE); put32(o, OUT_RATE * 2); put16(o, 2); put16(o, 16);
    fwrite("data\0\0\0\0", 1, 8, o);

    t = w[0].ms / 1000.0;           /* the trace plays from its start; output from from_s */
    while (k < n || t < w[n - 1].ms / 1000.0 + 2.0) {
        double t_ms = t * 1000.0;
        if (t > to_s) break;
        /* the timer's tick: its entry, then the delivery that the writes after it count in */
        if (tick_hz > 0 && t >= next_tick) {
#ifdef FM_RENDER_PAULA_OUT
            if (legacy == -1000) {
                po_tick(runs, (uint16_t)line);
                sync_regs();
            }
#endif
            tick_t[ticks % 64] = t;
            ++ticks;
            ++runs;
            next_tick += 1.0 / tick_hz;
        }
        while (k < n && w[k].ms <= t_ms) {
            uint8_t r = w[k].reg, val = w[k].value, old = opl[r];
            if (r >= 0xb0 && r <= 0xb8 && (val & 0x20) && !(old & 0x20)) {
                ++keyon[r - 0xb0];
                keyon_at[r - 0xb0] = runs;
            }
            if (r == 0xbd && (val & 0x20)) {
                uint8_t rise = (uint8_t)(val & ~old & 0x1f), b;
                if (!(old & 0x20)) rise = (uint8_t)(val & 0x1f);
                for (b = 0; b < 5; ++b) {
                    if (rise & (1u << b) && FM_KEYS > 10) ++keyon[10 + b];
                }
                if (rise && FM_KEYS > 9) {
                    ++keyon[9];
                    keyon_at[9] = runs;
                }
            }
            opl[r] = val;
            ++k;
        }
        if (line == 0) {
#ifdef FM_RENDER_PAULA_OUT
            if (legacy == -1000) {
                po_vblank();
                sync_regs();
            }
#endif
        }
        if (line == lag_line) {
            memcpy(snap, opl, sizeof snap);
            memcpy(skey, keyon, sizeof skey);
            fm_field(snap, skey, 0, v);
#ifdef FM_RENDER_PAULA_OUT
            if (legacy == -1000) {
                po_field(v, 0, skey, keyon_at);
                sync_regs();
            }
#endif
            if (legacy != -1000) {
                for (c = 0; c < FM_VOICES; ++c) {
                    int ch = v[c].channel;
                    double at = -1;
                    if (arm[c].armed && !v[c].restart) {
                        arm[c].cmd = v[c];  /* an armed voice waits for its restart */
                        arm[c].cmd.restart = 1;
                        continue;
                    }
                    if (v[c].restart && legacy >= 0 && ch >= 0 && ch < 10) {
                        uint32_t stamp = keyon_at[ch], back = runs - stamp;
                        if (back < 60) {
                            at = tick_t[(ticks - 1 - back) % 64] + legacy / tick_hz;
                        }
                    }
                    if (at > t) {
                        arm[c].armed = 1; arm[c].at = at; arm[c].cmd = v[c];
                        ++armed_n;
                        continue;
                    }
                    if (at >= 0) ++late;
                    arm[c].armed = 0;
                    regs[c].lc = v[c].loop ? v[c].loop : zero4;
                    regs[c].len = (uint16_t)((v[c].loop ? v[c].bytes : 4) / 2);
                    regs[c].per = v[c].period;
                    regs[c].vol = v[c].loop ? v[c].volume : 0;
                    if (v[c].restart) {
                        restart_voice(c);
                        ++restarts;
                    }
                }
            }
        }
        if (legacy != -1000) {
            for (c = 0; c < FM_VOICES; ++c) {
                if (arm[c].armed && t >= arm[c].at) {
                    struct fm_voice *a = &arm[c].cmd;
                    regs[c].lc = a->loop ? a->loop : zero4;
                    regs[c].len = (uint16_t)((a->loop ? a->bytes : 4) / 2);
                    regs[c].per = a->period;
                    regs[c].vol = a->loop ? a->volume : 0;
                    restart_voice(c);
                    ++restarts;
                    arm[c].armed = 0;
                }
            }
        }
        /* this line's output */
        t += line_s;
        while (next_sample < t) {
            int16_t s = paula_sample();
            if (next_sample >= from_s) {
                put16(o, (uint16_t)s);
                ++samples;
            }
            next_sample += 1.0 / OUT_RATE;
        }
        if (++line == lines) {
            line = 0;
            ++field;
        }
    }
    fseek(o, 4, SEEK_SET); put32(o, (uint32_t)(36 + samples * 2));
    fseek(o, 40, SEEK_SET); put32(o, (uint32_t)(samples * 2));
    fclose(o);
#ifdef FM_RENDER_PAULA_OUT
    if (legacy == -1000) {
        printf("fm-render: %s: %.1f s, %u fields, paula_out delay %d steps %d: restarts %lu, on time %lu, "
               "late %lu, untimed %lu, steps %lu; loop renders %lu\n", out, samples / (double)OUT_RATE, field,
               delay, steps, (unsigned long)po_stats.restarts, (unsigned long)po_stats.timed,
               (unsigned long)po_stats.late, (unsigned long)po_stats.untimed, (unsigned long)po_stats.steps,
               (unsigned long)fm_renders);
        return 0;
    }
#endif
    printf("fm-render: %s: %.1f s, %u fields, legacy %d: restarts %lu (%lu armed, %lu past their time); "
           "loop renders %lu\n", out, samples / (double)OUT_RATE, field, legacy, restarts, armed_n, late,
           (unsigned long)fm_renders);
    return 0;
}
