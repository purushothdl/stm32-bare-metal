#include "stm32f4xx.h"
#include "kernel.h"
#include "kernel_private.h"
#include "port.h"

/*
 * The scheduler: which task runs, and for how long. The context switch itself
 * is in port_cm4.c.
 *
 * Contract: tasks are READY, BLOCKED or WAITING. Every READY task sits in the
 * ready list of its priority, and ready_bitmap has bit p set exactly while
 * list p is not empty. Every BLOCKED task sits in the delayed list, ordered by
 * wake time, soonest first. Every WAITING task sits in the waiters list of the
 * semaphore it waits on, most important first. A task is in exactly one list,
 * so one node serves all three; only sem_give() wakes a WAITING task, the tick
 * never touches it. Every tick (1 ms) kernel_tick() wakes the tasks at the front
 * of the delayed list whose time has come (all of them, a tick can wake
 * several) and picks the most important READY task: the top bit of the
 * bitmap names its priority, the first node of that list is the task. A woken
 * task that outranks the running one takes the CPU at once. Equal tasks take
 * turns because a picked task goes to the back of its list. The idle task is
 * alone at priority 0 and runs only when nothing else is ready.
 *
 * Who changes a task's state and lists (one writer at a time):
 *   - the task itself blocks, inside a critical section (kernel_delay,
 *     sem_take)
 *   - kernel_tick wakes it, in the SysTick handler (a delay), or sem_give
 *     does, inside a critical section (a signal)
 *   - PendSV changes no state: it only swaps stacks
 * SysTick cannot run during a critical section, so a half-done change (a task
 * out of its list but not yet BLOCKED) is never seen.
 */

#define STACK_WORDS 128u               /* 512 bytes per task stack */

/* 8-byte aligned: the core keeps the stack 8-byte aligned on exception entry
   (CCR.STKALIGN). */
static uint32_t stacks[KERNEL_MAX_TASKS][STACK_WORDS] __attribute__((aligned(8)));
static uint32_t idle_stack[STACK_WORDS] __attribute__((aligned(8)));

static task_t   tasks[KERNEL_MAX_TASKS];
static task_t   idle_task;
static unsigned task_count;

static node_t   ready[KERNEL_PRIORITIES];  /* one list per priority */
static uint32_t ready_bitmap;              /* bit p set = ready[p] not empty */
static node_t   delayed;                   /* BLOCKED tasks, soonest wake first */

task_t *volatile current_task;
task_t *volatile next_task;

static volatile uint32_t tick_count;
static volatile uint32_t idle_count;   /* how often idle woke from WFI */

/* ---- State changes (the only places the lists and the bitmap change) --- */

static void make_ready(task_t *t)
{
    list_insert_tail(&ready[t->priority], &t->node);
    ready_bitmap |= 1u << t->priority;
    t->state = TASK_READY;
}

/* Take t out of its ready list and put it in the delayed list, in wake order.
   The bit goes only when the LAST task of that priority leaves: a bitmap
   cannot count, so ask the list. The walk stops at the first task that wakes
   LATER than t, so t lands after tasks with the same wake tick (they wake in
   the order they blocked). The signed difference keeps the order right across
   the 32-bit wrap. */
static void block_until(task_t *t, uint32_t wake)
{
    list_remove(&t->node);
    if (list_is_empty(&ready[t->priority])) {
        ready_bitmap &= ~(1u << t->priority);
    }

    t->wake_tick = wake;
    t->state = TASK_BLOCKED;

    node_t *pos = delayed.next;
    while (pos != &delayed &&
           (int32_t)(((task_t *)pos->owner)->wake_tick - wake) <= 0) {
        pos = pos->next;
    }
    list_insert_before(pos, &t->node);
}

/* ---- Picking ---------------------------------------------------------- */

/* The first task of the most important non-empty list, moved to the back so
   equals take turns. The bitmap is never 0 (idle is always READY), so the
   count-leading-zeros below is defined. 31 - clz is the index of the top bit. */
static task_t *pick_next(void)
{
    unsigned top = 31u - (unsigned)__builtin_clz(ready_bitmap);
    node_t *head = &ready[top];
    node_t *n = head->next;

    list_remove(n);
    list_insert_tail(head, n);
    return (task_t *)n->owner;
}

/* Choose, and ask for a swap only if the choice is another task. Called from
   SysTick, or from a task inside a critical section. */
static void schedule(void)
{
    task_t *n = pick_next();

    if (n != current_task) {
        next_task = n;
        port_request_swap();
    }
}

/* ---- The tick --------------------------------------------------------- */

/* Wake every task at the front of the delayed list whose time has come, then
   pick. When nothing is due this is one compare. The loop is needed: two
   tasks can share a wake tick, and waking only the front one would leave the
   other a tick late for good. The signed difference makes the compare correct
   across the 32-bit wrap. */
void kernel_tick(void)
{
    tick_count++;
    while (!list_is_empty(&delayed)) {
        task_t *t = (task_t *)delayed.next->owner;

        if ((int32_t)(tick_count - t->wake_tick) < 0) {
            break;                     /* the front is not due, nor is anyone behind it */
        }
        list_remove(&t->node);
        make_ready(t);
    }
    schedule();
}

uint32_t kernel_ticks(void)
{
    return tick_count;
}

/* ---- API -------------------------------------------------------------- */

/* Only records the task. It joins its ready list in kernel_start(), where the
   lists are set up. */
void kernel_task_create(void (*entry)(void), uint8_t priority)
{
    if (task_count >= KERNEL_MAX_TASKS || priority == 0u ||
        priority >= KERNEL_PRIORITIES) {
        for (;;) {                     /* a setup mistake */
        }
    }
    tasks[task_count].sp = port_stack_init(stacks[task_count], STACK_WORDS, entry);
    tasks[task_count].priority = priority;
    tasks[task_count].node.owner = &tasks[task_count];
    task_count++;
}

/* Block the caller, then wait for the swap. The list changes, the state and
   the wake time all happen inside the critical section; the sorted insert
   walks the delayed list there, so the section grows with the number of
   sleepers. schedule() cannot
   pick this task because it is out of its ready list, and the swap it
   requests stays pending until the section ends: BASEPRI masks PendSV too.
   The wait loop is there because that swap might not happen before the very
   next instruction; the task must not run on past its own delay. It leaves
   the loop only after being woken (READY) and run. */
void kernel_delay(uint32_t ms)
{
    if (ms > KERNEL_MAX_DELAY_MS) {
        ms = KERNEL_MAX_DELAY_MS;
    }

    uint32_t m = port_enter_critical();

    block_until(current_task, tick_count + ms);
    schedule();
    port_exit_critical(m);

    while (current_task->state == TASK_BLOCKED) {
    }
}

/* ---- Semaphore -------------------------------------------------------- */

void sem_init(sem_t *s)
{
    s->count = 0u;
    list_init(&s->waiters);
}

/* Take t out of its ready list and put it in s's waiters, most important
   first. The walk stops at the first waiter LESS important than t, so equals
   stay in the order they began to wait. */
static void block_on(task_t *t, sem_t *s)
{
    list_remove(&t->node);
    if (list_is_empty(&ready[t->priority])) {
        ready_bitmap &= ~(1u << t->priority);
    }
    t->state = TASK_WAITING;

    node_t *pos = s->waiters.next;
    while (pos != &s->waiters &&
           ((task_t *)pos->owner)->priority >= t->priority) {
        pos = pos->next;
    }
    list_insert_before(pos, &t->node);
}

/* Same shape as kernel_delay: change lists and state inside the critical
   section, then wait for the swap. The wait loop leaves only after a give has
   made the task READY and it has been run again. */
void sem_take(sem_t *s)
{
    uint32_t m = port_enter_critical();

    if (s->count != 0u) {
        s->count = 0u;
        port_exit_critical(m);
        return;
    }
    block_on(current_task, s);
    schedule();
    port_exit_critical(m);

    while (current_task->state == TASK_WAITING) {
    }
}

void sem_give(sem_t *s)
{
    uint32_t m = port_enter_critical();

    if (list_is_empty(&s->waiters)) {
        s->count = 1u;                 /* nobody waiting: keep it (a second give merges) */
    } else {
        task_t *t = (task_t *)s->waiters.next->owner;

        list_remove(&t->node);
        make_ready(t);                 /* the give is used up: count stays 0 */
        schedule();                    /* a woken task that outranks us runs at once */
    }
    port_exit_critical(m);
}

uint32_t kernel_enter_critical(void)
{
    return port_enter_critical();
}

void kernel_exit_critical(uint32_t saved)
{
    port_exit_critical(saved);
}

/* ---- Idle and start --------------------------------------------------- */

/* Runs when nothing else can. WFI sleeps the core until an interrupt (the
   next tick at the latest), so a waiting system does not burn the CPU. */
static void idle_entry(void)
{
    for (;;) {
        idle_count = idle_count + 1u;
        __WFI();
    }
}

void kernel_start(void)
{
    for (unsigned p = 0u; p < KERNEL_PRIORITIES; p++) {
        list_init(&ready[p]);
    }
    ready_bitmap = 0u;
    list_init(&delayed);

    idle_task.sp = port_stack_init(idle_stack, STACK_WORDS, idle_entry);
    idle_task.priority = 0u;
    idle_task.node.owner = &idle_task;
    make_ready(&idle_task);

    for (unsigned i = 0u; i < task_count; i++) {
        make_ready(&tasks[i]);
    }

    task_t *first = pick_next();
    current_task = first;
    next_task = first;
    port_start(first->sp);
}
