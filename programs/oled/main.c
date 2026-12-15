#include "clock.h"
#include "cli.h"
#include "cycles.h"
#include "draw.h"
#include "fmt.h"
#include "i2c.h"
#include "ssd1306.h"
#include "uart.h"

/*
 * The 0.96 inch 128x64 OLED (SSD1306) over I2C1. This program grows into the
 * game, so the code is split by job from the start:
 *
 *   draw.c                 our copy of the screen: pixels and shapes, then show
 *   lib/core/i2c.c         the bus: start, address, bytes, stop
 *   lib/devices/ssd1306.c  the chip: its commands, sending a frame
 *   programs/oled/         the program: drawing, input and later the game,
 *                          each in its own file; main.c only the commands
 *
 * Each layer only calls the one below it, so the game never touches I2C
 * registers and the bus code never knows what a pixel is.
 *
 *   OLED module   Nucleo
 *   GND           GND
 *   VCC           3V3
 *   SCL           PB8   D15
 *   SDA           PB9   D14
 *
 *   scan              try every address; the SSD1306 should answer at 0x3C
 *   speed <100|400>   I2C clock in kHz
 *   init              the start-up commands; the screen turns on (showing whatever
 *                     its memory held at power-up: often random dots)
 *   invert <0|1>      swap lit and dark, without touching memory
 *   clear             all pixels off
 *   pixel <x> <y>     light one pixel (0,0 is top left)
 *   box <x> <y> <size>   a filled square
 *   border            an outline round the whole screen: are all four edges there?
 *   time              time drawing a test picture, and sending it (400 kHz only)
 *
 * Every drawing command shows the frame straight away. The game will not:
 * it draws a whole picture, then shows it once.
 */

#define ADDR_FIRST      0x08u           /* 0x00-0x07 and 0x78-0x7F are reserved in I2C */
#define ADDR_LAST       0x77u
#define SSD1306_ADDR_HIGH  0x3Du        /* SA0 high: 0111101, datasheet 8.1.5 */
#define KHZ             1000u
#define HZ_PER_MHZ      1000000u
#define US_PER_MS       1000u

/* Bytes on the wire for one draw_show(): the window commands (address,
   control byte, 6 commands), then the frame (address, control byte, 1024).
   Each byte takes 9 clocks: 8 bits and the ACK. */
#define SHOW_BYTES      (8u + 2u + SSD1306_FRAME_BYTES)
#define CLOCKS_PER_BYTE 9u

static void print_result(i2c_result_t r)
{
    uart_puts(i2c_result_name(r));
    uart_puts("\r\n");
}

static void print_speed(void)
{
    cli_print_num("I2C clock Hz ", i2c_scl_hz());
    uart_puts("\r\n");
}

static void cmd_scan(char *args[])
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
        if (r == I2C_OK && (addr == SSD1306_ADDR || addr == SSD1306_ADDR_HIGH)) {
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

static void cmd_speed(char *args[])
{
    uint32_t khz;

    if (!parse_u32(args[0], &khz) || (khz != 100u && khz != 400u)) {
        uart_puts("speed 100 or speed 400\r\n");
        return;
    }
    i2c_init(khz * KHZ);
    print_speed();
}

static void cmd_init(char *args[])
{
    (void)args;
    print_result(ssd1306_init());
}

static void cmd_invert(char *args[])
{
    uint32_t on;

    if (!parse_u32(args[0], &on) || on > 1u) {
        uart_puts("invert 0 or invert 1\r\n");
        return;
    }
    print_result(ssd1306_invert((int)on));
}

static void show(void)
{
    i2c_result_t r = draw_show();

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

static void cmd_clear(char *args[])
{
    (void)args;
    draw_clear();
    show();
}

static void cmd_pixel(char *args[])
{
    int x;
    int y;

    if (!arg_int(args[0], &x) || !arg_int(args[1], &y)) {
        uart_puts("pixel <x 0-127> <y 0-63>\r\n");
        return;
    }
    draw_pixel(x, y, 1);
    show();
}

/* A square: the command line takes at most 3 numbers. draw_rect itself
   takes any width and height. */
static void cmd_box(char *args[])
{
    int v[3];

    for (int i = 0; i < 3; i++) {
        if (!arg_int(args[i], &v[i])) {
            uart_puts("box <x> <y> <size>\r\n");
            return;
        }
    }
    draw_rect(v[0], v[1], v[2], v[2], 1);
    show();
}

static void cmd_border(char *args[])
{
    (void)args;
    draw_frame(0, 0, DRAW_WIDTH, DRAW_HEIGHT);
    show();
}

static void print_us(const char *label, uint32_t cycles)
{
    cli_print_num(label, cycles / (clock_sysclk_hz() / HZ_PER_MHZ));
    uart_puts(" us\r\n");
}

static void cmd_time(char *args[])
{
    (void)args;

    /* SysTick counts 24 bits, 93 ms at 180 MHz; a 100 kHz show takes about that. */
    if (i2c_scl_hz() < I2C_FAST_HZ / 2u) {
        uart_puts("speed 400 first: a 100 kHz show is too long for the counter\r\n");
        return;
    }
    cycles_start();

    uint32_t t0 = cycles_now();
    draw_clear();
    draw_frame(0, 0, DRAW_WIDTH, DRAW_HEIGHT);
    draw_rect(16, 16, 32, 32, 1);
    uint32_t drawing = cycles_since(t0);

    t0 = cycles_now();
    i2c_result_t r = draw_show();
    uint32_t sending = cycles_since(t0);

    if (r != I2C_OK) {
        print_result(r);
        return;
    }
    print_us("draw  ", drawing);
    print_us("show  ", sending);
    cli_print_num("wire  ", SHOW_BYTES * CLOCKS_PER_BYTE * US_PER_MS / (i2c_scl_hz() / KHZ));
    uart_puts(" us  (bytes x 9 clocks, no gaps)\r\n");
}

static const cli_cmd_t g_cmds[] = {
    { "scan",  0u, "scan",            cmd_scan },
    { "speed", 1u, "speed <100|400>", cmd_speed },
    { "init",  0u, "init",            cmd_init },
    { "invert", 1u, "invert <0|1>",   cmd_invert },
    { "clear", 0u, "clear",           cmd_clear },
    { "pixel", 2u, "pixel <x> <y>",   cmd_pixel },
    { "box",   3u, "box <x> <y> <size>", cmd_box },
    { "border", 0u, "border",         cmd_border },
    { "time",  0u, "time",            cmd_time },
};

int main(void)
{
    clock_init();
    uart_init();
    i2c_init(I2C_FAST_HZ);
    draw_clear();                       /* the frame starts blank; the screen is set up by `init` */

    uart_puts("\r\noled: SSD1306 over I2C1 (PB8 SCL, PB9 SDA)\r\n");
    print_speed();
    cli_run(g_cmds, sizeof g_cmds / sizeof g_cmds[0]);
}
