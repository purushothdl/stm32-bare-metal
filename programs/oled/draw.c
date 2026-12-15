#include "draw.h"
#include "ssd1306.h"

/* Laid out the way the SSD1306 memory is (ssd1306.h): 8 pages of 128 bytes,
   each byte a column of 8 pixels, bit 0 at the top. So it goes out as is. */
static uint8_t g_frame[SSD1306_FRAME_BYTES];

#define ROWS_PER_PAGE   8

static int on_screen(int x, int y)
{
    return x >= 0 && x < DRAW_WIDTH && y >= 0 && y < DRAW_HEIGHT;
}

void draw_clear(void)
{
    for (uint32_t i = 0u; i < SSD1306_FRAME_BYTES; i++) {
        g_frame[i] = 0u;
    }
}

void draw_pixel(int x, int y, int on)
{
    if (!on_screen(x, y)) {
        return;
    }
    uint32_t i = (uint32_t)(y / ROWS_PER_PAGE) * DRAW_WIDTH + (uint32_t)x;
    uint8_t bit = (uint8_t)(1u << (y % ROWS_PER_PAGE));

    if (on) {
        g_frame[i] |= bit;
    } else {
        g_frame[i] &= (uint8_t)~bit;
    }
}

int draw_get(int x, int y)
{
    if (!on_screen(x, y)) {
        return 0;
    }
    uint32_t i = (uint32_t)(y / ROWS_PER_PAGE) * DRAW_WIDTH + (uint32_t)x;
    return (g_frame[i] >> (y % ROWS_PER_PAGE)) & 1u;
}

void draw_rect(int x, int y, int w, int h, int on)
{
    for (int row = y; row < y + h; row++) {
        for (int col = x; col < x + w; col++) {
            draw_pixel(col, row, on);
        }
    }
}

void draw_frame(int x, int y, int w, int h)
{
    draw_rect(x, y, w, 1, 1);               /* top */
    draw_rect(x, y + h - 1, w, 1, 1);       /* bottom */
    draw_rect(x, y, 1, h, 1);               /* left */
    draw_rect(x + w - 1, y, 1, h, 1);       /* right */
}

i2c_result_t draw_show(void)
{
    return ssd1306_send(g_frame);
}
