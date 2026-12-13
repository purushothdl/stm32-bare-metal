#ifndef WATCHDOG_H
#define WATCHDOG_H

/*
 * The independent watchdog (IWDG, RM0390 section 20): a countdown on its own
 * 32 kHz clock. If nothing restarts it within about 1 s, the chip resets.
 *
 * Talk restarts it, from its loop and between dump lines, but only while
 * Record and Detect are making progress (talk.c, tend()). So the board resets
 * if any task spins (Talk gets no turn) or waits forever (Talk sees no progress).
 */

/* Call once, before baton_start(). Saves why the chip last reset, then starts
   the countdown. Once started, it cannot be stopped until the next reset. */
void watchdog_start(void);

/* Restarts the countdown. */
void watchdog_kick(void);

/* Why the chip last reset: "watchdog", "software", "power on", "reset pin"... */
const char *watchdog_last_reset(void);

#endif
