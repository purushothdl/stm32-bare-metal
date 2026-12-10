#ifndef MPU6500_DMA_H
#define MPU6500_DMA_H

#include <stdint.h>
#include "mpu6500.h"

/*
 * Reading one MPU-6500 sample by DMA. SPI1 must already be set up (spi_init).
 * From start() until finish() returns, SPI1 belongs to this module: no polled
 * sensor access.
 */
#define MPU6500_DMA_POLL 0                  /* the caller waits with arrived() or finish() */
#define MPU6500_DMA_IRQ  1                  /* the end also raises DMA2_Stream0_IRQn. The program
                                               defines the handler, which calls finish(). */

void mpu6500_dma_init(void);                /* once: the DMA clock */

/* Start a read: returns while the bytes are still moving. */
void mpu6500_dma_start(int irq);

/* True when the transfer has ended, well or with an error. */
int mpu6500_dma_arrived(void);

/* Wait for that, and free SPI1. Returns 0 on an error or a timeout. */
int mpu6500_dma_finish(void);

/* The MPU6500_SAMPLE_LEN bytes: valid from a good finish() to the next start(). */
const uint8_t *mpu6500_dma_data(void);

#endif
