/* idle: a quiet board. Flash it to stop whatever was running (no blinking LED,
   no serial traffic) while the board stays plugged in.

   Reset puts every pin back to input, so a previous program's outputs are gone.
   PA5 (LD2) is still driven low here, so the LED is off for certain and does not
   depend on the pin's reset state.

   The core then sleeps in WFI. No interrupt is enabled, so nothing wakes it.
   DBG_SLEEP keeps the debug port clocked during sleep, so probe-rs can still
   attach and flash the next program. */

#include "stm32f4xx.h"

int main(void)
{
    DBGMCU->CR |= DBGMCU_CR_DBG_SLEEP;

    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    GPIOA->BSRR = GPIO_BSRR_BR5;                   /* latch low before the pin drives */
    GPIOA->MODER &= ~GPIO_MODER_MODER5;
    GPIOA->MODER |= GPIO_MODER_MODER5_0;           /* mode 01: general output */

    for (;;) {
        __WFI();
    }
}
