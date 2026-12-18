#include "stm32f4xx.h"
#include "adc.h"

#define ADC_PRESCALE    ADC_CCR_ADCPRE_0        /* ADCPRE 01: PCLK2 / 4 */
#define SMP_56_CYCLES   3u                      /* SMPx code 011 (RM0390 p.384) */
#define SMP_BITS        3u
#define CHANNEL_MAX     7u                      /* PA0-PA7; SMPR2 covers channels 0-9 */

/* The ADC needs up to 3 us after ADON before its first conversion
   (datasheet table 74, tSTAB). A plain loop: each pass is at least one cycle,
   so this is over 3 us at any clock up to 180 MHz. delay.h is not used,
   because it would take SysTick from a program that runs on it, such as one on
   Baton. */
#define TSTAB_SPINS     1000u

/* Bounds the wait for one conversion: about 3 us normally, 17 us at 4 MHz. */
#define EOC_SPINS       100000u

void adc_init(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    RCC->APB2ENR |= RCC_APB2ENR_ADC1EN;
    (void)RCC->APB2ENR;                         /* let the clock enable settle */

    ADC123_COMMON->CCR = ADC_PRESCALE;
    ADC1->CR1 = 0u;                             /* 12 bit, no scan, no interrupts */
    ADC1->SQR1 = 0u;                            /* L = 0: one conversion per start */
    ADC1->CR2 = ADC_CR2_ADON;                   /* CONT = 0: single conversion mode (RM0390 13.3.5) */

    for (volatile uint32_t i = 0u; i < TSTAB_SPINS; i++) {
    }
}

void adc_channel_init(uint32_t channel)
{
    if (channel > CHANNEL_MAX) {
        return;
    }
    /* MODER 11 = analog: the digital input is cut off, so a voltage between
       the logic levels does not waste current there. No pull-up or down. */
    GPIOA->PUPDR &= ~(3u << (channel * 2u));
    GPIOA->MODER |= 3u << (channel * 2u);

    ADC1->SMPR2 &= ~(7u << (channel * SMP_BITS));
    ADC1->SMPR2 |= SMP_56_CYCLES << (channel * SMP_BITS);
}

uint16_t adc_read(uint32_t channel)
{
    ADC1->SQR3 = channel << ADC_SQR3_SQ1_Pos;   /* the one conversion in the sequence */
    ADC1->CR2 |= ADC_CR2_SWSTART;

    for (uint32_t i = 0u; i < EOC_SPINS; i++) {
        if ((ADC1->SR & ADC_SR_EOC) != 0u) {
            break;
        }
    }
    return (uint16_t)ADC1->DR;                  /* reading DR clears EOC */
}
