#ifndef BATON_SEM_H
#define BATON_SEM_H

#include "baton.h"

/*
 * Binary semaphore: a signal one side gives and a task waits for.
 *
 * A give wakes the most important waiter (equals in arrival order). With no
 * waiter it is stored for the next take; a second give before that merges
 * into the first. Must not be moved or copied after baton_sem_init().
 */
typedef struct {
    volatile uint8_t count;             /* 1 = a give is stored */
    baton_node_t waiters;               /* most important first */
} baton_sem_t;

void baton_sem_init(baton_sem_t *s);
baton_result_t baton_sem_take(baton_sem_t *s, uint32_t ms);
void baton_sem_give(baton_sem_t *s);

#endif
