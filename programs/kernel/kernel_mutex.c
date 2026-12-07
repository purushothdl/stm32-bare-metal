#include <stddef.h>
#include "kernel.h"
#include "kernel_mutex.h"
#include "kernel_private.h"
#include "port.h"

/*
 * Mutex (step 9b: ownership, direct hand-off, timeout, and basic priority
 * inheritance).
 *
 * Contract: m->owner and m->waiters are only read or changed inside a BASEPRI
 * critical section. While m->owner is NULL, waiters is empty. If a task blocks
 * on a mutex held by a lower-priority owner, the owner inherits the waiter's
 * effective priority so medium-priority tasks cannot preempt it. On unlock,
 * the owner drops back to its base priority and hands ownership straight to
 * the highest-priority waiter (whose priority is already >= any remaining
 * waiter in the sorted list).
 *
 * Limits (9c, not implemented yet): holding multiple mutexes with different
 * boosted waiters, recomputing priority if a boosted waiter times out, and
 * transitive inheritance chains across nested mutexes.
 */

void mutex_init(mutex_t *m)
{
    m->owner = NULL;
    list_init(&m->waiters);
}

mutex_result_t mutex_lock(mutex_t *m, uint32_t ms)
{
    uint32_t mask = port_enter_critical();

    if (m->owner == NULL) {
        m->owner = current_task;
        port_exit_critical(mask);
        return MUTEX_OK;
    }
    if (m->owner == current_task) {
        for (;;) {                     /* logic mistake: re-locking own mutex */
        }
    }
    if (ms == 0u) {
        port_exit_critical(mask);
        return MUTEX_TIMEOUT;
    }

    if (current_task->priority > m->owner->priority) {
        sched_set_priority(m->owner, current_task->priority);
    }

    sched_wait_on(&m->waiters, ms);
    port_exit_critical(mask);

    return sched_wait_end() != 0u ? MUTEX_TIMEOUT : MUTEX_OK;
}

void mutex_unlock(mutex_t *m)
{
    uint32_t mask = port_enter_critical();

    if (m->owner != current_task) {
        for (;;) {                     /* logic mistake: non-owner unlock */
        }
    }
    int reschedule = 0;

    if (current_task->priority != current_task->base_priority) {
        sched_set_priority(current_task, current_task->base_priority);
        reschedule = 1;
    }
    if (list_is_empty(&m->waiters)) {
        m->owner = NULL;
    } else {
        m->owner = sched_wake_first(&m->waiters);
        reschedule = 1;
    }
    if (reschedule != 0) {
        sched_reschedule();
    }
    port_exit_critical(mask);
}
