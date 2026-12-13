#include <stddef.h>
#include "baton.h"
#include "cli.h"
#include "detect.h"
#include "flood.h"
#include "fmt.h"
#include "imu_values.h"
#include "recorder.h"
#include "sampler.h"
#include "stuck.h"
#include "watchdog.h"
#include "talk.h"
#include "uart.h"

#define TALK_POLL_MS    10u                     /* how often it looks for typed characters */
#define STUCK_MAX_S      60u                     /* longest test: keeps a typo from being forever */
#define AROUND          2u                      /* readings shown on each side of a knock */

static baton_task_t *g_record;
static baton_task_t *g_detect;

void talk_init(baton_task_t *record, baton_task_t *detect)
{
    g_record = record;
    g_detect = detect;
}

/* ---------- commands ---------- */

/* Restarts the watchdog only if Record and Detect made progress since the
 * last call:
 *   Record   received at least one reading (one comes every 1 ms, even from an
 *            unplugged sensor)
 *   Detect   took at least one, or has none waiting (an unplugged sensor sends
 *            it nothing)
 * A miss only skips one restart: the board resets after about 1 s of misses.
 * Talk calls it every TALK_POLL_MS, and between dump lines. */
static void tend(void)
{
    static uint32_t last_received, last_taken;
    recorder_counts_t c;
    uint32_t taken, waiting;

    recorder_counts(&c);
    detect_progress(&taken, &waiting);

    int record_ok = c.received != last_received;
    int detect_ok = taken != last_taken || waiting == 0u;

    last_received = c.received;
    last_taken = taken;
    if (record_ok && detect_ok) {
        watchdog_kick();
    }
}

static void cmd_status(char *args[])
{
    recorder_counts_t c;
    sampler_counts_t s;
    reading_t r;
    imu_values_t values;
    (void)args;

    recorder_counts(&c);                    /* first, so that beats is not behind it */
    sampler_counts(&s);
    recorder_latest(&r);
    imu_decode(r.bytes, SAMPLER_RANGE, &values);

    cli_print_num("up ", baton_ticks() / BATON_TICK_HZ);
    uart_puts(" s (last reset: ");
    uart_puts(watchdog_last_reset());
    uart_puts(")");
    cli_print_num("   CPU load ", baton_cpu_load_permille());
    cli_print_num(" / 1000   stack free: record ", baton_stack_free(g_record));
    cli_print_num(", detect ", baton_stack_free(g_detect));
    cli_print_num(", talk ", baton_stack_free(NULL));
    cli_print_num(" words\r\nbeats ", s.beats);
    cli_print_num("   received ", c.received);
    cli_print_num("   missing ", c.missing);
    cli_print_num("   (skipped ", s.skipped);
    cli_print_num(", failed ", s.failed);
    cli_print_num(", lost ", s.lost);
    uart_puts(")\r\nsensor ");
    uart_puts(c.sensor_ok ? "OK" : "GONE");
    cli_print_num("   set up ", c.set_ups);
    cli_print_num("   dead ", c.dead);
    cli_print_num("   paused ", s.paused);
    cli_print_num("\r\nbiggest jump ", detect_take_biggest());
    cli_print_num(" mg since the last status   (dropped ", detect_dropped());
    cli_print_num(")\r\ntyped characters dropped ", uart_rx_dropped());
    cli_print_num("   (overruns ", uart_rx_overruns());
    uart_puts(")\r\n");
    imu_print_short(&values);
}

/* The recording is frozen, so these need no lock. */

static uint32_t count_saved(uint32_t first)
{
    uint32_t count = 0u;

    for (uint32_t i = 0u; i < RECORDER_LENGTH; i++) {
        if (recorder_reading(first + i) != NULL) {
            count++;
        }
    }
    return count;
}

static void print_around(uint32_t knock)
{
    for (uint32_t n = knock - AROUND; n <= knock + AROUND; n++) {
        const reading_t *r = recorder_reading(n);
        imu_values_t values;

        if (r != NULL) {
            imu_decode(r->bytes, SAMPLER_RANGE, &values);
            print_dec32(uart_putc, n);
            uart_puts(n == knock ? " * " : "   ");
            imu_print_short(&values);
        }
    }
}

static void cmd_knock(char *args[])
{
    uint32_t knock = recorder_knock_number();
    (void)args;

    if (knock == 0u) {
        uart_puts("no knock yet\r\n");
        return;
    }
    cli_print_num("knock at reading ", knock);
    if (!recorder_saved()) {
        uart_puts(", still saving\r\n");
        return;
    }

    uint32_t first = knock - RECORDER_BEFORE;

    cli_print_num(", saved ", first);
    cli_print_num(" to ", knock + RECORDER_AFTER - 1u);
    cli_print_num(": ", count_saved(first));
    cli_print_num(" of ", RECORDER_LENGTH);
    uart_puts(" readings\r\n");

    print_around(knock);
}

/* About 8 s of printing. Talk keeps the CPU busy all that time, waiting for room
   in the UART's buffer, so Record and Detect must interrupt it to keep up. */
static void cmd_dump(char *args[])
{
    uint32_t knock = recorder_knock_number();
    uint32_t printed = 0u;
    (void)args;

    if (knock == 0u || !recorder_saved()) {
        uart_puts("no saved knock to print\r\n");
        return;
    }

    uart_puts("reading,ax_mg,ay_mg,az_mg,gx_dps,gy_dps,gz_dps\r\n");
    for (uint32_t n = knock - RECORDER_BEFORE; n < knock + RECORDER_AFTER; n++) {
        const reading_t *r = recorder_reading(n);
        imu_values_t values;

        if (r != NULL) {
            imu_decode(r->bytes, SAMPLER_RANGE, &values);
            print_dec32(uart_putc, n);
            imu_print_csv(&values);
            uart_puts("\r\n");
            printed++;
            tend();                         /* the whole dump takes about 8 s */
        }
    }
    cli_print_num("end: ", printed);
    cli_print_num(" readings, knock at ", knock);
    uart_puts("\r\n");
}

static void cmd_flood(char *args[])
{
    uint32_t count;

    if (!parse_u32(args[0], &count) || count == 0u) {
        uart_puts("usage: flood <characters>\r\n");
        return;
    }
    if (!flood_start(count)) {
        uart_puts("a flood is already running\r\n");
    }
}

static void cmd_stuck(char *args[])
{
    uint32_t s;

    if (!parse_u32(args[1], &s) || s == 0u || s > STUCK_MAX_S) {
        uart_puts("usage: stuck record|detect|talk|timer <1-60 seconds>\r\n");
        return;
    }
    if (streq(args[0], "record")) {
        stuck_ask(STUCK_RECORD, s * 1000u);
    } else if (streq(args[0], "detect")) {
        stuck_ask(STUCK_DETECT, s * 1000u);
    } else if (streq(args[0], "talk")) {
        stuck_spin(s * 1000u);              /* Talk is the one running this */
        uart_puts("talk is back\r\n");
    } else if (streq(args[0], "timer")) {
        sampler_pause(1);
        for (uint32_t t = 0u; t < s * 1000u; t += TALK_POLL_MS) {
            tend();                         /* Talk keeps tending: only Record is missing */
            baton_delay(TALK_POLL_MS);
        }
        sampler_pause(0);
        uart_puts("timer is back\r\n");
    } else {
        uart_puts("usage: stuck record|detect|talk|timer <1-60 seconds>\r\n");
    }
}

static void cmd_arm(char *args[])
{
    (void)args;
    recorder_arm();
    uart_puts("waiting for a knock\r\n");
}

static const cli_cmd_t g_commands[] = {
    { "status", 0u, "status", cmd_status },
    { "knock",  0u, "knock",  cmd_knock },
    { "dump",   0u, "dump",   cmd_dump },
    { "flood",  1u, "flood <n>", cmd_flood },
    { "stuck",  2u, "stuck <task> <s>", cmd_stuck },
    { "arm",    0u, "arm",    cmd_arm },
};

/* ---------- the task ---------- */

/* Sleeps between looks instead of using cli_run(), which never lets a less
   important task run. The UART interrupt cannot wake it: it is more urgent than
   BATON_IRQ_PRIORITY, so it may not call Baton. */
void talk_task(void)
{
    cli_start(g_commands, sizeof g_commands / sizeof g_commands[0]);

    for (;;) {
        while (!uart_rx_empty()) {
            cli_feed((char)uart_rx_pop());
        }
        tend();
        baton_delay(TALK_POLL_MS);
    }
}
