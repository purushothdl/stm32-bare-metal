#ifndef I2C_DMA_H
#define I2C_DMA_H

#include <stdint.h>
#include "i2c.h"

/*
 * Long I2C1 writes by DMA: the call starts the transfer and returns, and the
 * bytes go out while the CPU does other work. i2c_init() first.
 *
 *   i2c_dma_write()   polled start and address, then DMA1 stream 7 feeds DR
 *   DMA interrupt     last byte handed over: wait for it to leave, stop
 *   I2C1 error IRQ    the device refused a byte: abandon, stop
 *
 * While i2c_dma_busy(), I2C1 and the data buffer belong to this module: the
 * caller must not change the buffer, and polled calls get I2C_BUSY.
 *
 * The data must hold everything after the address, the device's prefix byte
 * included: DMA requests have to be on before the address is answered
 * (RM0390 24.3.8), so no polled byte can go in between.
 */
#define I2C_DMA_IRQ_PRIORITY  2u        /* under the UART (1): a 46 us wait runs in it */

void i2c_dma_init(void);

/* Returns once the address is answered and DMA has the bus, or with the
   error that stopped it before then (nothing is in flight in that case). */
i2c_result_t i2c_dma_write(uint8_t addr, const uint8_t *data, uint32_t n);

int i2c_dma_busy(void);

/* Bytes DMA has not yet handed to I2C1 (the stream's NDTR). */
uint32_t i2c_dma_remaining(void);

/* How the last write ended. Meaningful once !i2c_dma_busy(). */
i2c_result_t i2c_dma_result(void);

#endif
