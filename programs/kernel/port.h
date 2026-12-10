#ifndef PORT_H
#define PORT_H

#include <stdint.h>

/*
 * The Cortex-M4 side of the kernel: everything that depends on the core's
 * exception model (stack frames, SVC, PendSV, SysTick, BASEPRI). The scheduler
 * in kernel.c decides WHICH task runs; this file knows HOW to switch to it.
 *
 * Contract: PendSV and SysTick run at the lowest priority, so a swap is never
 * cut in half. The tick is configured from sysclk_hz in port_start().
 * Interrupt handlers that call the kernel run at the same level
 * (KERNEL_IRQ_PRIORITY in kernel.h), so a critical section holds them back.
 */

/* Build the first-run picture on a fresh stack and return the initial saved
   stack pointer (what PendSV will load). `words` is the stack size in words. */
uint32_t *port_stack_init(uint32_t *stack, uint32_t words, void (*entry)(void));

/* Start the tick (at KERNEL_TICK_HZ from sysclk_hz) and run the task whose
   saved pointer is `first_sp`. Does not return. Needs current_task and
   next_task to be set already. */
void port_start(uint32_t *first_sp, uint32_t sysclk_hz);

/* Ask for a swap to next_task. The swap happens in PendSV as soon as nothing
   more urgent runs, or when a critical section ends. */
void port_request_swap(void);

/* Non-zero while an interrupt or exception handler is running, 0 in a task. */
uint32_t port_in_handler(void);

/* Put the core to sleep until the next interrupt (used by the idle task). */
void port_idle(void);

/* Read the free-running DWT->CYCCNT CPU cycle counter. */
uint32_t port_cycles(void);

/* Mask / unmask everything at the swap priority (BASEPRI). exit restores the
   value enter returned, so sections nest. */
uint32_t port_enter_critical(void);
void port_exit_critical(uint32_t saved);

#endif
