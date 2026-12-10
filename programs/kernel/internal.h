#ifndef INTERNAL_H
#define INTERNAL_H

#include <stdint.h>
#include "baton.h"

/* Shared between Baton's own files. Applications include baton.h. */

/* ---- The task record --------------------------------------------------- */

typedef enum {
    TASK_READY,                         /* in a ready list (the running task too) */
    TASK_BLOCKED,                       /* waiting for a time: in the delayed list */
    TASK_WAITING                        /* waiting for an event; with a timeout, in the
                                           delayed list too */
} task_state_t;

struct baton_task {
    uint32_t *sp;                       /* saved PSP while not running; must be FIRST (PendSV) */
    const char *name;
    uint32_t *stack_base;               /* lowest address */
    uint32_t stack_words;

    volatile task_state_t state;
    uint8_t priority;                   /* effective: may be raised by inheritance */
    uint8_t base_priority;              /* as created */

    baton_node_t node;                  /* in a ready list or the delayed list */
    volatile uint32_t wake_tick;        /* when the delayed list wakes it */

    baton_node_t event_node;            /* in the wait list of a semaphore, queue or mutex */
    baton_node_t *waiting_list;         /* that list, or NULL */
    volatile uint8_t timed;             /* WAITING with a timeout */
    volatile uint8_t timed_out;         /* the last wait ended by timeout */

    volatile uint8_t notify_waiting;    /* WAITING for a notification */
    volatile uint32_t notify_bits;

    void *xfer;                         /* queue wait: where the item goes to or comes from */

    baton_node_t owned_mutexes;         /* mutexes it holds */
    struct baton_mutex *waiting_mutex;  /* the mutex it waits for, or NULL */

    uint32_t cycles;                    /* CPU cycles used in this one-second window */
    uint32_t last_cycles;               /* and in the last full one */
};

static inline baton_task_t *task_of(const baton_node_t *n)
{
    return (baton_task_t *)n->owner;
}

/* ---- sched.c: call inside a critical section or the tick, except where noted */

/* The running task, and the one PendSV will switch to. Used by the PendSV
   assembly; volatile because handlers change them. */
extern baton_task_t *volatile current_task;
extern baton_task_t *volatile next_task;

void sched_init(void);

/* Pick the first task to run and make it current. Returns it. */
baton_task_t *sched_first(void);

void sched_tick(void);

/* Put t, which must be in no ready or delayed list, at the back of its ready
   list. */
void sched_make_ready(baton_task_t *t);

/* Pick again, and ask for a swap if another task should run. */
void sched_reschedule(void);

/* Start a wait of the running task: on an event list, or with list NULL for a
   notification. Then leave the critical section and call sched_wait_end(). */
void sched_wait_on(baton_node_t *list, uint32_t ms);

/* Outside the critical section: hold the task here until it has been woken. */
baton_result_t sched_wait_end(void);

/* End t's wait and make it ready. Call sched_reschedule() afterwards. */
void sched_wake(baton_task_t *t);

/* The same for the first waiter on a list, which must not be empty. */
baton_task_t *sched_wake_first(baton_node_t *list);

/* Change t's effective priority, keeping its lists in order. */
void sched_set_priority(baton_task_t *t, uint8_t priority);

/* Panic if called from a handler. Needs no critical section. */
void sched_require_task(void);

/* ---- task.c ------------------------------------------------------------ */

extern baton_task_t task_table[BATON_MAX_TASKS];
extern unsigned task_count;

/* Called by PendSV on the task being swapped out. */
void task_check_stack(void);

/* ---- mutex.c ----------------------------------------------------------- */

/* t gave up waiting for a mutex: the owner may lose its inherited priority. */
void mutex_on_timeout(baton_task_t *t);

/* ---- stats.c ----------------------------------------------------------- */

void stats_start(uint32_t sysclk_hz);
void stats_tick(void);
void stats_on_switch(uint32_t now, uint32_t hook_cycles);

#endif
