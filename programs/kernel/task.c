#include <stddef.h>
#include "internal.h"
#include "list.h"
#include "port.h"

/*
 * Tasks: creating them, starting them, checking their stacks, and the idle
 * task. Also the panic that a broken rule ends in.
 */

#define IDLE_STACK_WORDS 64u

/* A new stack is filled with STACK_FILL. The words still holding it were never
   used, and if any of the lowest STACK_GUARD_WORDS (the MPU guard) changed,
   the stack overflowed. */
#define STACK_FILL        0xA5A5A5A5u
#define STACK_GUARD_WORDS 8u

baton_task_t task_table[BATON_MAX_TASKS];
unsigned task_count;

static baton_task_t idle_task;
static uint32_t idle_stack[IDLE_STACK_WORDS] __attribute__((aligned(32)));
static volatile uint32_t idle_count;

/* For the debugger. */
static volatile const char *panic_reason __attribute__((used));
static baton_task_t *volatile panic_task __attribute__((used));

/* ---- Panic ------------------------------------------------------------- */

__attribute__((weak, noreturn)) void baton_panic(const char *reason)
{
    (void)port_enter_critical();
    panic_reason = reason;
    panic_task = current_task;
    for (;;) {
    }
}

/* ---- Stacks ------------------------------------------------------------ */

void task_check_stack(void)
{
    const baton_task_t *t = current_task;

    if (t->sp <= t->stack_base + STACK_GUARD_WORDS) {
        baton_panic("stack overflow");
    }
    for (uint32_t i = 0u; i < STACK_GUARD_WORDS; i++) {
        if (t->stack_base[i] != STACK_FILL) {
            baton_panic("stack overflow");
        }
    }
}

uint32_t baton_stack_free(const baton_task_t *task)
{
    const baton_task_t *t = (task != NULL) ? task : current_task;
    uint32_t i = STACK_GUARD_WORDS;     /* reading the guard itself would fault */

    while (i < t->stack_words && t->stack_base[i] == STACK_FILL) {
        i++;
    }
    return i - STACK_GUARD_WORDS;
}

/* ---- Creating ---------------------------------------------------------- */

static void task_setup(baton_task_t *t, const char *name, void (*entry)(void),
                       uint8_t priority, uint32_t *stack, uint32_t stack_words)
{
    for (uint32_t i = 0u; i < stack_words; i++) {
        stack[i] = STACK_FILL;
    }
    t->sp = port_stack_init(stack, stack_words, entry);
    t->name = (name != NULL) ? name : "";
    t->stack_base = stack;
    t->stack_words = stack_words;
    t->priority = priority;
    t->base_priority = priority;
    t->node.owner = t;
    t->event_node.owner = t;
    list_init(&t->owned_mutexes);
    /* every other field starts at 0: the records are in .bss */
}

/* The task joins its ready list in baton_start(). */
baton_task_t *baton_task_create(const char *name, void (*entry)(void),
                                uint8_t priority, uint32_t *stack,
                                uint32_t stack_words)
{
    if (current_task != NULL) {         /* set by baton_start() */
        baton_panic("task created after start");
    }
    if (task_count >= BATON_MAX_TASKS) {
        baton_panic("max tasks");
    }
    if (entry == NULL) {
        baton_panic("null entry");
    }
    if (priority == 0u || priority >= BATON_PRIORITIES) {
        baton_panic("bad priority");
    }
    if (stack == NULL || stack_words < BATON_MIN_STACK_WORDS ||
        ((uintptr_t)stack & 31u) != 0u || (stack_words & 1u) != 0u) {
        baton_panic("bad stack");
    }

    baton_task_t *t = &task_table[task_count];

    task_setup(t, name, entry, priority, stack, stack_words);
    task_count++;
    return t;
}

/* ---- Idle and start ---------------------------------------------------- */

/* Sleep until an interrupt. Only sleeps that a tick ended are counted: a
   debugger halt ends WFI too (PM0214 3.11.12). */
static void idle_entry(void)
{
    for (;;) {
        uint32_t before = baton_ticks();

        port_idle();
        if (baton_ticks() != before) {
            idle_count = idle_count + 1u;
        }
    }
}

uint32_t baton_idle_count(void)
{
    return idle_count;
}

void baton_start(uint32_t sysclk_hz)
{
    sched_init();

    task_setup(&idle_task, "idle", idle_entry, 0u, idle_stack, IDLE_STACK_WORDS);
    sched_make_ready(&idle_task);
    for (unsigned i = 0u; i < task_count; i++) {
        sched_make_ready(&task_table[i]);
    }

    stats_start(sysclk_hz);
    port_start(sched_first()->sp, sysclk_hz);
}
