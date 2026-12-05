#ifndef KERNEL_H
#define KERNEL_H

#include <stdint.h>
#include "kernel_list.h"

/*
 * A small preemptive kernel. Tasks run on their own stacks; the kernel swaps
 * them on every 1 ms tick, and a task can sleep with kernel_delay().
 *
 * Contract: call kernel_task_create() once per task, then kernel_start(),
 * which never returns: main() and its stack
 * are abandoned. A task function must never return. The kernel adds its own
 * idle task, which sleeps in WFI whenever no task is ready.
 *
 * The kernel owns SysTick, PendSV and SVC, so a program that links it must not
 * use them, nor call delay_ms()/delay_us(), which take over SysTick.
 */

#define KERNEL_MAX_TASKS 4u            /* application tasks, idle not counted */

#define KERNEL_PRIORITIES 8u           /* priorities 0 to 7; 0 is the idle task's */

/* Add a task. Priority 1 to 7, higher number = more important. The most
   important READY task always runs; equals take turns. A task that never
   blocks starves every task below it. Stops forever if there is no room or
   the priority is 0 or 8 and up (a setup mistake). */
void kernel_task_create(void (*entry)(void), uint8_t priority);

/* Start the scheduler and run the most important task. Does not return. */
void kernel_start(void);

/* Longest delay, in ms (about 24 days). The delayed list is ordered with a
   signed compare of 32-bit ticks, which only holds for gaps under 2^31. */
#define KERNEL_MAX_DELAY_MS 0x7FFFFFFFu

/* Sleep the calling task. Wakes on the n-th tick from now, so the real time
   is between n-1 and n ms (the current tick is already part way through). A
   longer request than KERNEL_MAX_DELAY_MS is cut to it. Never call it from an
   interrupt, from the idle task or inside a critical section. */
void kernel_delay(uint32_t ms);

/* Ticks (ms) since kernel_start(). Wraps after about 49 days. */
uint32_t kernel_ticks(void);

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

/* Wait for the longest time that means "no timeout". */
#define KERNEL_WAIT_FOREVER 0xFFFFFFFFu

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
   KERNEL_IRQ_PRIORITY (see below). */
void sem_give(sem_t *s);

/* Priority of every interrupt that calls the kernel (NVIC_SetPriority). It is
   the swap level, the one BASEPRI masks, so such a handler can never cut into
   a critical section: it runs before or after one, never in the middle. A
   handler left at a more urgent level (0 is the reset default) would, and
   could read a list half edited or give just after sem_take checked the count
   and before it queued, losing the wake-up. Checked against the port in
   port_cm4.c. Handlers at other levels must not call the kernel. */
#define KERNEL_IRQ_PRIORITY 15u

/*
 * Critical section: while inside, no task swap can happen, so shared data can
 * be read and modified without another task getting in between. Interrupts
 * more urgent than the swap priority still run. Keep it very short (a few
 * instructions): a tick that arrives meanwhile waits, it is not lost, but it
 * is late. Never yield or wait inside it. Nesting works if each exit gets the
 * value returned by its own enter:
 *
 *     uint32_t m = kernel_enter_critical();
 *     shared = shared + 1u;
 *     kernel_exit_critical(m);
 */
uint32_t kernel_enter_critical(void);
void kernel_exit_critical(uint32_t saved);

#endif
