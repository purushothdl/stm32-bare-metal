#ifndef DETECT_H
#define DETECT_H

#include <stdint.h>
#include "sampler.h"

#define KNOCK_MG        3500u               /* a first guess, between movement and a tap */

/*
 * Looks for knocks.
 *
 *   recorder_task  --> detect_offer() puts a copy of each reading in Detect's tray
 *   detect_task    --> compares it with the reading 1 ms before
 *
 * A jump is how much the acceleration changed in that 1 ms, in mg, the changes
 * on X, Y and Z added together. A jump of KNOCK_MG or more is a knock.
 */

/* Before baton_start(): the tray. */
void detect_init(void);

/* For Record. Never waits: if Detect is too far behind, the copy is dropped and
   counted. */
void detect_offer(const reading_t *r);

/* The task. Sleeps until its tray has a reading. */
void detect_task(void);

/* For other tasks. */
uint32_t detect_take_biggest(void);         /* biggest jump since the last call */
uint32_t detect_dropped(void);              /* readings it was too late to check */

/* For the watchdog check: how many readings Detect has taken so far, and how
   many are in its tray. With none waiting, Detect has nothing to do. */
void detect_progress(uint32_t *taken, uint32_t *waiting);

#endif
