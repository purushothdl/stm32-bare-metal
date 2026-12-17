#ifndef I2C_BUS_H
#define I2C_BUS_H

#include "i2c.h"

/*
 * The two halves of a write transaction, shared by i2c.c (polled bytes) and
 * i2c_dma.c (DMA bytes). Private to those two files: programs use i2c.h and
 * i2c_dma.h.
 */

/* Start, address, wait for the answer. On I2C_OK the bus is ours and DR
   wants its first data byte; on anything else a stop has already been sent. */
i2c_result_t i2c_begin(uint8_t addr);

/* Waits until the last byte has fully left and been answered (BTF, or AF),
   then stops. If r is already an error it only stops. Returns the result. */
i2c_result_t i2c_end(i2c_result_t r);

#endif
