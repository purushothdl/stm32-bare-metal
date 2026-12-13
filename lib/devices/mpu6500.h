#ifndef MPU6500_H
#define MPU6500_H

#include <stdint.h>

/*
 * MPU-6500 over SPI (lib/core/spi.c, chip select PB6). The chip is always a slave.
 * Address byte = R/W bit (1 = read) + 7-bit register address; data follows
 * (product spec 6.5 p.34). SCLK max 1 MHz (Table 7 p.16), so use BR 6 or 7.
 * Register numbers are from the register map (RM-MPU-6500A-00).
 */
#define MPU6500_REG_GYRO_CONFIG         0x1Bu   /* 27 */
#define MPU6500_REG_ACCEL_CONFIG        0x1Cu   /* 28 */
#define MPU6500_REG_ACCEL_XOUT_H        0x3Bu   /* 59, first of the data registers */
#define MPU6500_REG_SIGNAL_PATH_RESET   0x68u   /* 104 */
#define MPU6500_REG_USER_CTRL           0x6Au   /* 106 */
#define MPU6500_REG_PWR_MGMT_1          0x6Bu   /* 107 */
#define MPU6500_REG_WHO_AM_I            0x75u   /* 117, reads 0x70 */

#define MPU6500_WHO_AM_I_VALUE          0x70u
#define MPU6500_ADDR_READ               0x80u   /* bit 7 of the address byte */

/* Registers 59-72 (register map p.31-34): accel X Y Z, temperature, gyro X Y Z,
   each two bytes, high byte first. */
#define MPU6500_SAMPLE_LEN              14u

uint8_t mpu6500_read(uint8_t reg);
void mpu6500_write(uint8_t reg, uint8_t value);

/* Burst read (product spec p.34): len bytes from reg onwards, with chip select
   low the whole time. */
void mpu6500_read_burst(uint8_t reg, uint8_t *buf, uint32_t len);

/* Reset sequence for SPI (register map p.42), then SPI-only mode (p.40).
   Takes about 200 ms, waiting with wait_ms. mpu6500_reset() waits with
   delay.h's delay_ms, which only works where nothing else uses SysTick; under
   an RTOS, pass its own delay. */
void mpu6500_reset_wait(void (*wait_ms)(uint32_t ms));
void mpu6500_reset(void);
void mpu6500_spi_only(void);            /* the last step alone */

/* How much motion fits in a reading. Wider holds more, in coarser steps. */
typedef enum {
    MPU6500_RANGE_NARROW,               /* +-2 g and +-250 deg/s, what a reset leaves */
    MPU6500_RANGE_WIDE                  /* +-16 g and +-2000 deg/s */
} mpu6500_range_t;

/* Returns 0 if the sensor did not take it. A reset goes back to narrow. */
int mpu6500_set_range(mpu6500_range_t range);
int mpu6500_has_range(mpu6500_range_t range);

#endif
