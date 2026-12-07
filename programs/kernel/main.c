#include "stm32f4xx.h"
#include "kernel.h"
#include "kernel_mutex.h"

/*
 * Step 9c part 1: two checks in one program.
 *
 * Test 1 — multiple mutexes held at once (t = 0..100 ms):
 *   L (prio 1) locks m1 and m2, does busy work.
 *   H (prio 3) wakes at t = 10 ms and blocks on m1 -> L boosts 1 -> 3.
 *   M (prio 2) wakes at t = 20 ms and blocks on m2 -> L stays 3.
 *   At t = 30 ms, L unlocks m2 (waking M), then does 20 ms more work while
 *   still holding m1. Because L still holds m1 for H, L must STAY at prio 3,
 *   so M (prio 2) must NOT preempt L before L unlocks m1 (`t1_m_preempted == 0`).
 *   At t = 50 ms, L unlocks m1 -> L drops to prio 1, H runs first, then M.
 *
 * Test 2 — boosted waiter times out (t = 200..400 ms):
 *   L (prio 1) locks m1 at t = 200 ms and does 120 ms of busy work.
 *   H (prio 3) wakes at t = 210 ms and calls mutex_lock(&m1, 30) -> L boosts 1 -> 3.
 *   M (prio 2) wakes at t = 220 ms (unrelated work) -> blocked behind boosted L.
 *   At t = 240 ms, H times out (`t2_h_res == MUTEX_TIMEOUT`). kernel_tick()
 *   calls mutex_on_timeout(H) -> L immediately drops 3 -> 1 -> M preempts L
 *   right at t ≈ 240 ms (`t2_m_ran_at ≈ 240`), ~80 ms before L finishes
 *   (`t2_l_done_at ≈ 360`, after M's 40 ms job + L's remaining 80 ms).
 */

#define LOOPS_PER_MS 4000u

static mutex_t m1, m2;

/* Test 1 results */
static volatile uint32_t t1_l_holds_m1;
static volatile uint32_t t1_m_preempted;
static volatile uint32_t t1_order;      /* expected 0x32: H (3) ran, then M (2) */
static volatile uint32_t t1_done;

/* Test 2 results */
static volatile uint32_t t2_h_res = 99u;
static volatile uint32_t t2_h_wait_ms;
static volatile uint32_t t2_m_ran_at;
static volatile uint32_t t2_l_done_at;
static volatile uint32_t t2_done;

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

static void entry_l(void)
{
    /* Test 1 */
    (void)mutex_lock(&m1, KERNEL_WAIT_FOREVER);
    t1_l_holds_m1 = 1u;
    (void)mutex_lock(&m2, KERNEL_WAIT_FOREVER);
    busy_ms(30u);                       /* H blocks on m1 at 10 ms, M on m2 at 20 ms */
    mutex_unlock(&m2);                  /* M wakes, but L still holds m1 -> stays prio 3 */
    busy_ms(20u);                       /* M must NOT run during this window */
    t1_l_holds_m1 = 0u;
    mutex_unlock(&m1);                  /* L drops to prio 1; H runs, then M */
    t1_done = 1u;

    /* Test 2 */
    delay_until(200u);
    (void)mutex_lock(&m1, KERNEL_WAIT_FOREVER);
    busy_ms(120u);                      /* H waits 210..240 then times out; M preempts at 240 */
    t2_l_done_at = kernel_ticks();
    mutex_unlock(&m1);
    t2_done = 1u;

    for (;;) {
        GPIOA->ODR ^= GPIO_ODR_OD5;
        kernel_delay(500u);
    }
}

static void entry_m(void)
{
    /* Test 1 */
    delay_until(20u);
    (void)mutex_lock(&m2, KERNEL_WAIT_FOREVER);
    if (t1_l_holds_m1 != 0u) {
        t1_m_preempted = 1u;
    }
    t1_order = (t1_order << 4) | 2u;
    mutex_unlock(&m2);

    /* Test 2 */
    delay_until(220u);
    t2_m_ran_at = kernel_ticks();       /* expected ~240 (right when H times out) */
    busy_ms(40u);

    for (;;) {
        kernel_delay(1000u);
    }
}

static void entry_h(void)
{
    /* Test 1 */
    delay_until(10u);
    (void)mutex_lock(&m1, KERNEL_WAIT_FOREVER);
    t1_order = (t1_order << 4) | 3u;
    mutex_unlock(&m1);

    /* Test 2 */
    delay_until(210u);
    uint32_t t0 = kernel_ticks();
    t2_h_res = (uint32_t)mutex_lock(&m1, 30u);
    t2_h_wait_ms = kernel_ticks() - t0;

    for (;;) {
        kernel_delay(1000u);
    }
}

int main(void)
{
    led_init();
    mutex_init(&m1);
    mutex_init(&m2);
    kernel_task_create(entry_l, 1u);
    kernel_task_create(entry_m, 2u);
    kernel_task_create(entry_h, 3u);
    kernel_start();                     /* does not return */
}
