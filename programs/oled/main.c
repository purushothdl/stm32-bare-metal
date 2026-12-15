#include "clock.h"
#include "cli.h"
#include "fmt.h"
#include "i2c.h"
#include "ssd1306.h"
#include "uart.h"

/*
 * The 0.96 inch 128x64 OLED (SSD1306) over I2C1. This program grows into the
 * game, so the code is split by job from the start:
 *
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
 *   fill <byte>       the same byte in all 1024: 0xFF all on, 0 all off,
 *                     0x0F the top 4 rows of every page lit
 *   invert <0|1>      swap lit and dark, without touching memory
 */

#define ADDR_FIRST      0x08u           /* 0x00-0x07 and 0x78-0x7F are reserved in I2C */
#define ADDR_LAST       0x77u
#define SSD1306_ADDR_HIGH  0x3Du        /* SA0 high: 0111101, datasheet 8.1.5 */
#define KHZ             1000u
#define BYTE_MAX        0xFFu

/* The picture we send. Step 3 moves it into its own drawing file. */
static uint8_t g_frame[SSD1306_FRAME_BYTES];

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

static void cmd_fill(char *args[])
{
    uint32_t v;

    if (!parse_u32(args[0], &v) || v > BYTE_MAX) {
        uart_puts("fill <0-0xFF>\r\n");
        return;
    }
    for (uint32_t i = 0u; i < SSD1306_FRAME_BYTES; i++) {
        g_frame[i] = (uint8_t)v;
    }
    print_result(ssd1306_send(g_frame));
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

static const cli_cmd_t g_cmds[] = {
    { "scan",  0u, "scan",            cmd_scan },
    { "speed", 1u, "speed <100|400>", cmd_speed },
    { "init",  0u, "init",            cmd_init },
    { "fill",  1u, "fill <byte>",     cmd_fill },
    { "invert", 1u, "invert <0|1>",   cmd_invert },
};

int main(void)
{
    clock_init();
    uart_init();
    i2c_init(I2C_FAST_HZ);

    uart_puts("\r\noled: SSD1306 over I2C1 (PB8 SCL, PB9 SDA)\r\n");
    print_speed();
    cli_run(g_cmds, sizeof g_cmds / sizeof g_cmds[0]);
}
