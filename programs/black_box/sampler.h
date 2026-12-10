#ifndef SAMPLER_H
#define SAMPLER_H

#include <stdint.h>
#include "mpu6500.h"

/*
 * Reads the MPU-6500 1000 times a second, with no help from any task.
 *
 *   TIM3 (every 1 ms)  --> starts a DMA read of the sensor
 *   DMA interrupt      --> puts the reading in the tray (a Baton queue)
 *
 * Owns TIM3, SPI1 and DMA2 streams 0 and 3.
 */

#define SAMPLER_HZ      1000u

typedef struct {
    uint32_t number;                        /* the timer beat that started it, from 1 */
    uint8_t bytes[MPU6500_SAMPLE_LEN];
} reading_t;

typedef struct {
    uint32_t beats;                         /* readings that should exist */
    /* Why some do not: */
    uint32_t skipped;                       /* the last read was still running */
    uint32_t failed;                        /* the DMA reported an error */
    uint32_t lost;                          /* the tray was full */
} sampler_counts_t;

/* Before baton_start(): SPI, the sensor reset (about 200 ms) and the tray.
   Returns 0 if the sensor does not answer. */
int sampler_init(void);

/* For Record. */
void sampler_start(void);                   /* the timer, once Baton is running */
void sampler_receive(reading_t *r);         /* sleeps until the tray has a reading */

/* For other tasks. */
void sampler_counts(sampler_counts_t *c);

#endif
