#include "stm32f4xx.h"
#include "kernel.h"

/*
 * Step 6c: a sorted delayed list.
 *
 * Task A (priority 1) toggles the LED on PA5 every 500 ms.
 * Task B (priority 2) counts a run every 100 ms.
 * Task C (priority 1, same as A) counts in a busy loop and never blocks.
 * Task D (priority 2, same as B) counts a run every 100 ms.
 *
 * Contract: B and D share a priority and a period, so they block on the same
 * tick and get the SAME wake tick. The tick must wake both in one pass. If it
 * woke only the front of the delayed list, D would run a tick late and its
 * wake tick would end in 1 forever (101, 201, ...). Expect both saved wake
 * ticks to be exact multiples of 100.
 *
 * Measured earlier (step 6b): A starts about 1 ms late behind the busy C, so
 * its period is 501 ms.
 *
 * Read with the debugger: a_toggles, b_runs, c_runs and d_runs here; tick_count
 * and idle_count are inside kernel.c, and the delayed list is `delayed`.
 */

static volatile uint32_t a_toggles;
static volatile uint32_t b_runs;
static volatile uint32_t c_runs;
static volatile uint32_t d_runs;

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

static void entry_d(void)
{
    for (;;) {
        d_runs = d_runs + 1u;
        kernel_delay(100u);
    }
}

int main(void)
{
    led_init();
    kernel_task_create(entry_a, 1u);
    kernel_task_create(entry_b, 2u);
    kernel_task_create(entry_c, 1u);
    kernel_task_create(entry_d, 2u);
    kernel_start();                     /* does not return */
}
