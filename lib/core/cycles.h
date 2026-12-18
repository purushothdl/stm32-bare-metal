#ifndef CYCLES_H
#define CYCLES_H

#include "stm32f4xx.h"
#include "clock.h"

/*
 * A cycle counter for timing and timeouts: CYCCNT in the DWT, a debug unit
 * inside the CPU. It counts up once per CPU cycle, with no interrupt.
 *
 *   cycles_start();
 *   uint32_t t0 = cycles_now();
 *   ...
 *   uint32_t cycles = cycles_since(t0);
 *
 * 32 bits: an interval must be under 2^32 cycles (23.8 s at 180 MHz).
 *
 * Do not time across a WFI: in Sleep mode HCLK is off unless a debugger set
 * DBG_SLEEP (RM0390 33.16.3), so the count may stop while the CPU sleeps. Use
 * a timer for that (adc_tick uses TIM2).
 *
 * SysTick is not touched, so this works next to delay.h and under Baton.
 * Baton reads the same counter, so nothing here may write to it.
 *
 * The DWT is not in the SVD or PM0214; the names are from CMSIS core_cm4.h.
 *
 * In the header as static inline: the cost of a read is part of what gets timed.
 */
#define CYCLES_HZ_PER_MHZ  1000000u

/* Switches the counter on; harmless if it is on already. TRCENA first: it
   powers the DWT. The count carries on from wherever it was. */
static inline void cycles_start(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

static inline uint32_t cycles_now(void)
{
    return DWT->CYCCNT;
}

/* Unsigned subtraction, so one wrap in between still gives the right answer. */
static inline uint32_t cycles_since(uint32_t t0)
{
    return cycles_now() - t0;
}

/* A count of CPU cycles in microseconds, at the clock running now
   (180 cycles a microsecond after clock_init(), 16 without it). */
static inline uint32_t cycles_to_us(uint32_t cycles)
{
    return cycles / (clock_sysclk_hz() / CYCLES_HZ_PER_MHZ);
}

#endif
