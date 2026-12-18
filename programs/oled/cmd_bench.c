#include "clock.h"
#include "cli.h"
#include "commands.h"
#include "cycles.h"
#include "draw.h"
#include "fmt.h"
#include "i2c.h"
#include "i2c_dma.h"
#include "ssd1306.h"
#include "uart.h"

/* Measurements: how long drawing and sending take, and what tearing looks
   like. Both time with cycles.h. */

#define US_PER_MS       1000u

/* Bytes on the wire for one draw_show_async(): the window commands (address,
   control byte, 6 commands), then the frame (address, control byte, 1024).
   Each byte takes 9 clocks: 8 bits and the ACK. */
#define SHOW_BYTES      (8u + 2u + SSD1306_FRAME_BYTES)
#define CLOCKS_PER_BYTE 9u

/* Wire time in us is clocks x 1,000,000 / Hz. Both sides divided by 100 keeps
   it inside 32 bits (93 million) and close: /1000 dropped 0.7 kHz of 394.7,
   which printed 23,619 us for 23,577. */
#define WIRE_SCALE      10000u
#define WIRE_HZ_STEP    100u
#define TEAR_MS_MAX     23u             /* a whole send is about 24 ms */

static void print_us(const char *label, uint32_t cycles)
{
    cli_print_num(label, cycles_to_us(cycles));
    uart_puts(" us\r\n");
}

void cmd_time(char *args[])
{
    (void)args;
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
    cli_print_num("wire         ", SHOW_BYTES * CLOCKS_PER_BYTE * WIRE_SCALE / (i2c_scl_hz() / WIRE_HZ_STEP));
    uart_puts(" us  (bytes x 9 clocks, no gaps)\r\n");
}

void cmd_tear(char *args[])
{
    uint32_t ms;

    if (!parse_u32(args[0], &ms) || ms > TEAR_MS_MAX) {
        uart_puts("tear <0-23>\r\n");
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
