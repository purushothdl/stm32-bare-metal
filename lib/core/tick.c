#include "stm32f4xx.h"
#include "clock.h"
#include "tick.h"

#define COUNT_HZ        10000u          /* the counter steps every 100 us */
#define US_PER_COUNT    100u

static volatile uint32_t g_ticks;

void tick_start(uint32_t hz)
{
    if (hz < TICK_HZ_MIN) {
        hz = TICK_HZ_MIN;
    } else if (hz > TICK_HZ_MAX) {
        hz = TICK_HZ_MAX;
    }

    RCC->APB1ENR |= RCC_APB1ENR_TIM6EN;
    (void)RCC->APB1ENR;                         /* let the clock enable settle */

    TIM6->CR1 = 0u;                             /* stopped while it is set up */
    TIM6->PSC = clock_tim_apb1_hz() / COUNT_HZ - 1u;    /* 90 MHz / 9000 = 10 kHz */
    TIM6->ARR = COUNT_HZ / hz - 1u;             /* 30 Hz: 333 steps -> 33.3 ms */
    TIM6->CNT = 0u;

    /* PSC is preloaded: it only takes effect at an update event. UG makes one
       now. URS = 1 first, so that this forced update does not also raise
       the interrupt and count a tick that never happened (RM0390 19.4.1). */
    TIM6->CR1 = TIM_CR1_URS;
    TIM6->EGR = TIM_EGR_UG;
    TIM6->SR = 0u;

    g_ticks = 0u;
    TIM6->DIER = TIM_DIER_UIE;
    NVIC_SetPriority(TIM6_DAC_IRQn, TICK_IRQ_PRIORITY);
    NVIC_EnableIRQ(TIM6_DAC_IRQn);
    TIM6->CR1 = TIM_CR1_URS | TIM_CR1_CEN;
}

void tick_stop(void)
{
    TIM6->CR1 = 0u;
    TIM6->DIER = 0u;
    NVIC_DisableIRQ(TIM6_DAC_IRQn);
}

uint32_t tick_now(void)
{
    return g_ticks;
}

uint32_t tick_period_us(void)
{
    return (TIM6->ARR + 1u) * US_PER_COUNT;
}

uint32_t tick_wait_after(uint32_t last)
{
    /* Check and sleep with interrupts masked: a tick landing between the
       check and WFI would otherwise sleep through to the next interrupt,
       a whole tick late (the lost wake-up). WFI still wakes on a pending
       interrupt with PRIMASK set; it runs once interrupts are on again. */
    for (;;) {
        __disable_irq();
        uint32_t now = g_ticks;
        if (now != last) {
            __enable_irq();
            return now;
        }
        __WFI();
        __enable_irq();
    }
}

/* Shared with the DAC's underrun interrupt, which nothing here turns on.
 *
 * The clear must reach TIM6 before the handler returns. The write goes out
 * through a buffer to APB1 (45 MHz, a quarter of the CPU clock), and this
 * handler is so short that it used to return first: the NVIC still saw UIF
 * set and ran the handler a second time, so every period counted 2 (measured
 * 2026-12-17: 992 ticks for 496 frames, `missed` = `frames`). Two guards:
 *   - count only when UIF is really set, so a second entry adds nothing;
 *   - read SR back after clearing: the read cannot finish until the write
 *     has, so the flag is down before we return. */
void TIM6_DAC_IRQHandler(void)
{
    if ((TIM6->SR & TIM_SR_UIF) == 0u) {
        return;
    }
    TIM6->SR = 0u;                              /* rc_w0: clear UIF */
    (void)TIM6->SR;                             /* wait for the clear to land */
    g_ticks++;
}
