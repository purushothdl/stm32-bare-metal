#include "stm32f4xx.h"
#include "clock.h"
#include "cli.h"
#include "cycles.h"
#include "delay.h"
#include "fmt.h"
#include "imu_dma.h"
#include "imu_values.h"
#include "mpu6500.h"
#include "mpu6500_dma.h"
#include "spi.h"
#include "uart.h"

/*
 * The MPU-6500 over SPI. The sensor is reset at start-up, so every run begins
 * from its default settings. WHO_AM_I (register 117, reset value 0x70, register
 * map p.44) proves wiring, SPI mode and framing. Was programs/imu_whoami.
 *
 *   IMU module   Nucleo
 *   VCC          3V3
 *   GND          GND
 *   SCL (SCLK)   PB3   D3
 *   SDA (SDI)    PB5   D4   MOSI
 *   AD0 (SDO)    PB4   D5   MISO
 *   NCS          PB6   D10  (same pin as the RC522: unplug the RC522 first)
 *   INT, FSYNC, EDA, ECL   not connected (FSYNC to GND if it floats, product spec p.19)
 *
 *   whoami         read register 117: 0x70 = MPU-6500
 *   sample         read all measurements in one burst; print bytes, counts, units
 *   watch          one line of units about 5 times a second; any key stops
 *   dma            one sample like `sample`, with DMA moving the bytes
 *   time           time one polled read and one DMA read
 *   stream <hz>    read at a fixed rate: TIM3 starts each read, the DMA
 *                  interrupt finishes it; any key stops
 *   stats <hz>     the same for 2 s without printing, then the counts and times
 *   reset          the SPI reset sequence (about 200 ms), then SPI-only mode
 *   read <reg>     read any register (0-0x7F)
 *   write <reg> <value>
 *   speed <6-7>    SPI rate: 6 = 703 kHz, 7 = 351 kHz. The limit is 1 MHz (p.16).
 *
 * Files: main.c         the commands
 *        imu_dma.c      reading by DMA as a stream
 *        lib/devices    mpu6500_dma.c (one DMA read), imu_values.c (bytes to numbers)
 *
 * Mode 0 is an assumption: the datasheet says data is latched on the rising
 * edge and changes on the falling edge (p.34) and gives no mode number.
 */

#define IMU_SPI_MODE    0u
#define REG_MAX         0x7Fu                   /* 7-bit address field */
#define BR_FASTEST      6u                      /* 90 MHz / 2^7 = 703 kHz, the first rate under 1 MHz */
#define POWER_UP_MS     100u                    /* register access is valid within 100 ms (p.12) */

#define WATCH_PAUSE_MS  200u                    /* between lines, so about 5 a second */
#define DRAIN_MS        5u                      /* lets the command's echo leave the UART first */
#define TIME_POLL_LIMIT 1000000u                /* bounds the counting loop in `time` */
#define STREAM_PRINTS   5u                      /* lines per second */
#define STATS_SECONDS   2u

static uint32_t g_br = SPI_BR_SLOWEST;

/* ---------- reading commands ---------- */

static void cmd_whoami(char *args[])
{
    (void)args;
    uint8_t v = mpu6500_read(MPU6500_REG_WHO_AM_I);

    uart_puts("WHO_AM_I = ");
    print_hex8(uart_putc, v);
    if (v == MPU6500_WHO_AM_I_VALUE) {
        uart_puts("  MPU-6500\r\n");
    } else if (v == 0x00u || v == 0xFFu) {
        uart_puts("  no answer: check wiring, 3.3 V and NCS\r\n");
    } else {
        uart_puts("  a different chip id (this module may not be an MPU-6500)\r\n");
    }
}

static void cmd_sample(char *args[])
{
    uint8_t buf[MPU6500_SAMPLE_LEN];
    imu_values_t values;
    (void)args;

    mpu6500_read_burst(MPU6500_REG_ACCEL_XOUT_H, buf, MPU6500_SAMPLE_LEN);
    imu_decode(buf, MPU6500_RANGE_NARROW, &values);

    print_bytes(uart_putc, buf, MPU6500_SAMPLE_LEN, MPU6500_SAMPLE_LEN);
    imu_print_long(&values);
}

static void cmd_watch(char *args[])
{
    uint8_t buf[MPU6500_SAMPLE_LEN];
    imu_values_t values;
    (void)args;

    uart_puts("any key stops\r\n");
    while (uart_rx_empty()) {
        mpu6500_read_burst(MPU6500_REG_ACCEL_XOUT_H, buf, MPU6500_SAMPLE_LEN);
        imu_decode(buf, MPU6500_RANGE_NARROW, &values);
        imu_print_short(&values);
        delay_ms(WATCH_PAUSE_MS);
    }
    (void)uart_rx_pop();                    /* the key that stopped it */
}

static void cmd_dma(char *args[])
{
    imu_values_t values;
    (void)args;

    mpu6500_dma_start(MPU6500_DMA_POLL);
    if (!mpu6500_dma_finish()) {
        uart_puts("DMA read failed (error flag or timeout)\r\n");
        return;
    }
    imu_decode(mpu6500_dma_data(), MPU6500_RANGE_NARROW, &values);

    print_bytes(uart_putc, mpu6500_dma_data(), MPU6500_SAMPLE_LEN, MPU6500_SAMPLE_LEN);
    imu_print_long(&values);
}

/* ---------- timing ---------- */

/* "  label 12.3 us" from a count of CPU cycles. */
static void print_time(const char *label, uint32_t cycles)
{
    uart_puts(label);
    imu_print_tenths((int32_t)(cycles * 10u / (clock_sysclk_hz() / 1000000u)));
    uart_puts(" us\r\n");
}

/* Times both ways of reading one sample. Nothing is printed until both are
   done: the UART's interrupts would add to the times. */
static void cmd_time(char *args[])
{
    uint8_t buf[MPU6500_SAMPLE_LEN];
    uint32_t passes = 0u;
    (void)args;

    delay_ms(DRAIN_MS);
    cycles_start();                         /* after delay_ms, which stops SysTick */

    /* polled: the CPU is inside the call from the first byte to the last */
    uint32_t t0 = cycles_now();
    mpu6500_read_burst(MPU6500_REG_ACCEL_XOUT_H, buf, MPU6500_SAMPLE_LEN);
    uint32_t polled = cycles_since(t0);

    /* DMA: busy in start, free while the bytes move, busy again in finish */
    t0 = cycles_now();
    mpu6500_dma_start(MPU6500_DMA_POLL);
    uint32_t started = cycles_since(t0);
    while (!mpu6500_dma_arrived() && passes < TIME_POLL_LIMIT) {
        passes++;                           /* stands for other work the CPU could do */
    }
    uint32_t arrived = cycles_since(t0);
    int ok = mpu6500_dma_finish();
    uint32_t total = cycles_since(t0);

    if (!ok) {
        uart_puts("DMA read failed (error flag or timeout)\r\n");
        return;
    }
    print_time("polled read, CPU busy throughout   ", polled);
    print_time("DMA read, total                    ", total);
    print_time("  start (CPU busy)                 ", started);
    print_time("  bytes moving (CPU free)          ", arrived - started);
    print_time("  finish (CPU busy)                ", total - arrived);
    cli_print_num("  loop passes while free           ", passes);
    uart_puts("\r\n");
}

/* ---------- the stream ---------- */

static void cmd_stream(char *args[])
{
    uint32_t hz;

    if (!parse_u32(args[0], &hz) || hz < IMU_STREAM_MIN_HZ || hz > IMU_STREAM_MAX_HZ) {
        uart_puts("usage: stream <20-5000>\r\n");
        return;
    }
    uint32_t every = hz / STREAM_PRINTS;    /* reads between printed lines */
    uint32_t printed = 0u;
    imu_sample_t s;
    imu_values_t values;

    uart_puts("any key stops\r\n");
    imu_stream_start(hz);

    while (uart_rx_empty()) {
        imu_stream_latest(&s);
        if (s.number - printed >= every) {
            printed = s.number;
            imu_decode(s.bytes, MPU6500_RANGE_NARROW, &values);
            cli_print_num("#", s.number);
            uart_puts("  ");
            imu_print_short(&values);
        } else {
            __WFI();                        /* the timer keeps waking this up */
        }
    }
    if (!imu_stream_stop()) {
        uart_puts("the last read never completed\r\n");
    }
    (void)uart_rx_pop();                    /* the key that stopped it */

    imu_stream_latest(&s);
    cli_print_num("stopped: reads ", s.number);
    cli_print_num("   skipped starts ", imu_stream_skipped());
    cli_print_num("   failed ", imu_stream_failed());
    uart_puts("\r\n");
}

/* "  name   min .. us   avg .. us   max .. us" */
static void print_span(const char *name, const imu_span_t *s)
{
    uint32_t per_us = clock_sysclk_hz() / 1000000u;

    uart_puts(name);
    if (s->count == 0u) {
        uart_puts("  nothing measured\r\n");
        return;
    }
    uart_puts("  min ");
    imu_print_tenths((int32_t)(s->min * 10u / per_us));
    uart_puts("   avg ");
    imu_print_tenths((int32_t)(s->sum / s->count * 10u / per_us));
    uart_puts("   max ");
    imu_print_tenths((int32_t)(s->max * 10u / per_us));
    uart_puts(" us\r\n");
}

static void cmd_stats(char *args[])
{
    uint32_t hz;

    if (!parse_u32(args[0], &hz) || hz < IMU_STREAM_MIN_HZ || hz > IMU_STREAM_MAX_HZ) {
        uart_puts("usage: stats <20-5000>\r\n");
        return;
    }
    cli_print_num("measuring for ", STATS_SECONDS);
    uart_puts(" s\r\n");
    delay_ms(DRAIN_MS);                     /* let that line leave the UART */

    imu_stream_start(hz);
    while (imu_stream_beats() < hz * STATS_SECONDS && uart_rx_empty()) {
        __WFI();                            /* the timer keeps waking this up */
    }
    if (!imu_stream_stop()) {
        uart_puts("the last read never completed\r\n");
    }
    if (!uart_rx_empty()) {
        (void)uart_rx_pop();                /* a key ended it early */
    }

    const imu_stream_stats_t *st = imu_stream_stats();
    imu_sample_t s;
    imu_stream_latest(&s);

    cli_print_num("timer beats ", st->beats);
    cli_print_num("   reads ", s.number);
    cli_print_num("   skipped starts ", imu_stream_skipped());
    cli_print_num("   failed ", imu_stream_failed());
    cli_print_num("\r\nexpected between beats ", 1000000u / hz);
    uart_puts(" us\r\n");
    print_span("between beats       ", &st->period);
    print_span("beat to sample ready", &st->ready);
}

/* ---------- registers and settings ---------- */

static void cmd_reset(char *args[])
{
    (void)args;
    mpu6500_reset();
    uart_puts("reset done, SPI-only mode set\r\n");
}

static void cmd_read(char *args[])
{
    uint32_t reg;

    if (!parse_u32(args[0], &reg) || reg > REG_MAX) {
        uart_puts("usage: read <0-0x7F>\r\n");
        return;
    }
    print_hex8(uart_putc, (uint8_t)reg);
    uart_puts(" = ");
    print_hex8(uart_putc, mpu6500_read((uint8_t)reg));
    uart_puts("\r\n");
}

static void cmd_write(char *args[])
{
    uint32_t reg;
    uint32_t value;

    if (!parse_u32(args[0], &reg) || reg > REG_MAX || !parse_u32(args[1], &value) || value > 0xFFu) {
        uart_puts("usage: write <0-0x7F> <0-0xFF>\r\n");
        return;
    }
    mpu6500_write((uint8_t)reg, (uint8_t)value);
    uart_puts("wrote ");
    print_hex8(uart_putc, (uint8_t)value);
    uart_puts(" to ");
    print_hex8(uart_putc, (uint8_t)reg);
    uart_puts(", reads back ");
    print_hex8(uart_putc, mpu6500_read((uint8_t)reg));
    uart_puts("\r\n");
}

static void cmd_speed(char *args[])
{
    uint32_t br;

    if (!parse_u32(args[0], &br) || br < BR_FASTEST || br > SPI_BR_SLOWEST) {
        uart_puts("usage: speed <6-7>\r\n");
        return;
    }
    g_br = br;
    spi_configure(g_br, IMU_SPI_MODE);
    uart_puts("SCK ");
    print_dec32(uart_putc, spi_sck_hz(g_br));
    uart_puts(" Hz\r\n");
}

static const cli_cmd_t g_commands[] = {
    { "whoami", 0u, "whoami",              cmd_whoami },
    { "sample", 0u, "sample",              cmd_sample },
    { "watch",  0u, "watch",               cmd_watch },
    { "dma",    0u, "dma",                 cmd_dma },
    { "time",   0u, "time",                cmd_time },
    { "stream", 1u, "stream <hz>",         cmd_stream },
    { "stats",  1u, "stats <hz>",          cmd_stats },
    { "reset",  0u, "reset",               cmd_reset },
    { "read",   1u, "read <reg>",          cmd_read },
    { "write",  2u, "write <reg> <value>", cmd_write },
    { "speed",  1u, "speed <6-7>",         cmd_speed },
};

int main(void)
{
    clock_init();
    uart_init();
    spi_init(g_br, IMU_SPI_MODE);
    mpu6500_dma_init();
    delay_ms(POWER_UP_MS);
    mpu6500_reset();
    uart_puts("\r\nMPU-6500 reset done\r\n");

    cli_start(g_commands, sizeof g_commands / sizeof g_commands[0]);

    for (;;) {
        __disable_irq();
        if (uart_rx_empty()) {
            __WFI();
            __enable_irq();
            continue;
        }
        __enable_irq();

        cli_feed((char)uart_rx_pop());
    }
}
