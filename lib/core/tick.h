#ifndef TICK_H
#define TICK_H

#include <stdint.h>

/*
 * A steady tick from TIM6: an interrupt every 1/hz seconds that adds one to
 * a counter. A game loop waits for the next tick, so it runs at the same
 * speed however long its work takes (as long as the work fits in a tick).
 *
 *   TIM6 overflow --> TIM6_DAC_IRQHandler: g_ticks++   (the only writer)
 *   caller        --> tick_now(), tick_wait_after()    (readers)
 *
 * TIM6 counts the APB1 timer clock (90 MHz after clock_init(), 16 MHz without)
 * divided down to 10 kHz, so a period is a whole number of 100 us steps.
 */
#define TICK_IRQ_PRIORITY  3u           /* under the UART (1) and the I2C DMA (2) */
#define TICK_HZ_MIN        1u
#define TICK_HZ_MAX        1000u

void tick_start(uint32_t hz);
void tick_stop(void);

uint32_t tick_now(void);

/* The real period, from the whole 100 us steps: 33,300 us for 30 Hz. */
uint32_t tick_period_us(void);

/* Sleeps until the count is past `last`, then returns the new count. If the
   caller was late, it can be more than last + 1: the difference - 1 is the
   number of ticks it missed. */
uint32_t tick_wait_after(uint32_t last);

#endif
