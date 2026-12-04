#include "stm32f4xx.h"
#include "kernel.h"

/*
 * Step 6a: priorities.
 *
 * Task A (priority 1) toggles the LED on PA5 every 500 ms.
 * Task B (priority 2) counts a run every 100 ms.
 * Task C (priority 1, same as A) counts in a busy loop and never blocks.
 *
 * Contract: B outranks A and C but sleeps almost all the time. A and C are
 * equals and take turns: C never blocks, so it fills every moment A is asleep,
 * and idle never runs. When A wakes it joins C's list and gets the CPU at the
 * next tick, not at once (the tick that woke it picks C again, because the
 * picked task goes to the back of the list). A therefore starts about 1 ms
 * late every time, and its delay is counted from that late start.
 *
 * Measured earlier (step 6a, no C): a_toggles = ticks / 500 rounded up, no
 * drift, idle_count close to the ticks.
 *
 * Read with the debugger: a_toggles, b_runs and c_runs here; tick_count and
 * idle_count are inside kernel.c.
 */

static volatile uint32_t a_toggles;
static volatile uint32_t b_runs;
static volatile uint32_t c_runs;

static void led_init(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    GPIOA->MODER &= ~GPIO_MODER_MODER5;
    GPIOA->MODER |= GPIO_MODER_MODER5_0;
    GPIOA->OTYPER &= ~GPIO_OTYPER_OT5;
    GPIOA->OSPEEDR &= ~GPIO_OSPEEDR_OSPEED5;
    GPIOA->PUPDR &= ~GPIO_PUPDR_PUPD5;
}

static void entry_a(void)
{
    for (;;) {
        GPIOA->ODR ^= GPIO_ODR_OD5;
        a_toggles = a_toggles + 1u;
        kernel_delay(500u);
    }
}

static void entry_b(void)
{
    for (;;) {
        b_runs = b_runs + 1u;
        kernel_delay(100u);
    }
}

static void entry_c(void)
{
    for (;;) {
        c_runs = c_runs + 1u;
    }
}

int main(void)
{
    led_init();
    kernel_task_create(entry_a, 1u);
    kernel_task_create(entry_b, 2u);
    kernel_task_create(entry_c, 1u);
    kernel_start();                     /* does not return */
}
