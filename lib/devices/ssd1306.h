#ifndef SSD1306_H
#define SSD1306_H

#include <stdint.h>
#include "i2c.h"

/*
 * SSD1306 128x64 OLED driver on I2C1 (lib/core/i2c.h; call i2c_init() first).
 *
 * The chip keeps its own copy of the picture (GDDRAM, datasheet 8.7): 8 pages
 * of 8 rows. One byte is one column of 8 pixels in a page, bit 0 at the top:
 *
 *     byte index = (y / 8) * 128 + x        bit = y % 8
 *
 * This driver knows the chip's commands and nothing about drawing: the
 * caller owns a frame and sends it whole, either polled or by DMA
 * (lib/core/i2c_dma.h; i2c_dma_init() first).
 */
#define SSD1306_ADDR         0x3Cu      /* SA0 low (0111100), datasheet 8.1.5; scan found it */
#define SSD1306_ADDR_ALT     0x3Du      /* SA0 high (0111101): the other address the chip can take */
#define SSD1306_WIDTH        128u
#define SSD1306_HEIGHT       64u
#define SSD1306_PAGES        (SSD1306_HEIGHT / 8u)
#define SSD1306_FRAME_BYTES  (SSD1306_WIDTH * SSD1306_PAGES)   /* 1024 */

/* A frame as it goes on the wire after the address: the control byte that
   says "display data follows", then the pixels. DMA sends it as one block,
   so the two must sit side by side; the send functions set ctrl. */
typedef struct {
    uint8_t ctrl;
    uint8_t pixels[SSD1306_FRAME_BYTES];
} ssd1306_frame_t;

_Static_assert(sizeof(ssd1306_frame_t) == 1u + SSD1306_FRAME_BYTES, "no gap after ctrl");

/* The start-up commands; the panel lights up at the end. */
i2c_result_t ssd1306_init(void);

/* All 1024 pixel bytes in one transaction, top-left to bottom-right, and
   returns when they are out (about 24 ms at 400 kHz). */
i2c_result_t ssd1306_send(ssd1306_frame_t *frame);

/* The same by DMA: returns after the window commands and the address (about
   0.3 ms). The frame must not change until !i2c_dma_busy(); i2c_dma_result()
   then says how it ended. */
i2c_result_t ssd1306_send_dma(ssd1306_frame_t *frame);

/* 1: every lit pixel dark and every dark one lit. Changes nothing in memory. */
i2c_result_t ssd1306_invert(int on);

#endif
