#include "baton.h"
#include "stuck.h"

/* Written by Talk, taken and cleared by the task. One word each, so neither
   can see half a value. */
static volatile uint32_t g_asked_ms[STUCK_TASKS];

void stuck_ask(stuck_task_t task, uint32_t ms)
{
    g_asked_ms[task] = ms;
}

/* Baton's tick keeps counting while a task spins: SysTick interrupts it. */
void stuck_spin(uint32_t ms)
{
    uint32_t start = baton_ticks();

    while (baton_ticks() - start < ms) {
    }
}

void stuck_here(stuck_task_t task)
{
    uint32_t ms = g_asked_ms[task];

    if (ms != 0u) {
        g_asked_ms[task] = 0u;
        stuck_spin(ms);
    }
}
