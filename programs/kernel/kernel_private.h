#ifndef KERNEL_PRIVATE_H
#define KERNEL_PRIVATE_H

#include <stdint.h>
#include "kernel_list.h"

/* Shared by kernel.c (the scheduler) and port_cm4.c (the context switch). Not
   for applications: they include kernel.h only. */

/* BLOCKED = waiting for a time only (in the delayed list); WAITING = waiting
   for an event (in the waiters list of a semaphore, queue or mutex, or flagged
   notify_waiting), and also in the delayed list when it has a timeout. */
typedef enum { TASK_READY, TASK_BLOCKED, TASK_WAITING } task_state_t;

/* One record per task. sp must stay the FIRST member: the PendSV assembly
   reads and writes it at offset 0 of the task pointer (checked in
   port_cm4.c). */
typedef struct task {
    uint32_t *sp;                       /* saved PSP, valid while NOT running */
    const char *name;                   /* task name for debugging / panic reports */
    uint32_t *stack_base;               /* lowest address of this task's stack */
    uint32_t stack_words;               /* stack size in 32-bit words */
    uint32_t cycles;                    /* DWT cycles spent in this task (current window) */
    uint32_t last_cycles;               /* same, for the last finished window */
    volatile task_state_t state;        /* READY, BLOCKED or WAITING */
    uint8_t priority;                   /* effective priority; higher = more important; idle is 0 */
    uint8_t base_priority;              /* original priority from kernel_task_create() */
    volatile uint8_t timed;             /* WAITING with a timeout: node is in the delayed list too */
    volatile uint8_t timed_out;         /* set by the tick when the timeout ended a wait */
    volatile uint8_t notify_waiting;    /* 1 while blocked in kernel_notify_wait() */
    volatile uint32_t notify_bits;      /* pending 32-bit task notification flags */
    volatile uint32_t wake_tick;        /* tick at which a BLOCKED or timed WAITING task wakes */
    node_t node;                        /* state node: the ready list, or the delayed list */
    node_t event_node;                  /* event node: a semaphore's, queue's or mutex's wait list */
    node_t owned_mutexes;               /* list of mutexes this task currently holds */
    node_t *waiting_list;               /* event wait list this task is in while WAITING */
    void *waiting_mutex;                /* non-NULL while WAITING on a mutex (for chain & timeout) */
    void *xfer;                         /* WAITING on a queue: where the item goes (receiver) or comes from (sender) */
} task_t;

/* Not static, and named in the PendSV assembly. volatile: they change inside
   exception handlers. current_task is the task that is running now;
   next_task is the one PendSV will switch to. */
extern task_t *volatile current_task;
extern task_t *volatile next_task;

/* Called by the SysTick handler once per tick: counts, wakes, picks. */
void kernel_tick(void);

/* Called by PendSV after saving current_task->sp: panics if the outgoing task
   overflowed its stack or overwrote its bottom canary words. */
void kernel_check_stack(void);

/* Called by port_on_switch() with the current DWT->CYCCNT before switching
   current_task to next_task, to attribute elapsed cycles to current_task. */
void kernel_account_switch(uint32_t now_cycles, uint32_t switch_cycles);

/*
 * What the scheduler (kernel.c) offers the files that block and wake tasks
 * (kernel_sem.c, kernel_queue.c, kernel_mutex.c).
 *
 * Contract: call these only inside a critical section, or from the tick. They
 * are the only code that touches the ready lists and the bitmap.
 */

/* Panic if called from an interrupt handler: for calls only a task may make.
   The one function here that needs no critical section. */
void sched_require_task(void);

/* Put t at the back of its priority's ready list and mark it READY. t must be
   in no list. */
void sched_make_ready(task_t *t);

/* Take t out of its ready list (and clear the priority's bit if it was the
   last). The caller then puts it in another list and sets its state. */
void sched_leave_ready(task_t *t);

/* Choose the most important READY task, and ask for a swap if it is not the
   running one. Call it after any change that could alter that choice. */
void sched_reschedule(void);

/* Put t in the delayed list to wake `ms` ticks from now (sorted by wake time,
   equals in the order added). t must already be out of its ready list; the
   caller sets its state. */
void sched_delay_add(task_t *t, uint32_t ms);

/* Take t out of the delayed list. The caller then makes it ready. */
void sched_delay_remove(task_t *t);

/* The running task starts waiting on `list` (an event list: a semaphore's
   waiters, a queue's senders or receivers), for at most `ms` ticks
   (KERNEL_WAIT_FOREVER = no limit; longer than KERNEL_MAX_DELAY_MS is cut).
   Leaves the ready list, becomes WAITING, joins the list most important
   first, joins the delayed list if timed, and reschedules. Call it inside a
   critical section, then exit the section and call sched_wait_end(). */
void sched_wait_on(node_t *list, uint32_t ms);

/* End the wait of the first task on `list`, which must not be empty: it
   leaves the list (and the delayed list if timed) and becomes READY. Returns
   it. Call sched_reschedule() afterwards. */
task_t *sched_wake_first(node_t *list);

/* After the critical section: wait until the task has been woken and run
   again. Returns 1 if the timeout ended the wait, 0 if an event did. */
uint8_t sched_wait_end(void);

/* Change t's effective priority to new_priority (used by priority inheritance).
   If t is READY, moves it to the new ready list and updates ready_bitmap.
   If t is WAITING in an event list, re-sorts it there so the head stays the
   highest-priority waiter. Call inside a critical section, then call
   sched_reschedule() if the best task may have changed. */
void sched_set_priority(task_t *t, uint8_t new_priority);

/* Called by kernel_tick() when a task times out while waiting on a mutex
   (t->waiting_mutex != NULL), so the owner's inherited priority is recomputed
   after t leaves the wait list. */
void mutex_on_timeout(task_t *t);

#endif
