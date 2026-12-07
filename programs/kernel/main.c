#include "stm32f4xx.h"
#include "kernel.h"
#include "kernel_mutex.h"

/*
 * Step 9b: mutex WITH priority inheritance — same L, M, H schedule as 9a.
 *
 * Three tasks on a 500 ms repeating schedule:
 *   L (priority 1) wakes at +0 ms, locks `mtx`, does ~50 ms of CPU work,
 *                  unlocks `mtx`.
 *   H (priority 3) wakes at +20 ms, locks `mtx`, measures how long it waited
 *                  (`h_wait_ms`), unlocks `mtx`, toggles the LED.
 *   M (priority 2) wakes at +40 ms, does ~200 ms of unrelated CPU work (never
 *                  touches `mtx`).
 *
 * With priority inheritance: when H blocks at +20 ms, L inherits priority 3.
 * When M wakes at +40 ms, it cannot preempt L, so L finishes at ~50 ms, drops
 * back to priority 1, and hands `mtx` to H. H waits only ~30 ms and M runs
 * after H finishes (`m_during_h == 0`).
 */

#define PERIOD_MS     500u
#define L_WORK_MS     50u
#define H_OFFSET_MS   20u
#define M_OFFSET_MS   40u
#define M_WORK_MS     200u

/* At 16 MHz (-O2), the nop loop takes ~4 cycles per iteration -> ~4000/ms.
   Unlike kernel_ticks(), this counts actual CPU work done by this task, so
   being preempted pauses its progress. */
#define LOOPS_PER_MS  4000u

static mutex_t mtx;

static volatile uint32_t l_runs, m_runs, h_runs;
static volatile uint32_t h_waiting;
static volatile uint32_t m_during_h;
static volatile uint32_t h_wait_ms, h_wait_max;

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

/* Sleep until absolute tick `target` (signed compare handles wrap). */
static void delay_until(uint32_t target)
{
    int32_t rem = (int32_t)(target - kernel_ticks());

    if (rem > 0) {
        kernel_delay((uint32_t)rem);
    }
}

static void entry_l(void)
{
    uint32_t next = 0u;

    for (;;) {
        (void)mutex_lock(&mtx, KERNEL_WAIT_FOREVER);
        busy_ms(L_WORK_MS);
        mutex_unlock(&mtx);
        l_runs = l_runs + 1u;

        next = next + PERIOD_MS;
        delay_until(next);
    }
}

static void entry_m(void)
{
    uint32_t next = M_OFFSET_MS;

    for (;;) {
        delay_until(next);
        if (h_waiting != 0u) {
            m_during_h = m_during_h + 1u;
        }
        busy_ms(M_WORK_MS);
        m_runs = m_runs + 1u;

        next = next + PERIOD_MS;
    }
}

static void entry_h(void)
{
    uint32_t next = H_OFFSET_MS;

    for (;;) {
        delay_until(next);

        uint32_t t0 = kernel_ticks();
        h_waiting = 1u;
        (void)mutex_lock(&mtx, KERNEL_WAIT_FOREVER);
        h_waiting = 0u;

        uint32_t wait = kernel_ticks() - t0;
        h_wait_ms = wait;
        if (wait > h_wait_max) {
            h_wait_max = wait;
        }

        mutex_unlock(&mtx);
        GPIOA->ODR ^= GPIO_ODR_OD5;
        h_runs = h_runs + 1u;

        next = next + PERIOD_MS;
    }
}

int main(void)
{
    led_init();
    mutex_init(&mtx);
    kernel_task_create(entry_l, 1u);
    kernel_task_create(entry_m, 2u);
    kernel_task_create(entry_h, 3u);
    kernel_start();                     /* does not return */
}
