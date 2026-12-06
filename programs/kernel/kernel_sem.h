#ifndef KERNEL_SEM_H
#define KERNEL_SEM_H

#include <stdint.h>
#include "kernel.h"
#include "kernel_list.h"

/*
 * Binary semaphore: a signal one task waits for and another gives.
 *
 * Contract: count is 0 or 1. A give with nobody waiting sets it to 1 and is
 * remembered, but a second give before a take changes nothing (the two merge
 * into one). A give with tasks waiting wakes the MOST important waiter (equals
 * in the order they began to wait) and leaves count at 0; if it outranks the
 * giver it runs at once. A semaphore needs sem_init() before first use, and
 * must not move or be copied afterwards (tasks point into it).
 */
typedef struct {
    volatile uint8_t count;             /* 1 = a give is stored */
    node_t waiters;                     /* tasks waiting, most important first */
} sem_t;

/* Start empty: count 0, nobody waiting. */
void sem_init(sem_t *s);

/* How a sem_take ended. */
typedef enum { SEM_OK, SEM_TIMEOUT } sem_result_t;

/* If a give is stored, consume it and return SEM_OK. Otherwise wait at most
   `ms` for a give: SEM_OK if one woke this task, SEM_TIMEOUT if the time ran
   out first (a give arriving after that is stored for the next take, not
   lost). ms == 0 never waits; KERNEL_WAIT_FOREVER waits with no
   limit; a longer ms than KERNEL_MAX_DELAY_MS is cut to it. As with
   kernel_delay, the real time is between ms-1 and ms. Never call it from an
   interrupt, from the idle task or inside a critical section. */
sem_result_t sem_take(sem_t *s, uint32_t ms);

/* Signal. Wakes the most important waiter, or stores one give. Callable from
   a task, or from an interrupt handler whose priority is
   KERNEL_IRQ_PRIORITY (see kernel.h). */
void sem_give(sem_t *s);

#endif
