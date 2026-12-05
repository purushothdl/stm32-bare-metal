#include "kernel.h"
#include "kernel_private.h"
#include "port.h"

/*
 * The binary semaphore: a task waits for a signal that another task or an
 * interrupt handler gives, for as long as it is willing to.
 *
 * Contract: sem_t.count is 0 or 1. A WAITING task sits in the waiters list of
 * the semaphore it waits on, through its EVENT node, most important first,
 * equals in the order they began to wait. If it waits with a timeout (timed
 * set) it also sits in the delayed list, through its STATE node. A wait ends
 * in exactly one of two ways, and each removes the task from BOTH lists:
 *   - sem_give() wakes the first waiter: leaves waiters, leaves delayed if
 *     timed, becomes READY;
 *   - the tick (kernel.c) finds it due in the delayed list: leaves delayed,
 *     leaves waiters, sets timed_out, becomes READY.
 * They cannot interleave: both run at the kernel's interrupt level, which a
 * critical section holds back, so one finishes before the other starts. All
 * list and state changes happen inside the critical section (BASEPRI). The
 * ready lists, the delayed list and the pick belong to kernel.c; this file
 * reaches them only through the sched_* functions.
 */

void sem_init(sem_t *s)
{
    s->count = 0u;
    list_init(&s->waiters);
}

/* Put t in s's waiters through its event node, most important first. The walk
   stops at the first waiter LESS important than t, so equals stay in the
   order they began to wait. */
static void enqueue_waiter(task_t *t, sem_t *s)
{
    node_t *pos = s->waiters.next;
    while (pos != &s->waiters &&
           ((task_t *)pos->owner)->priority >= t->priority) {
        pos = pos->next;
    }
    list_insert_before(pos, &t->event_node);
}

/* Same shape as kernel_delay: change lists and state inside the critical
   section, then wait for the swap. The wait loop leaves only after a give or
   the tick has made the task READY and it has been run again; the answer is
   then in timed_out. */
sem_result_t sem_take(sem_t *s, uint32_t ms)
{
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

    task_t *t = current_task;

    sched_leave_ready(t);
    t->state = TASK_WAITING;
    t->timed_out = 0u;
    enqueue_waiter(t, s);
    if (ms != KERNEL_WAIT_FOREVER) {
        if (ms > KERNEL_MAX_DELAY_MS) {
            ms = KERNEL_MAX_DELAY_MS;
        }
        t->timed = 1u;
        sched_delay_add(t, ms);
    }
    sched_reschedule();
    port_exit_critical(m);

    while (t->state == TASK_WAITING) {
    }
    return t->timed_out != 0u ? SEM_TIMEOUT : SEM_OK;
}

void sem_give(sem_t *s)
{
    uint32_t m = port_enter_critical();

    if (list_is_empty(&s->waiters)) {
        s->count = 1u;                 /* nobody waiting: keep it (a second give merges) */
    } else {
        task_t *t = (task_t *)s->waiters.next->owner;

        list_remove(&t->event_node);
        if (t->timed) {
            sched_delay_remove(t);     /* its timeout must not wake it a second time */
            t->timed = 0u;
        }
        sched_make_ready(t);           /* the give is used up: count stays 0 */
        sched_reschedule();            /* a woken task that outranks us runs at once */
    }
    port_exit_critical(m);
}
