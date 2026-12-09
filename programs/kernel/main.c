#include "stm32f4xx.h"
#include "kernel.h"
#include "kernel_mutex.h"

/*
 * Step 9c part 2: transitive priority inheritance chain (H -> m1 -> L1 -> m2 -> L2).
 *
 * Repeating 500 ms schedule with four tasks:
 *   L2 (prio 1) wakes at +0 ms, locks m2, does 60 ms of busy work, unlocks m2.
 *   L1 (prio 2) wakes at +10 ms, locks m1, then blocks on m2 (boosting L2: 1 -> 2).
 *               Once it gets m2, does 10 ms of busy work, unlocks m2, unlocks m1.
 *   H  (prio 4) wakes at +20 ms, blocks on m1. That must boost L1 (2 -> 4),
 *               re-sort L1 in m2.waiters, AND propagate to L2 (2 -> 4).
 *   M  (prio 3) wakes at +30 ms, does 200 ms of unrelated busy work (never
 *               touches m1 or m2).
 *
 * Without chains: L2 stays at prio 2, so M (prio 3) preempts L2 for 200 ms and
 * H waits ~250 ms (`m_during_h == m_runs`).
 * With chains: L2 inherits prio 4 through L1, so M cannot preempt L2 or L1.
 * L2 finishes at ~60 ms, L1 finishes at ~70 ms, H gets m1 at ~70 ms
 * (`h_wait_ms ≈ 50 ms`, `m_during_h == 0`), and M runs afterwards.
 */

#define PERIOD_MS     500u
#define LOOPS_PER_MS  4000u
#define SYSCLK_HZ     16000000u
#define STACK_WORDS   128u

static uint32_t stack_l2[STACK_WORDS] __attribute__((aligned(32)));
static uint32_t stack_l1[STACK_WORDS] __attribute__((aligned(32)));
static uint32_t stack_m[STACK_WORDS]  __attribute__((aligned(32)));
static uint32_t stack_h[STACK_WORDS]  __attribute__((aligned(32)));

static mutex_t m1, m2;
static kernel_task_t *task_l2, *task_l1, *task_m, *task_h;

static volatile uint32_t l2_runs, l1_runs, m_runs, h_runs;
static volatile uint32_t h_waiting;
static volatile uint32_t m_during_h;
static volatile uint32_t h_wait_ms, h_wait_max;
static volatile uint32_t free_l2, free_l1, free_m, free_h;
static volatile uint32_t cpu_load_pm, switch_hook_cyc, idle_snap;

static void led_init(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    GPIOA->MODER &= ~GPIO_MODER_MODER5;
    GPIOA->MODER |= GPIO_MODER_MODER5_0;
    GPIOA->OTYPER &= ~GPIO_OTYPER_OT5;
    GPIOA->OSPEEDR &= ~GPIO_OSPEEDR_OSPEED5;
    GPIOA->PUPDR &= ~GPIO_PUPDR_PUPD5;
}

static void busy_ms(uint32_t ms)
{
    uint32_t n = ms * LOOPS_PER_MS;

    while (n-- != 0u) {
        __asm volatile ("nop");
    }
}

static void delay_until(uint32_t target)
{
    int32_t rem = (int32_t)(target - kernel_ticks());

    if (rem > 0) {
        kernel_delay((uint32_t)rem);
    }
}

static void entry_l2(void)
{
    uint32_t next = 0u;

    for (;;) {
        (void)mutex_lock(&m2, KERNEL_WAIT_FOREVER);
        busy_ms(60u);
        mutex_unlock(&m2);
        l2_runs = l2_runs + 1u;

        next = next + PERIOD_MS;
        delay_until(next);
    }
}

static void entry_l1(void)
{
    uint32_t next = 10u;

    for (;;) {
        delay_until(next);
        (void)mutex_lock(&m1, KERNEL_WAIT_FOREVER);
        (void)mutex_lock(&m2, KERNEL_WAIT_FOREVER);
        busy_ms(10u);
        mutex_unlock(&m2);
        mutex_unlock(&m1);
        l1_runs = l1_runs + 1u;

        next = next + PERIOD_MS;
    }
}

static void entry_m(void)
{
    uint32_t next = 30u;

    for (;;) {
        delay_until(next);
        if (h_waiting != 0u) {
            m_during_h = m_during_h + 1u;
        }
        busy_ms(200u);
        m_runs = m_runs + 1u;

        next = next + PERIOD_MS;
    }
}

static void entry_h(void)
{
    uint32_t next = 20u;

    for (;;) {
        delay_until(next);

        uint32_t t0 = kernel_ticks();
        h_waiting = 1u;
        (void)mutex_lock(&m1, KERNEL_WAIT_FOREVER);
        h_waiting = 0u;

        uint32_t wait = kernel_ticks() - t0;
        h_wait_ms = wait;
        if (wait > h_wait_max) {
            h_wait_max = wait;
        }

        mutex_unlock(&m1);
        GPIOA->ODR ^= GPIO_ODR_OD5;
        h_runs = h_runs + 1u;

        free_l2 = kernel_stack_free(task_l2);
        free_l1 = kernel_stack_free(task_l1);
        free_m  = kernel_stack_free(task_m);
        free_h  = kernel_stack_free(task_h);
        cpu_load_pm = kernel_cpu_load_permille();
        switch_hook_cyc  = kernel_switch_hook_cycles();
        idle_snap   = kernel_idle_count();

        next = next + PERIOD_MS;
    }
}

int main(void)
{
    led_init();
    mutex_init(&m1);
    mutex_init(&m2);
    task_l2 = kernel_task_create("L2", entry_l2, 1u, stack_l2, STACK_WORDS);
    task_l1 = kernel_task_create("L1", entry_l1, 2u, stack_l1, STACK_WORDS);
    task_m  = kernel_task_create("M",  entry_m,  3u, stack_m,  STACK_WORDS);
    task_h  = kernel_task_create("H",  entry_h,  4u, stack_h,  STACK_WORDS);
    kernel_start(SYSCLK_HZ);            /* does not return */
}
