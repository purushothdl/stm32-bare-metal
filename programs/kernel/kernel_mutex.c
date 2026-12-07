#include <stddef.h>
#include "kernel.h"
#include "kernel_mutex.h"
#include "kernel_private.h"
#include "port.h"

/*
 * Mutex (step 9c part 2: full priority inheritance — ownership, direct
 * hand-off, timeout, multiple held mutexes, waiter timeout recompute, and
 * transitive inheritance chains).
 *
 * Contract: m->owner, m->waiters, m->owner_node and each task's owned_mutexes
 * are only read or changed inside a BASEPRI critical section (or kernel_tick).
 * While m->owner is NULL, waiters is empty and owner_node is unlinked. While
 * locked, m->owner_node sits in m->owner->owned_mutexes. While a task waits on
 * a mutex, task->waiting_mutex points to that mutex; both mutex_unlock() and
 * mutex_on_timeout() clear it when the wait ends.
 *
 * Effective priority of any task is max(base_priority, highest waiter across
 * all mutexes it currently owns), propagated along waiting_mutex -> owner
 * chains whenever a task's effective priority changes (both up on lock and
 * down on timeout).
 */

/* Recompute t's effective priority from its owned mutexes. If it changed and t
   is itself waiting on a mutex, sched_set_priority() re-sorts t in that wait
   list and we continue to that mutex's owner. Bounded by KERNEL_MAX_TASKS so
   even a deadlock cycle cannot hang inside a critical section. */
static void mutex_propagate_priority(task_t *t)
{
    for (unsigned steps = 0u; t != NULL && steps < KERNEL_MAX_TASKS; steps++) {
        uint8_t old_prio = t->priority;
        uint8_t best = t->base_priority;

        for (node_t *n = t->owned_mutexes.next; n != &t->owned_mutexes; n = n->next) {
            mutex_t *m = (mutex_t *)n->owner;

            if (!list_is_empty(&m->waiters)) {
                task_t *top = (task_t *)m->waiters.next->owner;

                if (top->priority > best) {
                    best = top->priority;
                }
            }
        }
        if (best == old_prio) {
            break;
        }
        sched_set_priority(t, best);

        mutex_t *wm = (mutex_t *)t->waiting_mutex;
        t = (wm != NULL) ? wm->owner : NULL;
    }
}

void mutex_init(mutex_t *m)
{
    m->owner = NULL;
    list_init(&m->waiters);
    m->owner_node.prev = NULL;
    m->owner_node.next = NULL;
    m->owner_node.owner = m;
}

mutex_result_t mutex_lock(mutex_t *m, uint32_t ms)
{
    uint32_t mask = port_enter_critical();

    if (m->owner == NULL) {
        m->owner = current_task;
        list_insert_tail(&current_task->owned_mutexes, &m->owner_node);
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

    current_task->waiting_mutex = m;
    sched_wait_on(&m->waiters, ms);
    mutex_propagate_priority(m->owner);
    sched_reschedule();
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

    list_remove(&m->owner_node);

    uint8_t old_prio = current_task->priority;
    mutex_propagate_priority(current_task);
    int reschedule = (current_task->priority != old_prio);

    if (list_is_empty(&m->waiters)) {
        m->owner = NULL;
    } else {
        task_t *next = sched_wake_first(&m->waiters);

        next->waiting_mutex = NULL;
        m->owner = next;
        list_insert_tail(&next->owned_mutexes, &m->owner_node);
        reschedule = 1;
    }
    if (reschedule != 0) {
        sched_reschedule();
    }
    port_exit_critical(mask);
}

void mutex_on_timeout(task_t *t)
{
    mutex_t *m = (mutex_t *)t->waiting_mutex;

    t->waiting_mutex = NULL;
    if (m->owner != NULL) {
        mutex_propagate_priority(m->owner);
    }
}
