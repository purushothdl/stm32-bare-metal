#ifndef KERNEL_PRIVATE_H
#define KERNEL_PRIVATE_H

#include <stdint.h>
#include "kernel_list.h"

/* Shared by kernel.c (the scheduler) and port_cm4.c (the context switch). Not
   for applications: they include kernel.h only. */

/* BLOCKED = waiting for a time (in the delayed list); WAITING = waiting for a
   signal (in the waiters list of a semaphore). */
typedef enum { TASK_READY, TASK_BLOCKED, TASK_WAITING } task_state_t;

/* One record per task. sp must stay the FIRST member: the PendSV assembly
   reads and writes it at offset 0 of the task pointer (checked in
   port_cm4.c). */
typedef struct {
    uint32_t *sp;                       /* saved PSP, valid while NOT running */
    volatile task_state_t state;        /* READY or BLOCKED */
    uint8_t priority;                   /* higher number = more important; idle is 0 */
    volatile uint32_t wake_tick;        /* tick at which a BLOCKED task wakes */
    node_t node;                        /* its one list: ready, delayed or a semaphore's waiters */
} task_t;

/* Not static, and named in the PendSV assembly. volatile: they change inside
   exception handlers. current_task is the task that is running now;
   next_task is the one PendSV will switch to. */
extern task_t *volatile current_task;
extern task_t *volatile next_task;

/* Called by the SysTick handler once per tick: counts, wakes, picks. */
void kernel_tick(void);

/*
 * What the scheduler (kernel.c) offers the files that block and wake tasks
 * (kernel_sem.c now; the queue and mutex of step 8 later).
 *
 * Contract: call these only inside a critical section, or from the tick. They
 * are the only code that touches the ready lists and the bitmap.
 */

/* Put t at the back of its priority's ready list and mark it READY. t must be
   in no list. */
void sched_make_ready(task_t *t);

/* Take t out of its ready list (and clear the priority's bit if it was the
   last). The caller then puts it in another list and sets its state. */
void sched_leave_ready(task_t *t);

/* Choose the most important READY task, and ask for a swap if it is not the
   running one. Call it after any change that could alter that choice. */
void sched_reschedule(void);

#endif
