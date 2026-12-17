#include "clock.h"
#include "cli.h"
#include "commands.h"
#include "draw.h"
#include "i2c.h"
#include "i2c_dma.h"
#include "input.h"
#include "uart.h"

/*
 * The 0.96 inch 128x64 OLED (SSD1306) over I2C1. This program grows into the
 * game, so the code is split by job from the start:
 *
 *   draw.c                 our copy of the screen: pixels and shapes, then show
 *   input.c                the joystick as a direction (lib/core/adc.c reads it)
 *   game.c                 the game loop on a fixed tick (lib/core/tick.c, TIM6)
 *   lib/core/i2c.c         the bus: start, address, bytes, stop
 *   lib/core/i2c_dma.c     the same with DMA moving the bytes
 *   lib/devices/ssd1306.c  the chip: its commands, sending a frame
 *   cmd_*.c                the command handlers, by job (commands.h);
 *                          main.c only starts things up and lists them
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
 *   Joystick      Nucleo
 *   GND           GND
 *   +5V           3V3   (so its ends are 0 and VDDA)
 *   VRx           PA0   A0
 *   VRy           PA1   A1
 *   SW            PA8   D7    (the button: internal pull-up, pressed = low)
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
 *   time              time drawing a test picture, then sending it polled and by
 *                     DMA (400 kHz only)
 *   tear <ms>         light the whole frame and send it; <ms> into the send, clear
 *                     the frame. With one frame (step 4a) the part already sent
 *                     stayed lit; with two (4b) the clear lands in the other
 *                     frame, so the whole screen stays lit
 *   show              send the frame (after tear: the cleared one)
 *   stick             the joystick: raw X and Y, and the direction they give,
 *                     10 times a second on one line; any key stops
 *   play <hz>         a 4x4 square in the game loop, on a TIM6 tick of <hz>
 *                     (10-60): it moves one pixel per tick, and holding the
 *                     button draws a ring round it. Any key stops and prints
 *                     ticks, frames, missed ticks and the frame times
 */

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
    { "tear",  1u, "tear <ms>",       cmd_tear },
    { "show",  0u, "show",            cmd_show },
    { "stick", 0u, "stick",           cmd_stick },
    { "play",  1u, "play <hz>",       cmd_play },
};

int main(void)
{
    clock_init();
    uart_init();
    i2c_init(I2C_FAST_HZ);
    i2c_dma_init();
    input_init();                       /* reads the centre: leave the stick alone at reset */
    draw_clear();                       /* the frame starts blank; the screen is set up by `init` */

    uart_puts("\r\noled: SSD1306 over I2C1 (PB8 SCL, PB9 SDA)\r\n");
    print_speed();
    cli_run(g_cmds, sizeof g_cmds / sizeof g_cmds[0]);
}
