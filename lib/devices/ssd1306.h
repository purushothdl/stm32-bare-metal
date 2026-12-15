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
 * caller owns a frame of SSD1306_FRAME_BYTES and sends it whole.
 */
#define SSD1306_ADDR         0x3Cu      /* SA0 low (0111100), datasheet 8.1.5; scan found it */
#define SSD1306_WIDTH        128u
#define SSD1306_HEIGHT       64u
#define SSD1306_PAGES        (SSD1306_HEIGHT / 8u)
#define SSD1306_FRAME_BYTES  (SSD1306_WIDTH * SSD1306_PAGES)   /* 1024 */

/* The start-up commands; the panel lights up at the end. */
i2c_result_t ssd1306_init(void);

/* All 1024 bytes in one transaction, top-left to bottom-right. */
i2c_result_t ssd1306_send(const uint8_t *frame);

/* 1: every lit pixel dark and every dark one lit. Changes nothing in memory. */
i2c_result_t ssd1306_invert(int on);

#endif
