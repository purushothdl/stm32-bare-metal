#ifndef BATON_H
#define BATON_H

#include <stdint.h>

/*
 * Baton: a small preemptive kernel for the Cortex-M4.
 *
 * Call baton_task_create() once per task, then baton_start(), which never
 * returns. The most important ready task always runs; equals take turns on
 * the 1 ms tick. Semaphores, queues and mutexes are in their own headers.
 *
 * Rules:
 *   - Baton owns SysTick, PendSV, SVC, MemManage, MPU region 0 and the DWT
 *     cycle counter.
 *   - A handler that calls Baton must run at BATON_IRQ_PRIORITY, and may only
 *     use baton_sem_give(), baton_notify() and baton_queue_send() with ms 0.
 *   - A call that can wait may only be made by a task, outside a critical
 *     section.
 *   - A task function must never return.
 *   - No FPU: its registers are not saved.
 * Most broken rules are caught and call baton_panic().
 */

#define BATON_MAX_TASKS       6u       /* not counting the idle task */
#define BATON_PRIORITIES      8u       /* 0 to 7; higher is more important, 0 is idle's */
#define BATON_TICK_HZ         1000u    /* times in this API are ticks, so 1 tick = 1 ms */
#define BATON_MIN_STACK_WORDS 40u      /* 8-word MPU guard + 32 usable words */

/* The interrupt priority that critical sections hold back. A handler left
   more urgent (0 is the reset default) could cut into one and corrupt a list. */
#define BATON_IRQ_PRIORITY    15u

typedef struct baton_task baton_task_t;

/* A link in a kernel list. Public only so that a semaphore, queue or mutex can
   contain one; applications never touch it. */
typedef struct baton_node {
    struct baton_node *prev;
    struct baton_node *next;
    void *owner;                        /* what contains this node */
} baton_node_t;

/* How a call that can wait ended. */
typedef enum { BATON_OK, BATON_TIMEOUT } baton_result_t;

/* ---- Waiting times ----------------------------------------------------
   Every `ms` below works the same way: 0 never waits, BATON_WAIT_FOREVER has
   no limit, and n ends on the n-th tick from now, so after n-1 to n ms. */

#define BATON_WAIT_FOREVER 0xFFFFFFFFu

/* Longer waits are cut to this (about 24 days): wake times are ordered with a
   signed compare, which needs gaps under 2^31 ticks. */
#define BATON_MAX_DELAY_MS 0x7FFFFFFFu

/* ---- Tasks ------------------------------------------------------------- */

/* Add a task, before baton_start(). Priority 1 to 7. The stack must be 32-byte
   aligned (the MPU guard needs it) and an even number of words. */
baton_task_t *baton_task_create(const char *name, void (*entry)(void),
                                uint8_t priority, uint32_t *stack,
                                uint32_t stack_words);

/* Run the tasks. sysclk_hz is the core clock. Does not return. */
void baton_start(uint32_t sysclk_hz);

/* Sleep the calling task. */
void baton_delay(uint32_t ms);

/* Ticks (ms) since baton_start(). Wraps after about 49 days. */
uint32_t baton_ticks(void);

/* ---- Notifications ----------------------------------------------------- */

/* Set bits in a task's notification word, and wake it if it is waiting. */
void baton_notify(baton_task_t *task, uint32_t bits);

/* Wait for any bit. Returns the bits and clears them, or 0 on timeout. */
uint32_t baton_notify_wait(uint32_t ms);

/* ---- Critical sections ------------------------------------------------- */

/* No task swap, tick or handler at BATON_IRQ_PRIORITY can run in between, so
   keep it to a few instructions. They nest: give each exit what its own enter
   returned. */
uint32_t baton_enter_critical(void);
void baton_exit_critical(uint32_t saved);

/* ---- Measurements (task NULL = the calling task) ----------------------- */

/* Busy time in the last full second, in tenths of a percent (0 to 1000): the
   whole CPU, or one task. */
uint32_t baton_cpu_load_permille(void);
uint32_t baton_task_load_permille(const baton_task_t *task);

/* The fewest stack words `task` has ever had to spare. */
uint32_t baton_stack_free(const baton_task_t *task);

/* CPU cycles the last swap spent on the stack check and the MPU guard. */
uint32_t baton_switch_hook_cycles(void);

/* Idle sleeps ended by a tick: roughly the ms the CPU was idle. */
uint32_t baton_idle_count(void);

/* ---- Panic ------------------------------------------------------------- */

/* A broken rule ends here. The default records the reason and stops; it is
   weak, so an application can supply its own. */
void baton_panic(const char *reason) __attribute__((noreturn));

#endif
