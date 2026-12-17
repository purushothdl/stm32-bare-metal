#ifndef CYCLES_H
#define CYCLES_H

#include "stm32f4xx.h"
#include "clock.h"

/*
 * A cycle counter for timing and timeouts: SysTick running free at the CPU
 * clock, so one count is one cycle. No interrupt.
 *
 *   cycles_start();
 *   uint32_t t0 = cycles_now();
 *   ...
 *   uint32_t cycles = cycles_since(t0);
 *
 * SysTick is 24 bits, so an interval must be under 16.7M cycles (93 ms at
 * 180 MHz): longer ones wrap and read short. A timeout limit must stay below
 * that too, or it never fires.
 *
 * Shares SysTick with delay.c, which switches it off when a delay ends: call
 * cycles_start() again after delay_us() or delay_ms().
 *
 * In the header as static inline: the cost of a read is part of what gets timed.
 */
#define CYCLES_MASK     0x00FFFFFFu
#define CYCLES_HZ_PER_MHZ  1000000u

static inline void cycles_start(void)
{
    SysTick->LOAD = CYCLES_MASK;
    SysTick->VAL = 0u;
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_ENABLE_Msk;
}

static inline uint32_t cycles_now(void)
{
    return SysTick->VAL;
}

static inline uint32_t cycles_since(uint32_t t0)
{
    return (t0 - cycles_now()) & CYCLES_MASK;   /* counts down, so t0 is the larger value */
}

/* A count of CPU cycles in microseconds, at the clock running now
   (180 cycles a microsecond after clock_init(), 16 without it). */
static inline uint32_t cycles_to_us(uint32_t cycles)
{
    return cycles / (clock_sysclk_hz() / CYCLES_HZ_PER_MHZ);
}

#endif
