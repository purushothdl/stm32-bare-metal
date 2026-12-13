#ifndef RECORDER_H
#define RECORDER_H

#include <stdint.h>
#include "sampler.h"

/*
 * The Record task. It takes every reading from the sampler, saves it, and gives
 * Detect a copy.
 *
 * The recording is the last 2 seconds of readings. After a knock it runs on for
 * one more second and then freezes, with the knock in the middle.
 */

#define RECORDER_BEFORE 1000u               /* readings kept before the knock */
#define RECORDER_AFTER  1000u               /* and from the knock onwards */
#define RECORDER_LENGTH (RECORDER_BEFORE + RECORDER_AFTER)

typedef struct {
    uint32_t received;                      /* readings that reached the task */
    uint32_t missing;                       /* gaps in their numbers */
    uint32_t dead;                          /* received, but with no sensor behind them */
    int sensor_ok;                          /* 0 while it is gone */
    uint32_t set_ups;                       /* times it was reset and given its range: 1 is normal */
} recorder_counts_t;

/* The task. Starts the sampler, then never stops. */
void recorder_task(void);

/* For other tasks. A reading may be on its way, so the sampler's beats can be a
   few more than received + missing. */
void recorder_counts(recorder_counts_t *c);
void recorder_latest(reading_t *r);

/* For Detect: the number of the reading that jumped. Ignored if a knock is
   already held, or if there is not yet a second of readings before it. */
void recorder_knock(uint32_t number);

/* For Talk. */
void recorder_arm(void);                    /* forget the knock and record again */
uint32_t recorder_knock_number(void);       /* 0 if there is none */
int recorder_saved(void);                   /* 1 once the recording is frozen */
const reading_t *recorder_reading(uint32_t number);     /* 0 if it is not in the recording */

#endif
