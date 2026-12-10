#ifndef KERNEL_H
#define KERNEL_H

#include <stdint.h>

/*
 * A small preemptive kernel. Tasks run on their own stacks; the kernel swaps
 * them on every 1 ms tick, and a task can sleep with kernel_delay().
 *
 * Contract: call kernel_task_create() once per task, then kernel_start(),
 * which never returns: main() and its stack are abandoned. A task function
 * must never return. The kernel adds its own idle task, which sleeps in WFI
 * whenever no task is ready. Creating a task after kernel_start(), returning
 * from one, or making a blocking call from an interrupt handler calls
 * kernel_panic(). The FPU must not be used (its registers are not saved).
 *
 * The kernel owns SysTick, PendSV and SVC, so a program that links it must not
 * use them, nor call delay_ms()/delay_us(), which take over SysTick.
 *
 * This header is the core: tasks, time, critical sections. The things tasks
 * wait on are in kernel_sem.h, kernel_queue.h and kernel_mutex.h; include what
 * you use.
 */

#define KERNEL_MAX_TASKS       6u      /* application tasks, idle not counted */

#define KERNEL_PRIORITIES      8u      /* priorities 0 to 7; 0 is the idle task's */

#define KERNEL_TICK_HZ         1000u   /* 1 ms tick */

#define KERNEL_MIN_STACK_WORDS 40u     /* 8-word MPU guard + 32 usable words */

typedef struct task kernel_task_t;

/* Add a task with a caller-supplied 32-byte aligned stack buffer (required for
   the 32-byte MPU stack guard at the bottom of the stack). Priority 1 to 7,
   higher number = more important. The most important READY task always runs;
   equals take turns. A task that never blocks starves every task below it.
   Calls kernel_panic() on invalid arguments or if the task table is full. */
kernel_task_t *kernel_task_create(const char *name, void (*entry)(void),
                                  uint8_t priority, uint32_t *stack,
                                  uint32_t stack_words);

/* Return the minimum number of untouched 32-bit stack words ever remaining
   above the 32-byte guard for `task` (NULL = current task), based on the
   initial canary fill. */
uint32_t kernel_stack_free(const kernel_task_t *task);

/* Start the scheduler (configuring SysTick for KERNEL_TICK_HZ from sysclk_hz)
   and run the most important task. Does not return. */
void kernel_start(uint32_t sysclk_hz);

/* Longest delay, in ms (about 24 days). The delayed list is ordered with a
   signed compare of 32-bit ticks, which only holds for gaps under 2^31. */
#define KERNEL_MAX_DELAY_MS 0x7FFFFFFFu

/* Sleep the calling task. Wakes on the n-th tick from now, so the real time
   is between n-1 and n ms (the current tick is already part way through). A
   longer request than KERNEL_MAX_DELAY_MS is cut to it. Never call it from an
   interrupt, from the idle task or inside a critical section. */
void kernel_delay(uint32_t ms);

/* As a wait time, means "no timeout": for sem_take, queue_send, queue_receive,
   mutex_lock and kernel_notify_wait. */
#define KERNEL_WAIT_FOREVER 0xFFFFFFFFu

/* Ticks (ms) since kernel_start(). Wraps after about 49 days. */
uint32_t kernel_ticks(void);

/* Last 1-second CPU load in permille (0..1000 = 0.0%..100.0%), measured with
   DWT->CYCCNT across non-idle tasks. */
uint32_t kernel_cpu_load_permille(void);

/* Share of the CPU `task` (NULL = current task) used in the last finished
   1-second window, in permille (0..1000). 0 until the first window ends. */
uint32_t kernel_task_load_permille(const kernel_task_t *task);

/* Cycle count of the most recent context-switch hook (stack check + MPU
   guard swap), measured with DWT->CYCCNT. */
uint32_t kernel_switch_hook_cycles(void);

/* Number of idle WFI sleeps ended by a tick. */
uint32_t kernel_idle_count(void);

/* Set `bits` in `task`'s 32-bit notification word and wake it if it is waiting
   in kernel_notify_wait(). Safe from tasks and KERNEL_IRQ_PRIORITY ISRs. */
void kernel_notify(kernel_task_t *task, uint32_t bits);

/* Wait up to `ms` ticks (KERNEL_WAIT_FOREVER = no limit, 0 = poll) for any
   non-zero notification bit on the calling task. Returns the pending bitmask
   and clears it, or 0 on timeout. */
uint32_t kernel_notify_wait(uint32_t ms);

/* Priority of every interrupt that calls the kernel (NVIC_SetPriority). It is
   the swap level, the one BASEPRI masks, so such a handler can never cut into
   a critical section: it runs before or after one, never in the middle. A
   handler left at a more urgent level (0 is the reset default) would, and
   could read a list half edited or give just after a take checked and before it
   queued, losing the wake-up. Checked against the port in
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

/* Called on a kernel contract violation (bad setup, self-relock, non-owner
   unlock, etc.). Default implementation records the reason and task, masks
   kernel interrupts, and halts. Weak so an application can override it. */
void kernel_panic(const char *reason) __attribute__((noreturn));

#endif
