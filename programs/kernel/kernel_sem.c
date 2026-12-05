#include "kernel.h"
#include "kernel_private.h"
#include "port.h"

/*
 * The binary semaphore: a task waits for a signal that another task or an
 * interrupt handler gives.
 *
 * Contract: sem_t.count is 0 or 1. A WAITING task sits in the waiters list of
 * the semaphore it waits on, most important first, equals in the order they
 * began to wait; it is in no other list. Only sem_give() wakes it. All list
 * and state changes happen inside the critical section (BASEPRI), so a
 * handler at KERNEL_IRQ_PRIORITY never sees a half-done change. The ready
 * lists and the pick belong to kernel.c; this file reaches them only through
 * sched_make_ready(), sched_leave_ready() and sched_reschedule().
 */

void sem_init(sem_t *s)
{
    s->count = 0u;
    list_init(&s->waiters);
}

/* Take t out of its ready list and put it in s's waiters, most important
   first. The walk stops at the first waiter LESS important than t, so equals
   stay in the order they began to wait. */
static void block_on(task_t *t, sem_t *s)
{
    sched_leave_ready(t);
    t->state = TASK_WAITING;

    node_t *pos = s->waiters.next;
    while (pos != &s->waiters &&
           ((task_t *)pos->owner)->priority >= t->priority) {
        pos = pos->next;
    }
    list_insert_before(pos, &t->node);
}

/* Same shape as kernel_delay: change lists and state inside the critical
   section, then wait for the swap. The wait loop leaves only after a give has
   made the task READY and it has been run again. */
void sem_take(sem_t *s)
{
    uint32_t m = port_enter_critical();

    if (s->count != 0u) {
        s->count = 0u;
        port_exit_critical(m);
        return;
    }
    block_on(current_task, s);
    sched_reschedule();
    port_exit_critical(m);

    while (current_task->state == TASK_WAITING) {
    }
}

void sem_give(sem_t *s)
{
    uint32_t m = port_enter_critical();

    if (list_is_empty(&s->waiters)) {
        s->count = 1u;                 /* nobody waiting: keep it (a second give merges) */
    } else {
        task_t *t = (task_t *)s->waiters.next->owner;

        list_remove(&t->node);
        sched_make_ready(t);           /* the give is used up: count stays 0 */
        sched_reschedule();            /* a woken task that outranks us runs at once */
    }
    port_exit_critical(m);
}
