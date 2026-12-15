#ifndef DRAW_H
#define DRAW_H

#include <stdint.h>
#include "i2c.h"

/*
 * Drawing into our own copy of the screen (the frame), then sending it.
 *
 *   draw_*()      change the frame in RAM only: fast, nothing on the wire
 *   draw_show()   sends the whole frame to the display (about 24 ms at 400 kHz)
 *
 * So a game draws everything for one picture, then shows it once.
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

i2c_result_t draw_show(void);

#endif
