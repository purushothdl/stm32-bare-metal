#include "stm32f4xx.h"
#include "kernel.h"

/*
 * Step 8a, second test: several timed waiters on one semaphore, ms == 0 and
 * KERNEL_WAIT_FOREVER.
 *
 * W1 and W2 (priority 2, the same) both call sem_take(&sem, 300) in a loop.
 * They wait on the SAME semaphore with the SAME timeout, so while both wait
 * they are in the waiters list in the order they began to wait, and in the
 * delayed list the same way. Each ending of a wait is logged with its tick.
 * G (priority 1) sleeps 500 ms, then gives sem; every 4th time it also gives
 * sem2.
 * X (priority 1) tests the other two kinds of wait on sem2: ms == 0 on an
 * empty semaphore (must say SEM_TIMEOUT at once), a give then ms == 0 (must
 * say SEM_OK at once), then KERNEL_WAIT_FOREVER until G's give.
 *
 * Contract: a give wakes the FIRST waiter, the one that has waited longest
 * (equal priority); W1 before W2 on a tie. A timeout wakes both when both
 * are due on the same tick, W1 first. log_buf holds the first LOG_N events:
 * (tick << 8) | (task id << 1) | (1 if SEM_OK, 0 if SEM_TIMEOUT).
 * x_empty_to and x_stored_ok each count once per X loop, x_forever_ok once
 * per wake from G, so they stay within 1 of each other.
 *
 * No busy task: idle runs between events.
 *
 * Read with the debugger: log_n, log_buf, the counters, sem, sem2, the delayed
 * list and the task records (tasks in creation order: W1, W2, G, X).
 */

#define LOG_N 64u

static volatile uint32_t log_buf[LOG_N];
static volatile uint32_t log_n;
static volatile uint32_t w1_oks, w1_timeouts;
static volatile uint32_t w2_oks, w2_timeouts;
static volatile uint32_t g_gives;
static volatile uint32_t x_empty_to, x_stored_ok, x_forever_ok;
static sem_t sem;
static sem_t sem2;

static void led_init(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    GPIOA->MODER &= ~GPIO_MODER_MODER5;
    GPIOA->MODER |= GPIO_MODER_MODER5_0;
    GPIOA->OTYPER &= ~GPIO_OTYPER_OT5;
    GPIOA->OSPEEDR &= ~GPIO_OSPEEDR_OSPEED5;
    GPIOA->PUPDR &= ~GPIO_PUPDR_PUPD5;
}

/* The log is shared by W1 and W2, which swap every tick: write it inside a
   critical section so two entries never take the same slot. */
static void log_event(uint32_t id, sem_result_t r)
{
    uint32_t m = kernel_enter_critical();

    if (log_n < LOG_N) {
        log_buf[log_n] = (kernel_ticks() << 8) | (id << 1) | (r == SEM_OK ? 1u : 0u);
        log_n = log_n + 1u;
    }
    kernel_exit_critical(m);
}

static void entry_w1(void)
{
    for (;;) {
        sem_result_t r = sem_take(&sem, 300u);

        log_event(1u, r);
        if (r == SEM_OK) {
            GPIOA->ODR ^= GPIO_ODR_OD5;
            w1_oks = w1_oks + 1u;
        } else {
            w1_timeouts = w1_timeouts + 1u;
        }
    }
}

static void entry_w2(void)
{
    for (;;) {
        sem_result_t r = sem_take(&sem, 300u);

        log_event(2u, r);
        if (r == SEM_OK) {
            w2_oks = w2_oks + 1u;
        } else {
            w2_timeouts = w2_timeouts + 1u;
        }
    }
}

static void entry_g(void)
{
    for (;;) {
        kernel_delay(500u);
        g_gives = g_gives + 1u;
        sem_give(&sem);
        if ((g_gives & 3u) == 0u) {
            sem_give(&sem2);
        }
    }
}

static void entry_x(void)
{
    for (;;) {
        if (sem_take(&sem2, 0u) == SEM_TIMEOUT) {      /* empty: no wait */
            x_empty_to = x_empty_to + 1u;
        }
        sem_give(&sem2);                               /* store one give */
        if (sem_take(&sem2, 0u) == SEM_OK) {           /* stored: no wait */
            x_stored_ok = x_stored_ok + 1u;
        }
        if (sem_take(&sem2, KERNEL_WAIT_FOREVER) == SEM_OK) {
            x_forever_ok = x_forever_ok + 1u;
        }
    }
}

int main(void)
{
    led_init();
    sem_init(&sem);
    sem_init(&sem2);
    kernel_task_create(entry_w1, 2u);
    kernel_task_create(entry_w2, 2u);
    kernel_task_create(entry_g, 1u);
    kernel_task_create(entry_x, 1u);
    kernel_start();                     /* does not return */
}
