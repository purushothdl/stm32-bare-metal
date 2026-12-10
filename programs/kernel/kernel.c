#include <stddef.h>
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
 * wake time, soonest first. A WAITING task sits in the waiters list of the
 * semaphore, queue or mutex it waits on, through its event node; one waiting
 * for a notification is in no waiters list, only flagged (notify_waiting). With
 * a timeout it ALSO sits in the delayed list, through its state node, and
 * whichever ends the wait first (an event or the tick) must take it out of the
 * other list. A READY or BLOCKED task is in exactly one list, the state node
 * serving both. This file owns the ready lists, the bitmap and the delayed
 * list; the other files change them only through the sched_* functions
 * (kernel_private.h). Every tick (1 ms) kernel_tick() wakes the tasks at the front
 * of the delayed list whose time has come (all of them, a tick can wake
 * several) and picks the most important READY task: the top bit of the
 * bitmap names its priority, the first node of that list is the task. A woken
 * task that outranks the running one takes the CPU at once. Equal tasks take
 * turns because a picked task goes to the back of its list. The idle task is
 * alone at priority 0 and runs only when nothing else is ready.
 *
 * Who changes a task's state and lists (one writer at a time):
 *   - the task itself blocks, inside a critical section (kernel_delay, or a
 *     wait on a semaphore, queue, mutex or notification)
 *   - kernel_tick wakes it, in the SysTick handler (its time is up), or a
 *     give, send, receive, unlock or notify does, inside a critical section
 *   - PendSV changes no state: it only swaps stacks
 * SysTick cannot run during a critical section, so a half-done change (a task
 * out of its list but not yet BLOCKED) is never seen.
 */

#define IDLE_STACK_WORDS  64u          /* 256 bytes for idle_entry() */
#define STACK_CANARY      0xA5A5A5A5u  /* initial fill for high-water mark & overflow check */
#define STACK_GUARD_WORDS 8u           /* 32-byte MPU guard + canary words at stack_base */

/* 32-byte aligned: required for the 32-byte MPU stack guard at stack[0..7]. */
static uint32_t idle_stack[IDLE_STACK_WORDS] __attribute__((aligned(32)));

static task_t   tasks[KERNEL_MAX_TASKS];
static task_t   idle_task;
static unsigned task_count;

static node_t   ready[KERNEL_PRIORITIES];  /* one list per priority */
static uint32_t ready_bitmap;              /* bit p set = ready[p] not empty */
static node_t   delayed;                   /* BLOCKED tasks, soonest wake first */

task_t *volatile current_task;
task_t *volatile next_task;

static volatile uint32_t tick_count;
static volatile uint32_t idle_count;   /* sleeps in idle that a tick ended */
static uint32_t sysclk_cycles_per_ms;
static uint32_t last_switch_stamp;
static uint32_t busy_cyc;
static uint32_t window_ticks;
static volatile uint32_t cpu_load_permille __attribute__((used));
static volatile uint32_t switch_hook_cycles __attribute__((used));
static volatile const char *panic_reason __attribute__((used));
static task_t *volatile panic_task __attribute__((used));

/* Weak fallback so kernel.c links even when kernel_mutex.c is not compiled in. */
__attribute__((weak)) void mutex_on_timeout(task_t *t)
{
    (void)t;
}

__attribute__((weak, noreturn)) void kernel_panic(const char *reason)
{
    (void)port_enter_critical();
    panic_reason = reason;
    panic_task = current_task;
    for (;;) {
    }
}

/* ---- Misuse check ----------------------------------------------------- */

/* A handler runs on top of whichever task it interrupted, so a blocking call
   there would block that innocent task. */
void sched_require_task(void)
{
    if (port_in_handler() != 0u) {
        kernel_panic("blocking call in handler");
    }
}

/* ---- State changes (the only places the lists and the bitmap change) --- */

/* The interface the other kernel files use; see kernel_private.h.
   Callers hold the critical section, or are the tick. */

void sched_make_ready(task_t *t)
{
    list_insert_tail(&ready[t->priority], &t->node);
    ready_bitmap |= 1u << t->priority;
    t->state = TASK_READY;
}

/* Take t out of its ready list. The bit goes only when the LAST task of that
   priority leaves: a bitmap cannot count, so ask the list. */
void sched_leave_ready(task_t *t)
{
    list_remove(&t->node);
    if (list_is_empty(&ready[t->priority])) {
        ready_bitmap &= ~(1u << t->priority);
    }
}

/* Put t in the delayed list, in wake order. The walk stops at the first task
   that wakes LATER than t, so t lands after tasks with the same wake tick
   (they wake in the order they were added). The signed difference keeps the
   order right across the 32-bit wrap. */
void sched_delay_add(task_t *t, uint32_t ms)
{
    uint32_t wake = tick_count + ms;

    t->wake_tick = wake;

    node_t *pos = delayed.next;
    while (pos != &delayed &&
           (int32_t)(((task_t *)pos->owner)->wake_tick - wake) <= 0) {
        pos = pos->next;
    }
    list_insert_before(pos, &t->node);
}

void sched_delay_remove(task_t *t)
{
    list_remove(&t->node);
}

/* ---- Waiting on an event (the semaphore, the queue and the mutex) ----- */

/* Insert t into an event wait list, most important first (equals in arrival
   order). Used by sched_wait_on() and by sched_set_priority() when a waiting
   task's effective priority changes. */
static void event_list_insert(node_t *list, task_t *t)
{
    node_t *pos = list->next;

    while (pos != list && ((task_t *)pos->owner)->priority >= t->priority) {
        pos = pos->next;
    }
    list_insert_before(pos, &t->event_node);
}

/* The running task waits on `list`, an event list. It goes in through its
   event node, most important first; the walk stops at the first waiter LESS
   important than it, so equals stay in the order they began to wait. With a
   timeout it is also in the delayed list. Then the pick runs: the task is out
   of its ready list, so it cannot be chosen, and the swap it asks for stays
   pending until the caller's critical section ends. */
void sched_wait_on(node_t *list, uint32_t ms)
{
    task_t *t = current_task;

    sched_leave_ready(t);
    t->state = TASK_WAITING;
    t->timed_out = 0u;
    t->waiting_list = list;
    event_list_insert(list, t);

    if (ms != KERNEL_WAIT_FOREVER) {
        if (ms > KERNEL_MAX_DELAY_MS) {
            ms = KERNEL_MAX_DELAY_MS;
        }
        t->timed = 1u;
        sched_delay_add(t, ms);
    }
    sched_reschedule();
}

/* End the wait of the first task on `list` (not empty): out of the list, out
   of the delayed list if it waits with a timeout, READY. The caller runs
   sched_reschedule() when it is done waking. */
task_t *sched_wake_first(node_t *list)
{
    task_t *t = (task_t *)list->next->owner;

    list_remove(&t->event_node);
    t->waiting_list = NULL;
    if (t->timed) {
        sched_delay_remove(t);         /* its timeout must not wake it a second time */
        t->timed = 0u;
    }
    sched_make_ready(t);
    return t;
}

/* The wait loop, after the critical section: stay until a wake has made the
   task READY and it has run again (the swap might not happen before the next
   instruction). Returns 1 if the tick ended the wait, 0 if an event did. */
uint8_t sched_wait_end(void)
{
    while (current_task->state == TASK_WAITING) {
    }
    return current_task->timed_out;
}

/* Change t's effective priority. If READY, move it between ready lists so the
   bitmap stays exact. If WAITING in an event list, re-sort it so the front of
   that wait list stays the most important waiter. */
void sched_set_priority(task_t *t, uint8_t new_priority)
{
    if (t->priority == new_priority) {
        return;
    }
    if (t->state == TASK_READY) {
        sched_leave_ready(t);
        t->priority = new_priority;
        sched_make_ready(t);
    } else if (t->state == TASK_WAITING && t->waiting_list != NULL) {
        list_remove(&t->event_node);
        t->priority = new_priority;
        event_list_insert(t->waiting_list, t);
    } else {
        t->priority = new_priority;
    }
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
   SysTick, or from a task or interrupt handler inside the kernel's level. */
void sched_reschedule(void)
{
    task_t *n = pick_next();

    if (n != current_task) {
        next_task = n;
        port_request_swap();
    }
}

/* ---- The tick --------------------------------------------------------- */

/* Charge the CPU cycles since the last call to the running task (idle's time is
   not counted as busy). */
static void account_cycles(uint32_t now)
{
    uint32_t delta = now - last_switch_stamp;

    last_switch_stamp = now;
    if (current_task != &idle_task) {
        current_task->cycles += delta;
        busy_cyc += delta;
    }
}

void kernel_account_switch(uint32_t now_cycles, uint32_t switch_cycles)
{
    account_cycles(now_cycles);
    switch_hook_cycles = switch_cycles;
}

/* Wake every task at the front of the delayed list whose time has come, then
   pick. When nothing is due this is one compare. The loop is needed: two
   tasks can share a wake tick, and waking only the front one would leave the
   other a tick late for good. The signed difference makes the compare correct
   across the 32-bit wrap.
   A task waiting on an event with a timeout is in the delayed list too:
   when its time comes first, it must also leave the waiters list, or a later
   give would find it there and wake a task that is not waiting. It is marked
   timed out, so its wait can say so. A task waiting for a notification is in
   no waiters list; only its notify_waiting flag is cleared.
   Once a second it also closes the CPU load window. */
void kernel_tick(void)
{
    tick_count++;
    window_ticks++;
    if (window_ticks >= KERNEL_TICK_HZ) {
        account_cycles(port_cycles());
        if (sysclk_cycles_per_ms != 0u) {
            cpu_load_permille = busy_cyc / sysclk_cycles_per_ms;
        }
        for (unsigned i = 0u; i < task_count; i++) {
            tasks[i].last_cycles = tasks[i].cycles;
            tasks[i].cycles = 0u;
        }
        busy_cyc = 0u;
        window_ticks = 0u;
    }
    while (!list_is_empty(&delayed)) {
        task_t *t = (task_t *)delayed.next->owner;

        if ((int32_t)(tick_count - t->wake_tick) < 0) {
            break;                     /* the front is not due, nor is anyone behind it */
        }
        list_remove(&t->node);
        if (t->timed) {
            if (t->waiting_list != NULL) {
                list_remove(&t->event_node);
                t->waiting_list = NULL;
            }
            t->notify_waiting = 0u;
            t->timed = 0u;
            t->timed_out = 1u;
            if (t->waiting_mutex != NULL) {
                mutex_on_timeout(t);
            }
        }
        sched_make_ready(t);
    }
    sched_reschedule();
}

uint32_t kernel_ticks(void)
{
    return tick_count;
}

uint32_t kernel_cpu_load_permille(void)
{
    return cpu_load_permille;
}

uint32_t kernel_task_load_permille(const kernel_task_t *task)
{
    const task_t *t = (task != NULL) ? task : current_task;

    if (sysclk_cycles_per_ms == 0u) {
        return 0u;
    }
    return t->last_cycles / sysclk_cycles_per_ms;
}

uint32_t kernel_switch_hook_cycles(void)
{
    return switch_hook_cycles;
}

uint32_t kernel_idle_count(void)
{
    return idle_count;
}

/* ---- API -------------------------------------------------------------- */

static void stack_paint(uint32_t *stack, uint32_t words)
{
    for (uint32_t i = 0u; i < words; i++) {
        stack[i] = STACK_CANARY;
    }
}

void kernel_check_stack(void)
{
    const task_t *t = current_task;

    if (t->sp <= t->stack_base + STACK_GUARD_WORDS) {
        kernel_panic("stack overflow");
    }
    for (uint32_t i = 0u; i < STACK_GUARD_WORDS; i++) {
        if (t->stack_base[i] != STACK_CANARY) {
            kernel_panic("stack overflow");
        }
    }
}

uint32_t kernel_stack_free(const kernel_task_t *task)
{
    const task_t *t = (task != NULL) ? task : current_task;
    uint32_t idx = STACK_GUARD_WORDS;

    /* Scan above the 32-byte MPU guard so reading never hits Region 0. */
    while (idx < t->stack_words && t->stack_base[idx] == STACK_CANARY) {
        idx++;
    }
    return idx - STACK_GUARD_WORDS;
}

/* Only records the task. It joins its ready list in kernel_start(), where the
   lists are set up. */
kernel_task_t *kernel_task_create(const char *name, void (*entry)(void),
                                  uint8_t priority, uint32_t *stack,
                                  uint32_t stack_words)
{
    if (current_task != NULL) {        /* set by kernel_start() */
        kernel_panic("task created after start");
    }
    if (task_count >= KERNEL_MAX_TASKS) {
        kernel_panic("max tasks");
    }
    if (entry == NULL) {
        kernel_panic("null entry");
    }
    if (priority == 0u || priority >= KERNEL_PRIORITIES) {
        kernel_panic("bad priority");
    }
    if (stack == NULL || stack_words < KERNEL_MIN_STACK_WORDS ||
        ((uintptr_t)stack & 31u) != 0u || (stack_words & 1u) != 0u) {
        kernel_panic("bad stack");
    }

    task_t *t = &tasks[task_count];

    stack_paint(stack, stack_words);
    t->sp = port_stack_init(stack, stack_words, entry);
    t->name = (name != NULL) ? name : "";
    t->stack_base = stack;
    t->stack_words = stack_words;
    t->cycles = 0u;
    t->last_cycles = 0u;
    t->priority = priority;
    t->base_priority = priority;
    t->node.owner = t;
    t->event_node.owner = t;
    list_init(&t->owned_mutexes);
    t->waiting_list = NULL;
    t->waiting_mutex = NULL;
    t->notify_waiting = 0u;
    t->notify_bits = 0u;
    task_count++;
    return t;
}

/* Block the caller, then wait for the swap. The list changes, the state and
   the wake time all happen inside the critical section; the sorted insert
   walks the delayed list there, so the section grows with the number of
   sleepers. sched_reschedule() cannot pick this task because it is out of
   its ready list, and the swap it requests stays pending until the section
   ends: BASEPRI masks PendSV too.
   The wait loop is there because that swap might not happen before the very
   next instruction; the task must not run on past its own delay. It leaves
   the loop only after being woken (READY) and run. */
void kernel_delay(uint32_t ms)
{
    sched_require_task();
    if (ms > KERNEL_MAX_DELAY_MS) {
        ms = KERNEL_MAX_DELAY_MS;
    }

    uint32_t m = port_enter_critical();

    sched_leave_ready(current_task);
    current_task->state = TASK_BLOCKED;
    sched_delay_add(current_task, ms);
    sched_reschedule();
    port_exit_critical(m);

    while (current_task->state == TASK_BLOCKED) {
    }
}

uint32_t kernel_enter_critical(void)
{
    return port_enter_critical();
}

void kernel_exit_critical(uint32_t saved)
{
    port_exit_critical(saved);
}

void kernel_notify(kernel_task_t *task, uint32_t bits)
{
    if (task == NULL || task == &idle_task) {
        kernel_panic("bad notify task");
    }
    if (bits == 0u) {
        return;
    }

    uint32_t m = port_enter_critical();

    task->notify_bits |= bits;
    if (task->notify_waiting != 0u) {
        task->notify_waiting = 0u;
        if (task->timed != 0u) {
            sched_delay_remove(task);
            task->timed = 0u;
        }
        sched_make_ready(task);
        sched_reschedule();
    }
    port_exit_critical(m);
}

uint32_t kernel_notify_wait(uint32_t ms)
{
    sched_require_task();

    uint32_t m = port_enter_critical();
    uint32_t bits = current_task->notify_bits;

    if (bits != 0u) {
        current_task->notify_bits = 0u;
        port_exit_critical(m);
        return bits;
    }
    if (ms == 0u) {
        port_exit_critical(m);
        return 0u;
    }

    sched_leave_ready(current_task);
    current_task->state = TASK_WAITING;
    current_task->timed_out = 0u;
    current_task->notify_waiting = 1u;
    if (ms != KERNEL_WAIT_FOREVER) {
        if (ms > KERNEL_MAX_DELAY_MS) {
            ms = KERNEL_MAX_DELAY_MS;
        }
        current_task->timed = 1u;
        sched_delay_add(current_task, ms);
    }
    sched_reschedule();
    port_exit_critical(m);

    while (current_task->state == TASK_WAITING) {
    }

    m = port_enter_critical();
    bits = current_task->notify_bits;
    current_task->notify_bits = 0u;
    port_exit_critical(m);
    return bits;
}

/* ---- Idle and start --------------------------------------------------- */

/* Runs when nothing else can. WFI sleeps the core until an interrupt (the
   next tick at the latest), so a waiting system does not burn the CPU.
   idle_count counts sleeps that a tick ended. A debug halt also ends WFI
   (PM0214 3.11.12) without a tick, so a plain count rose by one for every
   halt of the debugger; comparing tick_count before and after leaves those out. */
static void idle_entry(void)
{
    for (;;) {
        uint32_t before = tick_count;

        port_idle();
        if (tick_count != before) {
            idle_count = idle_count + 1u;
        }
    }
}

void kernel_start(uint32_t sysclk_hz)
{
    for (unsigned p = 0u; p < KERNEL_PRIORITIES; p++) {
        list_init(&ready[p]);
    }
    ready_bitmap = 0u;
    list_init(&delayed);

    stack_paint(idle_stack, IDLE_STACK_WORDS);
    idle_task.sp = port_stack_init(idle_stack, IDLE_STACK_WORDS, idle_entry);
    idle_task.name = "idle";
    idle_task.stack_base = idle_stack;
    idle_task.stack_words = IDLE_STACK_WORDS;
    idle_task.priority = 0u;
    idle_task.base_priority = 0u;
    idle_task.node.owner = &idle_task;
    idle_task.event_node.owner = &idle_task;
    list_init(&idle_task.owned_mutexes);
    idle_task.waiting_list = NULL;
    idle_task.waiting_mutex = NULL;
    idle_task.notify_waiting = 0u;
    idle_task.notify_bits = 0u;
    sched_make_ready(&idle_task);

    for (unsigned i = 0u; i < task_count; i++) {
        sched_make_ready(&tasks[i]);
    }

    task_t *first = pick_next();
    current_task = first;
    next_task = first;
    sysclk_cycles_per_ms = sysclk_hz / KERNEL_TICK_HZ;
    last_switch_stamp = 0u;
    port_start(first->sp, sysclk_hz);
}
