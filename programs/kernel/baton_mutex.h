#ifndef BATON_MUTEX_H
#define BATON_MUTEX_H

#include "baton.h"

/*
 * Mutex: a lock with an owner, with priority inheritance.
 *
 * While a more important task waits, the owner runs at that task's priority,
 * so a task in between cannot hold both up. Unlocking hands the lock straight
 * to the most important waiter. Only the owner may unlock, and it must not
 * lock again: both panic. Must not be moved or copied after
 * baton_mutex_init().
 */
typedef struct baton_mutex {
    baton_task_t *volatile owner;       /* NULL = free */
    baton_node_t waiters;               /* most important first */
    baton_node_t owner_node;            /* in the owner's list of held mutexes */
} baton_mutex_t;

void baton_mutex_init(baton_mutex_t *m);
baton_result_t baton_mutex_lock(baton_mutex_t *m, uint32_t ms);
void baton_mutex_unlock(baton_mutex_t *m);

#endif
