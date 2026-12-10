/* Key-on restarts on their tick (fm_onset.h). */
#include "fm_onset.h"

static uint32_t entry[FM_ONSET_RING];   /* rt_irq0_runs at each tick's entry, by tick */
static uint32_t now;                    /* ticks entered */
static uint32_t target[FM_VOICES];
static int8_t armed_channel[FM_VOICES];
static uint8_t armed_fields[FM_VOICES], last_keyon[FM_SOURCES], delay, timeout;
static volatile uint16_t armed;
struct fm_onset_stats fm_onset_stats;

void fm_onset_init(uint8_t d, uint8_t t)
{
    uint8_t i;
    delay = d < FM_ONSET_RING ? d : FM_ONSET_RING - 1;
    timeout = t ? t : 1;
    armed = 0;
    for (i = 0; i < FM_VOICES; ++i) {
        armed_channel[i] = -1;
        armed_fields[i] = 0;
    }
    for (i = 0; i < FM_SOURCES; ++i) {
        last_keyon[i] = 0;
    }
    fm_onset_stats.on_tick = fm_onset_stats.late = fm_onset_stats.timeouts = fm_onset_stats.tick_late = 0;
    fm_onset_stats.slack = 0xffffffffu;
}

uint16_t fm_onset_tick(uint32_t irq0_runs)
{
    uint16_t due = 0, a = armed;
    uint8_t c;
    entry[now % FM_ONSET_RING] = irq0_runs;
    for (c = 0; a && c < FM_VOICES; ++c) {
        if ((a >> c & 1) && (int32_t)(now - target[c]) >= 0) {
            due |= (uint16_t)(1u << c);
            if (now == target[c]) {
                ++fm_onset_stats.on_tick;
            } else {
                ++fm_onset_stats.tick_late;
            }
        }
    }
    armed = (uint16_t)(a & ~due);
    ++now;
    return due;
}

/* The tick a key-on stamped `runs` ran in: the newest kept one entered with fewer deliveries;
 * 0 and *found clear when none is kept. */
static uint32_t key_tick(uint32_t runs, int *found)
{
    uint32_t k;
    for (k = 1; k < FM_ONSET_RING && k <= now; ++k) {
        uint32_t t = now - k;
        if ((int32_t)(runs - entry[t % FM_ONSET_RING]) > 0) {
            *found = 1;
            return t;
        }
    }
    *found = 0;
    return 0;
}

void fm_onset_field(struct fm_voice *v, const uint8_t *keyon, const uint32_t *keyon_at)
{
    uint16_t a = armed;
    uint8_t c;
    for (c = 0; c < FM_VOICES; ++c) {
        uint16_t bit = (uint16_t)(1u << c);
        int8_t ch = v[c].channel;
        if (!v[c].loop || ch != armed_channel[c]) {
            a &= (uint16_t)~bit;    /* silent, or another channel on the voice: not the armed note */
        }
        if (v[c].loop && v[c].restart) {
            int found = 0;
            uint32_t t;
            a &= (uint16_t)~bit;
            if (!delay || ch < 0 || ch >= FM_SOURCES || keyon[ch] == last_keyon[ch]) {
                continue;           /* no key-on edge: at the vertical blank */
            }
            t = key_tick(keyon_at[ch], &found) + delay;
            if (found && (int32_t)(t - now) > 0) {
                target[c] = t;
                armed_channel[c] = ch;
                armed_fields[c] = 0;
                a |= bit;
                v[c].restart = 0;
                if (t - now < fm_onset_stats.slack) {
                    fm_onset_stats.slack = t - now;
                }
            } else {
                ++fm_onset_stats.late;
            }
        }
    }
    armed = a;
    for (c = 0; c < FM_SOURCES; ++c) {
        last_keyon[c] = keyon[c];
    }
}

uint16_t fm_onset_vblank(void)
{
    uint16_t due = 0, a = armed;
    uint8_t c;
    for (c = 0; a && c < FM_VOICES; ++c) {
        if ((a >> c & 1) && ++armed_fields[c] >= timeout) {
            due |= (uint16_t)(1u << c);
            ++fm_onset_stats.timeouts;
        }
    }
    armed = (uint16_t)(a & ~due);
    return due;
}

uint16_t fm_onset_armed(void)
{
    return armed;
}
