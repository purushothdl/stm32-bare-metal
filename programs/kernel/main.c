#include "stm32f4xx.h"
#include "kernel.h"

/*
 * Step 7b, part 2: the button gives the semaphore from an interrupt, with a
 * 20 ms guard.
 *
 * PC13 falling edges raise EXTI15_10 (as in programs/button_irq.c). The
 * handler clears the pending bit and counts the edge. If the last accepted
 * edge was at least DEBOUNCE_MS ago it also calls sem_give(); otherwise it
 * counts the edge as ignored. Task A (priority 2) takes the semaphore,
 * toggles the LED on PA5 and counts. Task C (priority 1) counts in a busy
 * loop and never blocks.
 *
 * Contract: the handler runs at KERNEL_IRQ_PRIORITY, so no critical section is
 * ever cut into. A outranks C, so a give wakes A and A runs as soon as the
 * handler returns, although C never yields. edges = gives + ignored, and
 * a_toggles follows gives. Part 1 (no guard) measured 8 presses = 8 edges =
 * 8 toggles: this button showed no bounce then, so with ordinary presses the
 * guard changes nothing (ignored stays 0); it only acts if edges come within
 * 20 ms of each other.
 *
 * Read with the debugger: edges, gives, ignored, a_toggles, c_runs and the
 * sem here (count and the waiters list); tick_count and idle_count are inside
 * kernel.c.
 */

#define LED_PIN     5u
#define BUTTON_PIN  13u
#define DEBOUNCE_MS 20u

static volatile uint32_t edges;         /* handler runs: one per falling edge */
static volatile uint32_t gives;         /* edges that passed the guard */
static volatile uint32_t ignored;       /* edges the guard dropped */
static volatile uint32_t a_toggles;
static volatile uint32_t c_runs;
static sem_t sem;

/* Starts DEBOUNCE_MS in the past, so the first press passes even in the first
   20 ms of the run. The signed difference stays right across the tick wrap. */
static uint32_t last_accepted = 0u - DEBOUNCE_MS;

void EXTI15_10_IRQHandler(void)
{
    if ((EXTI->PR & EXTI_PR_PR13) != 0u) {
        EXTI->PR = EXTI_PR_PR13;                 /* write 1 to clear pending */
        edges = edges + 1u;

        uint32_t now = kernel_ticks();
        if ((int32_t)(now - last_accepted) >= (int32_t)DEBOUNCE_MS) {
            last_accepted = now;
            gives = gives + 1u;
            sem_give(&sem);
        } else {
            ignored = ignored + 1u;
        }
    }
}

static void led_init(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    GPIOA->MODER &= ~GPIO_MODER_MODER5;
    GPIOA->MODER |= GPIO_MODER_MODER5_0;
    GPIOA->OTYPER &= ~GPIO_OTYPER_OT5;
    GPIOA->OSPEEDR &= ~GPIO_OSPEEDR_OSPEED5;
    GPIOA->PUPDR &= ~GPIO_PUPDR_PUPD5;
}

static void button_init(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOCEN;
    GPIOC->MODER &= ~GPIO_MODER_MODER13;         /* PC13 = input */
    GPIOC->PUPDR &= ~GPIO_PUPDR_PUPDR13;
    GPIOC->PUPDR |= GPIO_PUPDR_PUPDR13_0;        /* pull-up: released = high */
}

/* Called from task A, not from main(): an edge before kernel_start() would run
   the handler with no kernel to give to. */
static void exti_init(void)
{
    RCC->APB2ENR |= RCC_APB2ENR_SYSCFGEN;

    SYSCFG->EXTICR[3] &= ~SYSCFG_EXTICR4_EXTI13;
    SYSCFG->EXTICR[3] |= SYSCFG_EXTICR4_EXTI13_PC;   /* line 13 = port C */

    EXTI->IMR  |= EXTI_IMR_MR13;
    EXTI->FTSR |= EXTI_FTSR_TR13;                /* falling edge only */
    EXTI->RTSR &= ~EXTI_RTSR_TR13;

    NVIC_SetPriority(EXTI15_10_IRQn, KERNEL_IRQ_PRIORITY);
    NVIC_EnableIRQ(EXTI15_10_IRQn);
}

static void entry_a(void)
{
    exti_init();
    for (;;) {
        sem_take(&sem);
        GPIOA->ODR ^= GPIO_ODR_OD5;
        a_toggles = a_toggles + 1u;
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
    button_init();
    sem_init(&sem);
    kernel_task_create(entry_a, 2u);
    kernel_task_create(entry_c, 1u);
    kernel_start();                     /* does not return */
}
