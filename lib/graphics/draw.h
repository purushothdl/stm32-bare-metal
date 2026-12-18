#ifndef DRAW_H
#define DRAW_H

#include <stdint.h>
#include "i2c.h"

/*
 * Drawing into our own copy of the screen (the frame), then sending it.
 *
 * Drawing changes the frame in RAM. draw_show_async() waits for the previous
 * send, starts a new DMA transfer and returns.
 *
 * So a game draws everything for one picture, then shows it once.
 *
 * Two frames (step 4b): draw_* always writes the back frame, while DMA reads
 * the front one. draw_show_async() sends the back frame and swaps the two, so
 * drawing can start again at once without tearing what is still going out.
 * The new back frame starts as a copy of the picture just sent.
 *
 * Coordinates: x 0-127 left to right, y 0-63 top to bottom. They are signed
 * and anything off the screen is skipped, so a shape may hang over an edge.
 */
#define DRAW_WIDTH  128
#define DRAW_HEIGHT 64

void draw_clear(void);
void draw_pixel(int x, int y, int on);
int draw_get(int x, int y);                             /* 1 if lit; 0 off screen */
void draw_rect(int x, int y, int w, int h, int on);     /* filled */
void draw_frame(int x, int y, int w, int h);            /* 1-pixel outline */

/* A small picture (a sprite) from one byte per row, up to 8 wide. The
   leftmost pixel is the top bit of the byte as written: 0x10 in a 5-wide
   row is its first pixel, so the picture reads the right way round in the
   source. Only 1 bits are drawn; 0 bits leave what is under them. */
void draw_bitmap(int x, int y, const uint8_t *rows, int w, int h);

/* Text in the 5x7 font (font.h), top-left corner at x, y. Each returns the
   x where the next character would go, so pieces can be drawn one after
   another. The _width ones measure without drawing, for centring. */
int draw_text(int x, int y, const char *s);
int draw_number(int x, int y, uint32_t n);
int draw_text_width(const char *s);
int draw_number_width(uint32_t n);

/* Waits for a send still running, then starts this one. The result is
   only about the start; draw_wait() gives how the send ended. */
i2c_result_t draw_show_async(void);
int draw_busy(void);
i2c_result_t draw_wait(void);

/* The old way, for comparison: returns when the frame is out. */
i2c_result_t draw_show_polled(void);

#endif
