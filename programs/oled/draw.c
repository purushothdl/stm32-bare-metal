#include "draw.h"
#include "font.h"
#include "i2c_dma.h"
#include "ssd1306.h"

/* Laid out the way the SSD1306 memory is (ssd1306.h): 8 pages of 128 bytes,
   each byte a column of 8 pixels, bit 0 at the top. So it goes out as is.

   Two of them. At any moment one is "back", the one we draw into, and the
   other is "front", the one DMA may be reading. Every draw_* call works on
   g_back only, so it can never touch bytes that are still going out. */
static ssd1306_frame_t g_frames[2];
static ssd1306_frame_t *g_back = &g_frames[0];
static ssd1306_frame_t *g_front = &g_frames[1];

#define ROWS_PER_PAGE   8

static int on_screen(int x, int y)
{
    return x >= 0 && x < DRAW_WIDTH && y >= 0 && y < DRAW_HEIGHT;
}

void draw_clear(void)
{
    for (uint32_t i = 0u; i < SSD1306_FRAME_BYTES; i++) {
        g_back->pixels[i] = 0u;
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
        g_back->pixels[i] |= bit;
    } else {
        g_back->pixels[i] &= (uint8_t)~bit;
    }
}

int draw_get(int x, int y)
{
    if (!on_screen(x, y)) {
        return 0;
    }
    uint32_t i = (uint32_t)(y / ROWS_PER_PAGE) * DRAW_WIDTH + (uint32_t)x;
    return (g_back->pixels[i] >> (y % ROWS_PER_PAGE)) & 1u;
}

/* Whole bytes, not single pixels: one byte is 8 rows of a column, so each
   page the rectangle touches needs one write per column. The mask picks the
   rows of that page that are inside: all 8 in the middle, fewer at the top
   and bottom edges. Clipped once here, so the loops need no checks. */
void draw_rect(int x, int y, int w, int h, int on)
{
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > DRAW_WIDTH ? DRAW_WIDTH : x + w;       /* one past the end */
    int y1 = y + h > DRAW_HEIGHT ? DRAW_HEIGHT : y + h;

    if (x0 >= x1 || y0 >= y1) {
        return;
    }
    for (int page = y0 / ROWS_PER_PAGE; page <= (y1 - 1) / ROWS_PER_PAGE; page++) {
        int top = page * ROWS_PER_PAGE;
        int first = y0 > top ? y0 - top : 0;                /* rows first..last of this page */
        int last = y1 < top + ROWS_PER_PAGE ? y1 - top - 1 : ROWS_PER_PAGE - 1;
        uint8_t mask = (uint8_t)((0xFFu << first) & (0xFFu >> (ROWS_PER_PAGE - 1 - last)));
        uint8_t *p = &g_back->pixels[page * DRAW_WIDTH];

        for (int col = x0; col < x1; col++) {
            if (on) {
                p[col] |= mask;
            } else {
                p[col] &= (uint8_t)~mask;
            }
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

void draw_bitmap(int x, int y, const uint8_t *rows, int w, int h)
{
    for (int r = 0; r < h; r++) {
        for (int c = 0; c < w; c++) {
            if ((rows[r] >> (w - 1 - c)) & 1u) {
                draw_pixel(x + c, y + r, 1);
            }
        }
    }
}

int draw_text(int x, int y, const char *s)
{
    for (; *s != '\0'; s++) {
        const uint8_t *g = font_glyph(*s);
        if (g != 0) {
            draw_bitmap(x, y, g, FONT_WIDTH, FONT_HEIGHT);
        }
        x += FONT_ADVANCE;
    }
    return x;
}

/* The digits come out last first (n % 10), so they are collected, then
   drawn in reverse. 10 is enough for any 32-bit number. */
#define DIGITS_MAX      10

int draw_number(int x, int y, uint32_t n)
{
    char buf[DIGITS_MAX + 1];
    int i = DIGITS_MAX;

    buf[i] = '\0';
    do {
        buf[--i] = (char)('0' + n % 10u);
        n /= 10u;
    } while (n != 0u);
    return draw_text(x, y, &buf[i]);
}

/* The last character has no gap after it, so n characters are n x 6 - 1. */
int draw_text_width(const char *s)
{
    int n = 0;
    while (s[n] != '\0') {
        n++;
    }
    return n > 0 ? n * FONT_ADVANCE - 1 : 0;
}

int draw_number_width(uint32_t n)
{
    int digits = 1;
    while (n >= 10u) {
        n /= 10u;
        digits++;
    }
    return digits * FONT_ADVANCE - 1;
}

i2c_result_t draw_show_async(void)
{
    /* 1. The front frame may still be going out. Wait for it: after the
          swap it becomes the one we draw into. */
    (void)draw_wait();                  /* its result was the last send's */

    /* 2. Send what we drew. */
    i2c_result_t r = ssd1306_send_dma(g_back);
    if (r != I2C_OK) {
        return r;                       /* nothing in flight: keep drawing where we were */
    }

    /* 3. Swap: the frame on its way out is front now, and DMA owns it. */
    ssd1306_frame_t *sent = g_back;
    g_back = g_front;
    g_front = sent;

    /* 4. Start the new back frame as a copy of what is being shown, so the
          next draw_* adds to the picture instead of to one two sends old.
          Reading the front frame is safe: DMA only reads it too. About 6 us. */
    for (uint32_t i = 0u; i < SSD1306_FRAME_BYTES; i++) {
        g_back->pixels[i] = g_front->pixels[i];
    }
    return I2C_OK;
}

int draw_busy(void)
{
    return i2c_dma_busy();
}

i2c_result_t draw_wait(void)
{
    while (i2c_dma_busy()) {
    }
    return i2c_dma_result();
}

i2c_result_t draw_show_polled(void)
{
    (void)draw_wait();                  /* the front frame is no longer needed after this */
    return ssd1306_send(g_back);
}
