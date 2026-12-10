#include <stddef.h>
#include "internal.h"
#include "port.h"

/* Notifications: 32 bits in each task's own record that others set to wake it. */

void baton_notify(baton_task_t *task, uint32_t bits)
{
    if (task == NULL) {
        baton_panic("bad notify task");
    }
    if (bits == 0u) {
        return;
    }

    uint32_t m = port_enter_critical();

    task->notify_bits |= bits;
    if (task->notify_waiting != 0u) {   /* not if it waits for something else */
        sched_wake(task);
        sched_reschedule();
    }
    port_exit_critical(m);
}

static uint32_t take_bits(void)
{
    uint32_t bits = current_task->notify_bits;

    current_task->notify_bits = 0u;
    return bits;
}

uint32_t baton_notify_wait(uint32_t ms)
{
    sched_require_task();

    uint32_t m = port_enter_critical();

    if (current_task->notify_bits != 0u || ms == 0u) {
        uint32_t bits = take_bits();

        port_exit_critical(m);
        return bits;
    }
    current_task->notify_waiting = 1u;
    sched_wait_on(NULL, ms);
    port_exit_critical(m);

    (void)sched_wait_end();

    m = port_enter_critical();
    uint32_t bits = take_bits();        /* still 0 after a timeout */

    port_exit_critical(m);
    return bits;
}
