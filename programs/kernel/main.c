#include "stm32f4xx.h"
#include "kernel.h"

/*
 * Step 7a: a binary semaphore between two tasks.
 *
 * Task A (priority 2) takes the semaphore, then toggles the LED on PA5 and
 * counts. It never delays: its only wait is sem_take().
 * Task B (priority 1) counts a give, then gives the semaphore every 500 ms.
 * Task C (priority 1) counts in a busy loop and never blocks.
 *
 * Contract: A sleeps WAITING until B's give wakes it; A outranks B, so it runs
 * the moment the give finishes, toggles, and goes back to waiting before B
 * continues. B counts BEFORE it gives, so b_gives is a_toggles or one more.
 * C never stops, so idle never runs.
 *
 * Read with the debugger: a_toggles, b_gives, c_runs and the sem here (count
 * and the waiters list); tick_count and idle_count are inside kernel.c.
 */

static volatile uint32_t a_toggles;
static volatile uint32_t b_gives;
static volatile uint32_t c_runs;
static sem_t sem;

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
        sem_take(&sem);
        GPIOA->ODR ^= GPIO_ODR_OD5;
        a_toggles = a_toggles + 1u;
    }
}

static void entry_b(void)
{
    for (;;) {
        kernel_delay(500u);
        b_gives = b_gives + 1u;
        sem_give(&sem);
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
    sem_init(&sem);
    kernel_task_create(entry_a, 2u);
    kernel_task_create(entry_b, 1u);
    kernel_task_create(entry_c, 1u);
    kernel_start();                     /* does not return */
}
