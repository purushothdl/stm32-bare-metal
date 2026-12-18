#ifndef FONT_H
#define FONT_H

#include <stdint.h>

/*
 * A 5x7 font: each character is 7 rows of 5 pixels, one byte per row, in
 * the same layout as draw_bitmap() takes (top bit of the 5 = leftmost).
 * Characters sit 6 pixels apart, leaving a 1-pixel gap.
 *
 * Only what the game needs: space, 0-9, A-Z and ':'. Lower case is drawn
 * as upper case. Anything else has no picture: font_glyph() returns 0 and
 * the text leaves a blank in its place.
 */
#define FONT_WIDTH      5
#define FONT_HEIGHT     7
#define FONT_ADVANCE    (FONT_WIDTH + 1)

const uint8_t *font_glyph(char c);

#endif
