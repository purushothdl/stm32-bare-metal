#include <stddef.h>
#include "kernel.h"
#include "kernel_mutex.h"
#include "kernel_private.h"
#include "port.h"

/*
 * Mutex (step 9a: ownership, direct hand-off, timeout — no priority
 * inheritance yet).
 *
 * Contract: m->owner and m->waiters are only read or changed inside a BASEPRI
 * critical section. While m->owner is NULL, waiters is empty. On unlock with
 * waiters present, ownership transfers straight to the first waiter before
 * leaving the critical section, so the woken task always owns the mutex when
 * it resumes.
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
    if (list_is_empty(&m->waiters)) {
        m->owner = NULL;
    } else {
        m->owner = sched_wake_first(&m->waiters);
        sched_reschedule();
    }
    port_exit_critical(mask);
}
