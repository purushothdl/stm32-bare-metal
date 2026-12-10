#include "kernel.h"
#include "kernel_sem.h"
#include "kernel_private.h"
#include "port.h"

/*
 * The binary semaphore: a task waits for a signal that another task or an
 * interrupt handler gives, for as long as it is willing to.
 *
 * Contract: sem_t.count is 0 or 1. A WAITING task sits in the waiters list of
 * the semaphore it waits on, through its EVENT node, most important first,
 * equals in the order they began to wait; with a timeout it also sits in the
 * delayed list. How a task joins and leaves those lists, and why a wait ends
 * in exactly one of two ways (a give, or the tick), is in kernel.c
 * (sched_wait_on, sched_wake_first, kernel_tick). All of it happens inside the
 * critical section (BASEPRI), and a handler at KERNEL_IRQ_PRIORITY runs
 * before or after it, never in the middle.
 */

void sem_init(sem_t *s)
{
    s->count = 0u;
    list_init(&s->waiters);
}

sem_result_t sem_take(sem_t *s, uint32_t ms)
{
    sched_require_task();

    uint32_t m = port_enter_critical();

    if (s->count != 0u) {
        s->count = 0u;
        port_exit_critical(m);
        return SEM_OK;
    }
    if (ms == 0u) {
        port_exit_critical(m);
        return SEM_TIMEOUT;            /* nothing stored and not willing to wait */
    }

    sched_wait_on(&s->waiters, ms);
    port_exit_critical(m);

    return sched_wait_end() != 0u ? SEM_TIMEOUT : SEM_OK;
}

void sem_give(sem_t *s)
{
    uint32_t m = port_enter_critical();

    if (list_is_empty(&s->waiters)) {
        s->count = 1u;                 /* nobody waiting: keep it (a second give merges) */
    } else {
        sched_wake_first(&s->waiters); /* the give is used up: count stays 0 */
        sched_reschedule();            /* a woken task that outranks us runs at once */
    }
    port_exit_critical(m);
}
