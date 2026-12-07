#ifndef KERNEL_MUTEX_H
#define KERNEL_MUTEX_H

#include <stdint.h>
#include "kernel.h"
#include "kernel_list.h"

struct task;

/*
 * Mutex: a lock with an owner, for protecting a shared resource (like SPI or a
 * multi-field struct) across a long job without holding off interrupts and
 * unrelated tasks.
 *
 * Contract: owner is NULL while unlocked, or points to the task that locked
 * it. Only the owner may call mutex_unlock(); a non-owner stops forever (a
 * bug). Locking a mutex you already own also stops forever (no recursive
 * locking). When the owner unlocks with tasks waiting, ownership is handed
 * straight to the most important waiter (equals in arrival order) inside the
 * critical section, so no other task can slip in between. Never call from an
 * interrupt handler (handlers are not tasks), from the idle task, or inside a
 * critical section. Needs mutex_init() before first use and must not move
 * afterwards.
 */
typedef struct mutex {
    struct task *volatile owner;        /* NULL = free; otherwise the holding task */
    node_t waiters;                     /* tasks waiting to lock, most important first */
    node_t owner_node;                  /* links this mutex into owner->owned_mutexes */
} mutex_t;

/* How a mutex_lock ended. */
typedef enum { MUTEX_OK, MUTEX_TIMEOUT } mutex_result_t;

/* Start unlocked: owner NULL, nobody waiting. */
void mutex_init(mutex_t *m);

/* Acquire the lock. If free, claim it and return MUTEX_OK at once. Otherwise
   wait at most `ms` ticks: MUTEX_OK if handed the lock, MUTEX_TIMEOUT if the
   time ran out first. ms == 0 never waits; KERNEL_WAIT_FOREVER waits with no
   limit. Stops forever if the caller already owns `m`. */
mutex_result_t mutex_lock(mutex_t *m, uint32_t ms);

/* Release the lock. Hands ownership straight to the most important waiter (if
   any) and reschedules. Stops forever if the caller is not the owner. */
void mutex_unlock(mutex_t *m);

#endif
