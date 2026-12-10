#include <stddef.h>
#include "baton_mutex.h"
#include "internal.h"
#include "list.h"
#include "port.h"

/*
 * The mutex. A task's effective priority is the highest of its own and those
 * of the tasks waiting for any mutex it holds. When it changes and the task is
 * itself waiting for a mutex, that mutex's owner is recomputed too, and so on
 * along the chain.
 *
 * A held mutex is in its owner's owned_mutexes list, through owner_node.
 */

/* Recompute t, then follow the chain. The limit stops a deadlock (a chain that
   closes on itself) from looping here forever. */
static void update_priority(baton_task_t *t)
{
    for (unsigned steps = 0u; t != NULL && steps < BATON_MAX_TASKS; steps++) {
        uint8_t best = t->base_priority;

        for (baton_node_t *n = t->owned_mutexes.next; n != &t->owned_mutexes; n = n->next) {
            const baton_mutex_t *m = (const baton_mutex_t *)n->owner;

            if (!list_is_empty(&m->waiters)) {
                uint8_t top = task_of(m->waiters.next)->priority;

                if (top > best) {
                    best = top;
                }
            }
        }
        if (best == t->priority) {
            return;
        }
        sched_set_priority(t, best);
        t = (t->waiting_mutex != NULL) ? t->waiting_mutex->owner : NULL;
    }
}

static void give_to(baton_mutex_t *m, baton_task_t *t)
{
    m->owner = t;
    list_insert_tail(&t->owned_mutexes, &m->owner_node);
}

void baton_mutex_init(baton_mutex_t *m)
{
    m->owner = NULL;
    list_init(&m->waiters);
    m->owner_node.owner = m;
}

baton_result_t baton_mutex_lock(baton_mutex_t *m, uint32_t ms)
{
    sched_require_task();

    uint32_t saved = port_enter_critical();

    if (m->owner == NULL) {
        give_to(m, current_task);
        port_exit_critical(saved);
        return BATON_OK;
    }
    if (m->owner == current_task) {
        baton_panic("mutex self-relock");
    }
    if (ms == 0u) {
        port_exit_critical(saved);
        return BATON_TIMEOUT;
    }
    current_task->waiting_mutex = m;
    sched_wait_on(&m->waiters, ms);
    update_priority(m->owner);
    sched_reschedule();                 /* the owner may just have been raised */
    port_exit_critical(saved);

    return sched_wait_end();
}

void baton_mutex_unlock(baton_mutex_t *m)
{
    sched_require_task();

    uint32_t saved = port_enter_critical();

    if (m->owner != current_task) {
        baton_panic("mutex non-owner unlock");
    }
    list_remove(&m->owner_node);
    update_priority(current_task);      /* drop what this mutex lent it */

    if (list_is_empty(&m->waiters)) {
        m->owner = NULL;
    } else {
        baton_task_t *t = sched_wake_first(&m->waiters);

        t->waiting_mutex = NULL;
        give_to(m, t);
        sched_reschedule();
    }
    port_exit_critical(saved);
}

void mutex_on_timeout(baton_task_t *t)
{
    baton_mutex_t *m = t->waiting_mutex;

    t->waiting_mutex = NULL;
    update_priority(m->owner);
}
