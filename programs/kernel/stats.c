#include <stddef.h>
#include "internal.h"
#include "port.h"

/*
 * CPU load, in windows of one second. At every swap the cycles since the last
 * one are charged to the task being swapped out; idle's are not counted.
 *
 * PendSV and the tick have the same priority, so they never cut into each
 * other here.
 */

static uint32_t cycles_per_tick;
static uint32_t last_stamp;             /* cycle counter at the last charge */
static uint32_t busy_cycles;            /* this window, all tasks but idle */
static uint32_t window_ticks;
static volatile uint32_t cpu_load_permille;
static volatile uint32_t switch_hook_cycles;

static void charge_running_task(uint32_t now)
{
    uint32_t spent = now - last_stamp;

    last_stamp = now;
    if (current_task->base_priority != 0u) {    /* 0 is the idle task */
        current_task->cycles += spent;
        busy_cycles += spent;
    }
}

/* port_start() sets the cycle counter to 0. */
void stats_start(uint32_t sysclk_hz)
{
    cycles_per_tick = sysclk_hz / BATON_TICK_HZ;
    last_stamp = 0u;
}

void stats_on_switch(uint32_t now, uint32_t hook_cycles)
{
    charge_running_task(now);
    switch_hook_cycles = hook_cycles;
}

/* Close the window. It is 1000 ticks long, so busy cycles / cycles per tick is
   the number of busy ticks, which is already a permille. */
void stats_tick(void)
{
    window_ticks++;
    if (window_ticks < BATON_TICK_HZ) {
        return;
    }
    charge_running_task(port_cycles());
    cpu_load_permille = busy_cycles / cycles_per_tick;
    for (unsigned i = 0u; i < task_count; i++) {
        task_table[i].last_cycles = task_table[i].cycles;
        task_table[i].cycles = 0u;
    }
    busy_cycles = 0u;
    window_ticks = 0u;
}

uint32_t baton_cpu_load_permille(void)
{
    return cpu_load_permille;
}

uint32_t baton_task_load_permille(const baton_task_t *task)
{
    const baton_task_t *t = (task != NULL) ? task : current_task;

    return cycles_per_tick == 0u ? 0u : t->last_cycles / cycles_per_tick;
}

uint32_t baton_switch_hook_cycles(void)
{
    return switch_hook_cycles;
}
