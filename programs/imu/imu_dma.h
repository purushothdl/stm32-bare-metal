#ifndef IMU_DMA_H
#define IMU_DMA_H

#include <stdint.h>
#include "mpu6500.h"

/*
 * Reading the MPU-6500 by DMA at a fixed rate. While a stream runs, SPI1 belongs
 * to it: no polled sensor access, and no single mpu6500_dma reads. It also uses
 * SysTick for its timing, so no delay_us() or delay_ms() while it runs.
 */

/* A stream: TIM3 starts each read, the DMA interrupt finishes it. */
#define IMU_STREAM_MIN_HZ   20u             /* keeps TIM3's ARR inside 16 bits */
#define IMU_STREAM_MAX_HZ   5000u           /* faster than a read can finish, on purpose */

typedef struct {
    uint32_t number;                        /* counts good reads; 0 = none yet */
    uint8_t bytes[MPU6500_SAMPLE_LEN];
} imu_sample_t;

typedef struct {
    uint32_t count;                         /* how many times were measured */
    uint32_t min, max, sum;                 /* CPU cycles */
} imu_span_t;

typedef struct {
    uint32_t beats;                         /* TIM3 handler runs */
    imu_span_t period;                      /* from one TIM3 handler run to the next */
    imu_span_t ready;                       /* from the TIM3 handler that started a read to its
                                               sample being published; good reads only */
} imu_stream_stats_t;

void imu_stream_start(uint32_t hz);         /* also zeroes the counts and times */

/* Returns 0 if the last read never completed (it has been cleaned up). */
int imu_stream_stop(void);

void imu_stream_latest(imu_sample_t *s);    /* number and bytes of the same read */
uint32_t imu_stream_skipped(void);          /* timer beats that found a read running */
uint32_t imu_stream_failed(void);           /* reads that ended with an error */
uint32_t imu_stream_beats(void);            /* may be read while the stream runs */

/* All the times. Read it only after imu_stream_stop(): the handlers write it. */
const imu_stream_stats_t *imu_stream_stats(void);

#endif
