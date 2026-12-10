#include <stddef.h>
#include "internal.h"
#include "list.h"
#include "port.h"

/*
 * The scheduler: which task runs. How to switch to it is in port_cm4.c.
 *
 * Every READY task is in the ready list of its priority, and bit p of
 * ready_bitmap is set exactly while list p is not empty. Tasks with a wake
 * time are in the delayed list, soonest first. A task waiting for an event
 * with a timeout is in two lists, so whatever ends the wait must take it out
 * of both: sched_wake() is the one place that does.
 *
 * All of this changes only inside a critical section or in the tick. The two
 * cannot overlap, so a half-done change is never seen.
 */

baton_task_t *volatile current_task;
baton_task_t *volatile next_task;

static baton_node_t ready[BATON_PRIORITIES];
static uint32_t ready_bitmap;
static baton_node_t delayed;
static volatile uint32_t tick_count;

/* Lets Baton link without mutex.c. */
__attribute__((weak)) void mutex_on_timeout(baton_task_t *t)
{
    (void)t;
}

void sched_init(void)
{
    for (unsigned p = 0u; p < BATON_PRIORITIES; p++) {
        list_init(&ready[p]);
    }
    ready_bitmap = 0u;
    list_init(&delayed);
}

/* A handler runs on top of the task it interrupted, so a wait there would
   block that innocent task. */
void sched_require_task(void)
{
    if (port_in_handler() != 0u) {
        baton_panic("blocking call in handler");
    }
}

/* ---- The ready and delayed lists --------------------------------------- */

void sched_make_ready(baton_task_t *t)
{
    list_insert_tail(&ready[t->priority], &t->node);
    ready_bitmap |= 1u << t->priority;
    t->state = TASK_READY;
}

static void leave_ready(baton_task_t *t)
{
    list_remove(&t->node);
    if (list_is_empty(&ready[t->priority])) {
        ready_bitmap &= ~(1u << t->priority);
    }
}

/* Insert in wake order, after tasks with the same wake tick. The signed
   difference keeps the order right when the tick wraps. */
static void delay_add(baton_task_t *t, uint32_t ms)
{
    if (ms > BATON_MAX_DELAY_MS) {
        ms = BATON_MAX_DELAY_MS;
    }
    t->wake_tick = tick_count + ms;

    baton_node_t *pos = delayed.next;

    while (pos != &delayed &&
           (int32_t)(task_of(pos)->wake_tick - t->wake_tick) <= 0) {
        pos = pos->next;
    }
    list_insert_before(pos, &t->node);
}

/* ---- Picking ----------------------------------------------------------- */

/* The first task of the most important non-empty list, moved to the back so
   equals take turns. Idle is always ready, so the bitmap is never 0 (clz of 0
   is undefined). */
static baton_task_t *pick_next(void)
{
    unsigned top = 31u - (unsigned)__builtin_clz(ready_bitmap);
    baton_node_t *n = ready[top].next;

    list_remove(n);
    list_insert_tail(&ready[top], n);
    return task_of(n);
}

baton_task_t *sched_first(void)
{
    baton_task_t *t = pick_next();

    current_task = t;
    next_task = t;
    return t;
}

void sched_reschedule(void)
{
    baton_task_t *t = pick_next();

    if (t != current_task) {
        next_task = t;
        port_request_swap();
    }
}

/* ---- Waiting and waking ------------------------------------------------ */

/* Most important first, equals in arrival order. */
static void event_insert(baton_node_t *list, baton_task_t *t)
{
    baton_node_t *pos = list->next;

    while (pos != list && task_of(pos)->priority >= t->priority) {
        pos = pos->next;
    }
    list_insert_before(pos, &t->event_node);
}

void sched_wait_on(baton_node_t *list, uint32_t ms)
{
    baton_task_t *t = current_task;

    leave_ready(t);
    t->state = TASK_WAITING;
    t->timed_out = 0u;
    t->waiting_list = list;
    if (list != NULL) {
        event_insert(list, t);
    }
    if (ms != BATON_WAIT_FOREVER) {
        t->timed = 1u;
        delay_add(t, ms);
    }
    sched_reschedule();
}

/* The swap may land a few instructions after the critical section ends, so
   the task must not run on until it has really been woken. */
baton_result_t sched_wait_end(void)
{
    while (current_task->state == TASK_WAITING) {
    }
    return current_task->timed_out != 0u ? BATON_TIMEOUT : BATON_OK;
}

void sched_wake(baton_task_t *t)
{
    if (t->waiting_list != NULL) {
        list_remove(&t->event_node);
        t->waiting_list = NULL;
    }
    if (t->timed != 0u) {
        list_remove(&t->node);
        t->timed = 0u;
    }
    t->notify_waiting = 0u;
    sched_make_ready(t);
}

baton_task_t *sched_wake_first(baton_node_t *list)
{
    baton_task_t *t = task_of(list->next);

    sched_wake(t);
    return t;
}

void sched_set_priority(baton_task_t *t, uint8_t priority)
{
    if (t->priority == priority) {
        return;
    }
    if (t->state == TASK_READY) {
        leave_ready(t);
        t->priority = priority;
        sched_make_ready(t);
    } else if (t->waiting_list != NULL) {
        list_remove(&t->event_node);
        t->priority = priority;
        event_insert(t->waiting_list, t);
    } else {
        t->priority = priority;
    }
}

/* ---- The tick ---------------------------------------------------------- */

/* Wake every task that is due. The list is in wake order, so the walk stops at
   the first one that is not. */
void sched_tick(void)
{
    tick_count = tick_count + 1u;
    stats_tick();

    while (!list_is_empty(&delayed)) {
        baton_task_t *t = task_of(delayed.next);

        if ((int32_t)(tick_count - t->wake_tick) < 0) {
            break;
        }
        if (t->timed != 0u) {
            t->timed_out = 1u;
            sched_wake(t);
            if (t->waiting_mutex != NULL) {
                mutex_on_timeout(t);
            }
        } else {
            list_remove(&t->node);
            sched_make_ready(t);
        }
    }
    sched_reschedule();
}

/* ---- API --------------------------------------------------------------- */

uint32_t baton_ticks(void)
{
    return tick_count;
}

void baton_delay(uint32_t ms)
{
    sched_require_task();

    uint32_t m = port_enter_critical();

    leave_ready(current_task);
    current_task->state = TASK_BLOCKED;
    delay_add(current_task, ms);
    sched_reschedule();
    port_exit_critical(m);

    while (current_task->state == TASK_BLOCKED) {  /* as in sched_wait_end() */
    }
}

uint32_t baton_enter_critical(void)
{
    return port_enter_critical();
}

void baton_exit_critical(uint32_t saved)
{
    port_exit_critical(saved);
}
