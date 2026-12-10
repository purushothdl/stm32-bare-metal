#include <stddef.h>
#include "clock.h"
#include "cli.h"
#include "detect.h"
#include "imu_values.h"
#include "recorder.h"
#include "uart.h"
#include "baton.h"

/*
 * A motion black box on Baton: it records the MPU-6500 all the time and will
 * keep the second before and after a knock. The sensor is wired as in
 * programs/imu.
 *
 *   status         uptime, readings received and missed, the biggest jump since
 *                  the last status, the latest reading
 *
 * Tasks, most important first:
 *   record         takes each reading (recorder.c)
 *   detect         looks for knocks (detect.c)
 *   talk           the command line
 */

#define RECORD_PRIORITY 3u
#define DETECT_PRIORITY 2u
#define TALK_PRIORITY   1u
#define STACK_WORDS     256u
#define TALK_POLL_MS    10u                     /* how often it looks for typed characters */

static baton_task_t *g_record;
static baton_task_t *g_detect;

/* ---------- commands ---------- */

static void cmd_status(char *args[])
{
    recorder_counts_t c;
    reading_t r;
    imu_values_t values;
    (void)args;

    recorder_counts(&c);
    recorder_latest(&r);
    imu_decode(r.bytes, &values);

    cli_print_num("up ", baton_ticks() / BATON_TICK_HZ);
    cli_print_num(" s   CPU load ", baton_cpu_load_permille());
    cli_print_num(" / 1000   stack free: record ", baton_stack_free(g_record));
    cli_print_num(", detect ", baton_stack_free(g_detect));
    cli_print_num(", talk ", baton_stack_free(NULL));
    cli_print_num(" words\r\nbeats ", c.beats);
    cli_print_num("   received ", c.received);
    cli_print_num("   missing ", c.missing);
    cli_print_num("   dead ", c.dead);
    cli_print_num("   (skipped ", c.skipped);
    cli_print_num(", failed ", c.failed);
    cli_print_num(", lost ", c.lost);
    cli_print_num(")\r\nbiggest jump ", detect_take_biggest());
    cli_print_num(" mg since the last status   (dropped ", detect_dropped());
    uart_puts(")\r\n");
    imu_print_short(&values);
}

static const cli_cmd_t g_commands[] = {
    { "status", 0u, "status", cmd_status },
};

/* ---------- tasks ---------- */

/* Sleeps between looks instead of using cli_run(), which never lets a less
   important task run. The UART interrupt cannot wake it: it is more urgent than
   BATON_IRQ_PRIORITY, so it may not call Baton. */
static void talk(void)
{
    cli_start(g_commands, sizeof g_commands / sizeof g_commands[0]);

    for (;;) {
        while (!uart_rx_empty()) {
            cli_feed((char)uart_rx_pop());
        }
        baton_delay(TALK_POLL_MS);
    }
}

static uint32_t record_stack[STACK_WORDS] __attribute__((aligned(32)));
static uint32_t detect_stack[STACK_WORDS] __attribute__((aligned(32)));
static uint32_t talk_stack[STACK_WORDS] __attribute__((aligned(32)));

int main(void)
{
    clock_init();
    uart_init();
    if (!recorder_init()) {
        uart_puts("\r\nthe sensor does not answer: check the wiring\r\n");
    }

    detect_init();

    g_record = baton_task_create("record", recorder_task, RECORD_PRIORITY,
                                 record_stack, STACK_WORDS);
    g_detect = baton_task_create("detect", detect_task, DETECT_PRIORITY,
                                 detect_stack, STACK_WORDS);
    baton_task_create("talk", talk, TALK_PRIORITY, talk_stack, STACK_WORDS);
    baton_start(clock_sysclk_hz());             /* does not return */
}
