/* FM re-hoster: the AdLib register file as the game wrote it (runtime.h rt_opl) ->
 * commands for the four Paula voices, once per field (PAL, or NTSC with fm_ntsc). Plain C,
 * no Amiga headers: an FM checker runs it on the host against Nuked OPL. The effect tick
 * rate is the port's (port_config.h FM_EFFECT_TICK_*, port.h lists the audio constants). */
#ifndef RT_FM_PAULA_H
#define RT_FM_PAULA_H

#include <stdint.h>
#include "port_config.h"

#if !defined(FM_EFFECT_TICK_NUM) || !defined(FM_EFFECT_TICK_DEN) || !defined(FM_EFFECT_TAIL_TICKS) || \
    !defined(FM_EFFECT_TICK_HZ) || !defined(FM_EFFECT_FIXES) || !defined(FM_STATICS_ALIGNED) || \
    !defined(FM_LEVEL_SHIFT) || !defined(FM_RESERVE_SLOTS) || !defined(FM_LOOP_INDEX) || \
    !defined(FM_EFFECT_ATTACK_END) || !defined(FM_EFFECT_SHORT_FADE)
#error "port_config.h: an audio constant is missing (port.h lists them)"
#endif

#define FM_VOICES 4
#define FM_PAULA_CLOCK 3546895      /* PAL */
#define FM_FIELD_HZ 49.92           /* PAL field: 313 lines of 227 colour clocks */
#define FM_POOL_BYTES 65536         /* production loop cache */
#define FM_POOL_PAGE 256            /* loop pool unit, bytes */

struct fm_voice {
    const int8_t *loop;     /* 0: silent */
    uint16_t bytes;         /* loop length, even */
    uint16_t period;
    uint8_t volume;         /* 0..64 */
    uint8_t restart;        /* key-on or new channel: start from the first sample */
    int8_t channel;         /* source: OPL channel, FM_DRUMS the rhythm drums, -1 none */
};

/* Key-on counts, wrapping (fm_field's keyon, runtime.h rt_opl_keyon): 0-8 the channels' key-on
 * edges (B0-B8 bit 5 rising); in rhythm mode (BDh bit 5) FM_DRUMS any drum's (a BDh bit 0-4
 * rising) and FM_DRUMS + 1 + b drum bit b's (hi-hat, top cymbal, tom, snare, bass drum).
 * Sources 0-8 are the channels, FM_DRUMS the rhythm drums: a voice's channel. */
#define FM_DRUMS 9
#define FM_SOURCES 10
#define FM_KEYS 15

/* Set before fm_init and tfh_init: 1 for NTSC fields and Paula clock, 0 (default) PAL. */
extern uint8_t fm_ntsc;
/* Loop storage (Chip RAM on the Amiga): `bytes` a multiple of 4 pages. */
void fm_init(int8_t *pool, uint32_t bytes);
/* One field: `opl` the 256 register bytes, `keyon` the FM_KEYS key-on counts. In rhythm mode
 * the drums keyed in one field are one sample, played once on one voice (channel FM_DRUMS,
 * muted with any of channels 6-8). mute_mask: bits 0-8 exclude
 * OPL channels owned by samples from every voice (envelopes still advance),
 * FM_RESERVE(v) leaves Paula voice v to a sample (voice[v] silent); with FM_RESERVE_SLOTS
 * (port.h) a muted channel of 3v..3v+2 does that for voice v < 3 instead. Fills
 * `voice[FM_VOICES]`. */
#define FM_RESERVE(v) (1u << (12 + (v)))
void fm_field(const uint8_t *opl, const uint8_t *keyon, uint16_t mute_mask, struct fm_voice *voice);
/* Prerendered effect, after fm_init: OPL data writes at the sound driver's
 * ticks (FM_EFFECT_TICK_NUM / FM_EFFECT_TICK_DEN output samples each; tick 0
 * the play call), the layout of a port's effect capture. */
#define FM_EFFECT_RATE 16572        /* the OPL rate / 3; Paula period 214 PAL */
struct fm_write { uint16_t tick; uint8_t reg, value; };
/* Renders the effect from registers `opl`, at most max samples: mixed in
 * buf[0..max) (16 bits), then signed 8-bit at full scale in place from
 * (int8_t *)buf; its peak in OPL units in *level (a full-scale voice is one
 * channel at 0 dB, FM_EFFECT_FULL). Returns the samples. The effect ends
 * FM_EFFECT_FADE samples after its last 20 ms window within FM_EFFECT_END_DB
 * of its loudest (mean |sample|), faded out linearly over them (a driver's slow
 * fades). Tunable; change FM_EFFECT_VERSION with them. */
#define FM_EFFECT_FULL 4095
#define FM_EFFECT_END_DB 30
#define FM_EFFECT_FADE (FM_EFFECT_RATE / 5)
/* Bumped whenever fm_effect's output for the same input changes: it keys the
 * Amiga's cache of rendered effects (the port's audio shell). */
#if FM_EFFECT_FIXES
#define FM_EFFECT_VERSION 3
#else
#define FM_EFFECT_VERSION 2
#endif
uint32_t fm_effect(const uint8_t *opl, const struct fm_write *w, uint32_t n, int16_t *buf, uint32_t max,
                   uint32_t *level);
/* Loops rendered since fm_init (cost statistics). */
extern uint32_t fm_renders;

#endif
