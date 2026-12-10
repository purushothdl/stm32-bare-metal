#ifndef RECORDER_H
#define RECORDER_H

#include <stdint.h>
#include "mpu6500.h"

/*
 * Reads the MPU-6500 1000 times a second.
 *
 *   TIM3 (every 1 ms)  --> starts a DMA read of the sensor
 *   DMA interrupt      --> puts the reading in the tray (a Baton queue)
 *   recorder_task      --> empties the tray, and gives Detect a copy of each reading
 *
 * Owns TIM3, SPI1 and DMA2 streams 0 and 3 once the task is running.
 */

#define RECORDER_HZ     1000u

typedef struct {
    uint32_t number;                        /* the timer beat that started it, from 1 */
    uint8_t bytes[MPU6500_SAMPLE_LEN];
} reading_t;

typedef struct {
    uint32_t beats;                         /* readings that should exist */
    uint32_t received;                      /* readings that reached the task */
    uint32_t missing;                       /* gaps in the numbers the task received */
    uint32_t dead;                          /* received, but with no sensor behind them */
    /* Why readings went missing: */
    uint32_t skipped;                       /* the last read was still running */
    uint32_t failed;                        /* the DMA reported an error */
    uint32_t lost;                          /* the tray was full */
} recorder_counts_t;

/* Before baton_start(): SPI, the sensor reset (about 200 ms) and the tray.
   Returns 0 if the sensor does not answer. */
int recorder_init(void);

/* The task. Starts the timer, then never stops. */
void recorder_task(void);

/* For other tasks. A reading may be on its way, so beats can be a few more than
   received + missing. */
void recorder_counts(recorder_counts_t *c);
void recorder_latest(reading_t *r);

#endif
