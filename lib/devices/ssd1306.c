#include "i2c_dma.h"
#include "ssd1306.h"

/* Control byte after the address (datasheet 8.1.5.1): Co = 0 (only data
   bytes follow), then D/C#: 0 = commands, 1 = display data. */
#define CTRL_COMMANDS   0x00u
#define CTRL_DATA       0x40u

/* Command bytes, datasheet section 9 and 10.1. */
#define CMD_DISPLAY_OFF     0xAEu
#define CMD_DISPLAY_ON      0xAFu
#define CMD_CLOCK_DIV       0xD5u   /* + divide ratio and oscillator */
#define CMD_MULTIPLEX       0xA8u   /* + rows - 1 */
#define CMD_OFFSET          0xD3u   /* + vertical shift */
#define CMD_START_LINE      0x40u   /* | line 0-63 */
#define CMD_CHARGE_PUMP     0x8Du   /* + 0x14 on (app note 2.1) */
#define CMD_ADDR_MODE       0x20u   /* + 0 horizontal, 1 vertical, 2 page */
#define CMD_SEG_REMAP       0xA1u   /* column 127 drives SEG0 */
#define CMD_COM_SCAN_DEC    0xC8u   /* scan COM63 -> COM0 */
#define CMD_COM_PINS        0xDAu   /* + pin layout */
#define CMD_CONTRAST        0x81u   /* + 0-255 */
#define CMD_FOLLOW_RAM      0xA4u   /* show memory (A5 = all pixels on) */
#define CMD_NORMAL          0xA6u
#define CMD_INVERSE         0xA7u
#define CMD_COLUMN_RANGE    0x21u   /* + first, last column */
#define CMD_PAGE_RANGE      0x22u   /* + first, last page */

#define CLOCK_DIV_DEFAULT   0x80u   /* reset value: oscillator 1000b, divide by 1 */
#define CHARGE_PUMP_ON      0x14u
#define MODE_HORIZONTAL     0x00u
#define COM_PINS_ALTERNATE  0x12u   /* reset value; what a 128x64 panel uses. The app
                                       note's 02 is for its 104x16 example */
#define CONTRAST_MIDDLE     0x7Fu

/* The app note's start-up flow (Figure 2, p.64) with two changes:
   - horizontal addressing, so one stream of 1024 bytes fills the screen
     left to right, page by page, with no commands in between (10.1.3);
   - A1 and C8 flip both directions, which is what the common 0.96 inch
     modules need to show the picture right way up (pin header at the top).
     If ours comes out mirrored or upside down, these two are the ones to
     change (A0 and C0 are the reset values).
   Display off first, so nothing half set up is shown. */
static const uint8_t g_init[] = {
    CMD_DISPLAY_OFF,
    CMD_CLOCK_DIV, CLOCK_DIV_DEFAULT,
    CMD_MULTIPLEX, SSD1306_HEIGHT - 1u,
    CMD_OFFSET, 0x00u,
    CMD_START_LINE | 0x00u,
    CMD_CHARGE_PUMP, CHARGE_PUMP_ON,
    CMD_ADDR_MODE, MODE_HORIZONTAL,
    CMD_SEG_REMAP,
    CMD_COM_SCAN_DEC,
    CMD_COM_PINS, COM_PINS_ALTERNATE,
    CMD_CONTRAST, CONTRAST_MIDDLE,
    CMD_FOLLOW_RAM,
    CMD_NORMAL,
    CMD_DISPLAY_ON,
};

/* Covers the whole memory, and puts the write pointer back at column 0 of
   page 0, wherever the last transfer left it (10.1.4, 10.1.5). */
static const uint8_t g_whole_screen[] = {
    CMD_COLUMN_RANGE, 0x00u, SSD1306_WIDTH - 1u,
    CMD_PAGE_RANGE, 0x00u, SSD1306_PAGES - 1u,
};

static i2c_result_t commands(const uint8_t *cmds, uint32_t n)
{
    return i2c_write(SSD1306_ADDR, CTRL_COMMANDS, cmds, n);
}

i2c_result_t ssd1306_init(void)
{
    return commands(g_init, sizeof g_init);
}

i2c_result_t ssd1306_send(ssd1306_frame_t *frame)
{
    i2c_result_t r = commands(g_whole_screen, sizeof g_whole_screen);

    if (r != I2C_OK) {
        return r;
    }
    return i2c_write(SSD1306_ADDR, CTRL_DATA, frame->pixels, SSD1306_FRAME_BYTES);
}

i2c_result_t ssd1306_send_dma(ssd1306_frame_t *frame)
{
    i2c_result_t r = commands(g_whole_screen, sizeof g_whole_screen);

    if (r != I2C_OK) {
        return r;
    }
    frame->ctrl = CTRL_DATA;
    return i2c_dma_write(SSD1306_ADDR, &frame->ctrl, sizeof *frame);
}

i2c_result_t ssd1306_invert(int on)
{
    uint8_t cmd = on ? CMD_INVERSE : CMD_NORMAL;

    return commands(&cmd, 1u);
}
