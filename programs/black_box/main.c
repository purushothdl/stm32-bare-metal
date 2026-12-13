#include "baton.h"
#include "clock.h"
#include "detect.h"
#include "recorder.h"
#include "sampler.h"
#include "talk.h"
#include "uart.h"
#include "watchdog.h"

/*
 * A motion black box on Baton: it records the MPU-6500 all the time and keeps
 * the second before and after a knock. The sensor is wired as in programs/imu.
 *
 *   sampler.c      hardware: reads the sensor every 1 ms into Record's tray
 *   watchdog.c     resets the chip unless Talk sees every task making progress
 *
 * Tasks, most important first:
 *   recorder.c     saves each reading, and gives Detect a copy
 *   detect.c       looks for knocks
 *   talk.c         the command line
 */

#define RECORD_PRIORITY 3u
#define DETECT_PRIORITY 2u
#define TALK_PRIORITY   1u
#define STACK_WORDS     256u

static uint32_t record_stack[STACK_WORDS] __attribute__((aligned(32)));
static uint32_t detect_stack[STACK_WORDS] __attribute__((aligned(32)));
static uint32_t talk_stack[STACK_WORDS] __attribute__((aligned(32)));

int main(void)
{
    clock_init();
    uart_init();
    sampler_init();
    detect_init();

    baton_task_t *record = baton_task_create("record", recorder_task, RECORD_PRIORITY,
                                             record_stack, STACK_WORDS);
    baton_task_t *detect = baton_task_create("detect", detect_task, DETECT_PRIORITY,
                                             detect_stack, STACK_WORDS);
    talk_init(record, detect);
    baton_task_create("talk", talk_task, TALK_PRIORITY, talk_stack, STACK_WORDS);
    watchdog_start();                           /* last: the slow setup above is not counted */
    baton_start(clock_sysclk_hz());             /* does not return */
}
