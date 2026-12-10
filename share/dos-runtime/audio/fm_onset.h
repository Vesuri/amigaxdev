/* Key-on restarts on their tick (PORT.md, "fm_field takes the key-on edges once per field"):
 * which Paula voice a platform starts when. Plain C, no Amiga headers; the platform keeps the
 * Paula writes (the DMA-off wait, the loop, period and volume) and each voice's pending command.
 *
 * Time is the platform's own ticks (its timer interrupt at the guest timer's rate). A key-on's
 * rt_opl_keyon_at stamp counts IRQ0 deliveries, which fall behind the ticks while the runtime
 * holds or posts them; fm_onset_tick records rt_irq0_runs at each tick's entry, and the stamp
 * finds the tick its delivery ran in. A restart for a key-on edge is armed for that tick plus
 * the delay and started from that tick's interrupt; a restart without an edge this field (a
 * new channel, a sample's voice), one whose tick is already past or older than the ticks kept,
 * or one no tick reaches within the timeout starts at the vertical blank. An armed voice that
 * goes silent or plays another channel (a louder note took it, a sample was lent it) is
 * disarmed; a second key-on arms it again for the newer tick. The platform's pending command
 * carries each field's pitch and level to the start.
 *
 * Calls: fm_onset_tick from each tick's interrupt, before the guest's IRQ0 delivery of that
 * tick; fm_onset_field after fm_field (and after the platform lends voices to samples), and
 * fm_onset_vblank at the vertical blank, both with the tick interrupt held off (Disable). */
#ifndef RT_FM_ONSET_H
#define RT_FM_ONSET_H

#include <stdint.h>
#include "fm_paula.h"

#define FM_ONSET_RING 64            /* ticks remembered; a delay must stay below */

struct fm_onset_stats {
    uint32_t on_tick;               /* started on their tick */
    uint32_t late;                  /* left to the vertical blank: tick past or not found */
    uint32_t timeouts;              /* armed, no tick within the timeout: the vertical blank */
    uint32_t tick_late;             /* started from a tick past theirs (ticks skipped) */
    uint32_t slack;                 /* fewest ticks left when one was armed */
};
extern struct fm_onset_stats fm_onset_stats;

/* delay: ticks from a key-on's tick to its start (the port's measured lag, below
 * FM_ONSET_RING; 0: every restart at the vertical blank, the control); timeout: fields an armed
 * voice waits for its tick. */
void fm_onset_init(uint8_t delay, uint8_t timeout);
/* Each tick's entry, irq0_runs = rt_irq0_runs then: the voices (bit c) whose tick this is,
 * disarmed; the platform starts them from their pending commands. */
uint16_t fm_onset_tick(uint32_t irq0_runs);
/* After fm_field: v the field's commands (the platform's pending ones), keyon and keyon_at the
 * field's copies of rt_opl_keyon and rt_opl_keyon_at. A voice it arms has restart cleared. */
void fm_onset_field(struct fm_voice *v, const uint8_t *keyon, const uint32_t *keyon_at);
/* The vertical blank: the armed voices out of time, disarmed; the platform starts them now. */
uint16_t fm_onset_vblank(void);
/* The voices waiting for their tick: the vertical blank leaves them alone. */
uint16_t fm_onset_armed(void);

#endif
