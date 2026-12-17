#include "cli.h"
#include "commands.h"
#include "draw.h"
#include "fmt.h"
#include "i2c.h"
#include "ssd1306.h"
#include "uart.h"

/* Bring-up and drawing: talk to the bus and the chip, put pixels on screen.
   Every drawing command shows the frame straight away; the game does not,
   it draws a whole picture and shows it once. */

#define ADDR_FIRST      0x08u           /* 0x00-0x07 and 0x78-0x7F are reserved in I2C */
#define ADDR_LAST       0x77u
#define KHZ             1000u

void print_result(i2c_result_t r)
{
    uart_puts(i2c_result_name(r));
    uart_puts("\r\n");
}

void print_speed(void)
{
    cli_print_num("I2C clock Hz ", i2c_scl_hz());
    uart_puts("\r\n");
}

void cmd_scan(char *args[])
{
    uint32_t found = 0u;
    (void)args;

    for (uint8_t addr = ADDR_FIRST; addr <= ADDR_LAST; addr++) {
        i2c_result_t r = i2c_probe(addr);

        if (r == I2C_NACK) {
            continue;
        }
        print_hex8(uart_putc, addr);
        uart_puts("  ");
        uart_puts(i2c_result_name(r));
        if (r == I2C_OK && (addr == SSD1306_ADDR || addr == SSD1306_ADDR_ALT)) {
            uart_puts("  (SSD1306 address)");
        }
        uart_puts("\r\n");
        if (r != I2C_OK) {
            return;                     /* a timeout or a busy bus will not fix itself mid-scan */
        }
        found++;
    }
    cli_print_num("devices ", found);
    uart_puts("\r\n");
}

void cmd_speed(char *args[])
{
    uint32_t khz;

    if (!parse_u32(args[0], &khz) || (khz != 100u && khz != 400u)) {
        uart_puts("speed 100 or speed 400\r\n");
        return;
    }
    i2c_init(khz * KHZ);
    print_speed();
}

void cmd_init(char *args[])
{
    (void)args;
    print_result(ssd1306_init());
}

void cmd_invert(char *args[])
{
    uint32_t on;

    if (!parse_u32(args[0], &on) || on > 1u) {
        uart_puts("invert 0 or invert 1\r\n");
        return;
    }
    print_result(ssd1306_invert((int)on));
}

/* Start the send, then wait for it, so an error can be printed. */
void show_and_wait(void)
{
    i2c_result_t r = draw_show_async();

    if (r == I2C_OK) {
        r = draw_wait();
    }
    if (r != I2C_OK) {
        print_result(r);
    }
}

/* Reads a signed coordinate; parse_u32 has no minus sign, so on screen only. */
static int arg_int(const char *s, int *out)
{
    uint32_t v;

    if (!parse_u32(s, &v) || v > (uint32_t)DRAW_WIDTH) {
        return 0;
    }
    *out = (int)v;
    return 1;
}

void cmd_clear(char *args[])
{
    (void)args;
    draw_clear();
    show_and_wait();
}

void cmd_pixel(char *args[])
{
    int x;
    int y;

    if (!arg_int(args[0], &x) || !arg_int(args[1], &y)) {
        uart_puts("pixel <x 0-127> <y 0-63>\r\n");
        return;
    }
    draw_pixel(x, y, 1);
    show_and_wait();
}

/* A square: the command line takes at most 3 numbers. draw_rect itself
   takes any width and height. */
void cmd_box(char *args[])
{
    int v[3];

    for (int i = 0; i < 3; i++) {
        if (!arg_int(args[i], &v[i])) {
            uart_puts("box <x> <y> <size>\r\n");
            return;
        }
    }
    draw_rect(v[0], v[1], v[2], v[2], 1);
    show_and_wait();
}

void cmd_border(char *args[])
{
    (void)args;
    draw_frame(0, 0, DRAW_WIDTH, DRAW_HEIGHT);
    show_and_wait();
}

void cmd_show(char *args[])
{
    (void)args;
    show_and_wait();
}
