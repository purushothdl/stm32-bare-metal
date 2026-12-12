#include "stm32f4xx.h"
#include "clock.h"
#include "flood.h"
#include "uart.h"

#define TIM5_TICK_HZ    1000000u            /* TIM5 counts microseconds */
#define BYTE_US         87u                 /* 10 bits at 115200 baud: 86.8 us */

/* Not starting with a command's name: "flood ..." would run `flood` itself. */
static const char LINE[] = "xxxxx xxxxx xxxxx xxxxx xxxxx xxxxx\r";
#define LINE_LEN        (sizeof LINE - 1u)  /* without the '\0' */

/* Written by Talk only while TIM5 is stopped, then by the handler. */
static volatile uint32_t g_left;
static uint32_t g_next;                     /* where in LINE */

/* At UART_IRQ_PRIORITY, so it never runs in the middle of USART2's handler:
   the receive buffer must still have only one writer at a time. */
void TIM5_IRQHandler(void)
{
    TIM5->SR = ~TIM_SR_UIF;
    uart_rx_inject((uint8_t)LINE[g_next]);
    g_next = (g_next + 1u) % LINE_LEN;

    g_left--;
    if (g_left == 0u) {
        TIM5->CR1 = 0u;
    }
}

int flood_start(uint32_t count)
{
    if (count == 0u || (TIM5->CR1 & TIM_CR1_CEN) != 0u) {
        return 0;
    }
    RCC->APB1ENR |= RCC_APB1ENR_TIM5EN;
    (void)RCC->APB1ENR;
    TIM5->CR1 = 0u;
    TIM5->PSC = clock_tim_apb1_hz() / TIM5_TICK_HZ - 1u;
    TIM5->ARR = BYTE_US - 1u;
    TIM5->EGR = TIM_EGR_UG;                 /* loads PSC, and sets UIF... */
    TIM5->SR = 0u;                          /* ...which must not count as a byte */
    TIM5->DIER = TIM_DIER_UIE;

    g_left = count;
    g_next = 0u;
    NVIC_SetPriority(TIM5_IRQn, UART_IRQ_PRIORITY);
    NVIC_EnableIRQ(TIM5_IRQn);
    TIM5->CR1 = TIM_CR1_CEN;
    return 1;
}
