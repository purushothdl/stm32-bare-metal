#include "clock.h"
#include "cli.h"
#include "cycles.h"
#include "delay.h"
#include "draw.h"
#include "fmt.h"
#include "game.h"
#include "i2c.h"
#include "i2c_dma.h"
#include "input.h"
#include "ssd1306.h"
#include "tick.h"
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
 *   cursor            a 4x4 square steered by the stick, as fast as frames can
 *                     go out; holding the button draws a ring round it. Any key
 *                     stops and prints frames per second and button presses
 *   play <hz>         the same square in the game loop, on a TIM6 tick of <hz>
 *                     (10-60): it moves one pixel per tick. Any key stops and
 *                     prints ticks, frames, missed ticks and the frame times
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

/* Bytes on the wire for one draw_show_async(): the window commands (address,
   control byte, 6 commands), then the frame (address, control byte, 1024).
   Each byte takes 9 clocks: 8 bits and the ACK. */
#define SHOW_BYTES      (8u + 2u + SSD1306_FRAME_BYTES)
#define CLOCKS_PER_BYTE 9u
#define TEAR_MS_MAX     23u             /* a whole send is about 24 ms */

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

/* For the commands: start the send, then wait, so an error can be printed. */
static void show_and_wait(void)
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

static void cmd_clear(char *args[])
{
    (void)args;
    draw_clear();
    show_and_wait();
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
    show_and_wait();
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
    show_and_wait();
}

static void cmd_border(char *args[])
{
    (void)args;
    draw_frame(0, 0, DRAW_WIDTH, DRAW_HEIGHT);
    show_and_wait();
}

static void print_us(const char *label, uint32_t cycles)
{
    cli_print_num(label, cycles / (clock_sysclk_hz() / HZ_PER_MHZ));
    uart_puts(" us\r\n");
}

/* SysTick counts 24 bits, 93 ms at 180 MHz; a 100 kHz show takes about that. */
static int fast_enough(void)
{
    if (i2c_scl_hz() < I2C_FAST_HZ / 2u) {
        uart_puts("speed 400 first: at 100 kHz a show is too long for the counter\r\n");
        return 0;
    }
    return 1;
}

static void cmd_time(char *args[])
{
    (void)args;
    if (!fast_enough()) {
        return;
    }
    cycles_start();

    uint32_t t0 = cycles_now();
    draw_clear();
    draw_frame(0, 0, DRAW_WIDTH, DRAW_HEIGHT);
    draw_rect(16, 16, 32, 32, 1);
    uint32_t drawing = cycles_since(t0);

    t0 = cycles_now();
    i2c_result_t r = draw_show_polled();
    uint32_t polled = cycles_since(t0);
    if (r != I2C_OK) {
        print_result(r);
        return;
    }

    /* By DMA: the CPU is ours again when draw_show_async() returns; the bytes
       are still going until draw_busy() drops. */
    t0 = cycles_now();
    r = draw_show_async();
    uint32_t cpu = cycles_since(t0);
    if (r != I2C_OK) {
        print_result(r);
        return;
    }
    r = draw_wait();
    uint32_t total = cycles_since(t0);
    if (r != I2C_OK) {
        print_result(r);
        return;
    }

    print_us("draw         ", drawing);
    print_us("show polled  ", polled);
    print_us("show DMA cpu ", cpu);
    print_us("show DMA all ", total);
    cli_print_num("wire         ", SHOW_BYTES * CLOCKS_PER_BYTE * US_PER_MS / (i2c_scl_hz() / KHZ));
    uart_puts(" us  (bytes x 9 clocks, no gaps)\r\n");
}

static void cmd_tear(char *args[])
{
    uint32_t ms;

    if (!parse_u32(args[0], &ms) || ms > TEAR_MS_MAX) {
        uart_puts("tear <0-23>\r\n");
        return;
    }
    if (!fast_enough()) {
        return;
    }

    /* Start from a dark screen, so only what this send delivers is lit. */
    draw_clear();
    show_and_wait();

    draw_rect(0, 0, DRAW_WIDTH, DRAW_HEIGHT, 1);
    cycles_start();
    uint32_t t0 = cycles_now();
    if (draw_show_async() != I2C_OK) {
        uart_puts("send did not start\r\n");
        return;
    }
    while (cycles_since(t0) < ms * (clock_sysclk_hz() / US_PER_MS)) {
    }

    /* The "game" draws the next picture while DMA is still reading this one.
       draw_clear() now writes the back frame, not the one going out. */
    uint32_t left = i2c_dma_remaining();
    draw_clear();
    i2c_result_t r = draw_wait();

    /* left counts the ctrl byte too, so pixels sent = all + 1 - left. */
    uint32_t sent = SSD1306_FRAME_BYTES + 1u - left;
    cli_print_num("pixel bytes sent before the clear ", sent);
    uart_puts("\r\nthe whole screen should still be lit; `show` sends the cleared frame\r\n");
    if (r != I2C_OK) {
        print_result(r);
    }
}

static void cmd_show(char *args[])
{
    (void)args;
    show_and_wait();
}

#define STICK_PAUSE_MS  100u

static const char *dir_name(int8_t d, const char *minus, const char *plus)
{
    return d < 0 ? minus : (d > 0 ? plus : "-");
}

static void cmd_stick(char *args[])
{
    input_t in;
    (void)args;

    cli_print_num("centre x ", input_centre_x());
    cli_print_num("  y ", input_centre_y());
    cli_print_num("  dead zone ", INPUT_DEAD_ZONE);
    uart_puts("\r\nany key stops\r\n");

    while (uart_rx_empty()) {
        input_read(&in);
        /* \r: back to the start of the line, so it updates in place. */
        cli_print_num("\rx ", in.raw_x);
        cli_print_num("  y ", in.raw_y);
        uart_puts("  ->  ");
        uart_puts(dir_name(in.dx, "left ", "right"));
        uart_puts(" ");
        uart_puts(dir_name(in.dy, "up  ", "down"));
        uart_puts(in.fire ? "  FIRE" : "      ");
        uart_puts("      ");                /* covers a longer line before it */
        delay_ms(STICK_PAUSE_MS);
    }
    (void)uart_rx_pop();                    /* the key that stopped it */
    uart_puts("\r\n");
}

#define CURSOR_SIZE     4
#define RING_GAP        2               /* pixels between the square and its ring */

/* Keeps v within lo..hi. */
static int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

/* The first game loop: read, move, draw, show, again. Nothing paces it on
   purpose: draw_show_async() waits for the previous frame to finish going
   out, so the wire (23.6 ms a frame) sets the speed. Step 6 replaces that
   with a fixed tick. */
static void cmd_cursor(char *args[])
{
    input_t in;
    int x = (DRAW_WIDTH - CURSOR_SIZE) / 2;
    int y = (DRAW_HEIGHT - CURSOR_SIZE) / 2;
    uint32_t frames = 0u;
    uint32_t presses = 0u;
    uint32_t total_us = 0u;
    uint32_t us_per_cycle_div = clock_sysclk_hz() / HZ_PER_MHZ;
    (void)args;

    uart_puts("any key stops\r\n");
    cycles_start();                         /* stick's delay_ms() may have stopped SysTick */
    uint32_t last = cycles_now();

    while (uart_rx_empty()) {
        input_read(&in);
        x = clamp(x + in.dx, 0, DRAW_WIDTH - CURSOR_SIZE);
        y = clamp(y + in.dy, 0, DRAW_HEIGHT - CURSOR_SIZE);

        draw_clear();
        draw_rect(x, y, CURSOR_SIZE, CURSOR_SIZE, 1);
        if (in.fire) {
            draw_frame(x - RING_GAP - 1, y - RING_GAP - 1,
                       CURSOR_SIZE + 2 * (RING_GAP + 1), CURSOR_SIZE + 2 * (RING_GAP + 1));
        }
        if (in.fire_pressed) {
            presses++;
        }
        if (draw_show_async() != I2C_OK) {
            uart_puts("send did not start\r\n");
            break;
        }

        /* One frame's time, from this show to the last. Each is far under
           SysTick's 93 ms, so adding them up never meets the wrap. */
        uint32_t now = cycles_now();
        total_us += cycles_since(last) / us_per_cycle_div;
        last = now;
        frames++;
    }
    if (!uart_rx_empty()) {
        (void)uart_rx_pop();                /* the key that stopped it */
    }
    print_result(draw_wait());

    cli_print_num("presses ", presses);
    uart_puts("\r\n");
    cli_print_num("frames ", frames);
    cli_print_num("  in ms ", total_us / US_PER_MS);
    if (total_us >= US_PER_MS) {
        /* frames x 1000 / ms, not frames x 1e6 / us: the first fits 32 bits up to
           4 million frames (over a day at 42 a second); a 64-bit divide needs a library we do
           not link (-nostdlib). */
        cli_print_num("  -> frames per second ", frames * US_PER_MS / (total_us / US_PER_MS));
    }
    uart_puts("\r\n");
}

#define PLAY_HZ_MIN     10u
#define PLAY_HZ_MAX     60u

static int key_pressed(void)
{
    if (uart_rx_empty()) {
        return 0;
    }
    (void)uart_rx_pop();
    return 1;
}

static void cmd_play(char *args[])
{
    uint32_t hz;
    game_stats_t st;

    if (!parse_u32(args[0], &hz) || hz < PLAY_HZ_MIN || hz > PLAY_HZ_MAX) {
        uart_puts("play <10-60>\r\n");
        return;
    }
    uart_puts("any key stops\r\n");
    game_run(hz, key_pressed, &st);

    cli_print_num("tick us ", tick_period_us());
    cli_print_num("  ticks ", st.ticks);
    cli_print_num("  frames ", st.frames);
    cli_print_num("  missed ", st.missed);
    uart_puts("\r\n");
    if (st.frames > 0u) {
        cli_print_num("frame us: average ", st.work_total_us / st.frames);
        cli_print_num("  longest ", st.work_max_us);
        uart_puts("\r\n");
    }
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
    { "tear",  1u, "tear <ms>",       cmd_tear },
    { "show",  0u, "show",            cmd_show },
    { "stick", 0u, "stick",           cmd_stick },
    { "cursor", 0u, "cursor",         cmd_cursor },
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
