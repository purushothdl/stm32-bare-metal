#ifndef IMU_VALUES_H
#define IMU_VALUES_H

#include <stdint.h>
#include "mpu6500.h"

/*
 * The 14 sample bytes (registers 59-72) turned into numbers, and printing them.
 * It does not read the sensor: the bytes can come from a polled or a DMA read.
 */
typedef struct {
    int32_t accel_raw[3];                   /* X, Y, Z in counts */
    int32_t gyro_raw[3];
    int32_t accel_mg[3];                    /* 1000 mg = 1 g */
    int32_t gyro_tenths[3];                 /* tenths of a deg/s: -57 is -5.7 */
} imu_values_t;

/* b holds MPU6500_SAMPLE_LEN bytes. range is the one the sensor was set to when
   it measured them: the bytes do not say. */
void imu_decode(const uint8_t *b, mpu6500_range_t range, imu_values_t *v);

void imu_print_long(const imu_values_t *v);     /* one line per axis, counts and units */
void imu_print_short(const imu_values_t *v);    /* one line, units only */
void imu_print_csv(const imu_values_t *v);      /* ,ax,ay,az,gx,gy,gz: units, no new line */

/* A value given in tenths, e.g. -57 prints as -5.7. */
void imu_print_tenths(int32_t v);

#endif
