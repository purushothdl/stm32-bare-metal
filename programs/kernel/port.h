#ifndef PORT_H
#define PORT_H

#include <stdint.h>

/*
 * Everything that depends on the CPU core. The rest of Baton reaches the
 * hardware only through this; port_cm4.c is the Cortex-M4 version.
 */

/* Make a new stack look like that of a task that was swapped out just before
   its first instruction. Returns the stack pointer to restore it from. */
uint32_t *port_stack_init(uint32_t *stack, uint32_t words, void (*entry)(void));

/* Start the tick and run current_task, whose saved stack pointer is first_sp.
   Does not return. */
void port_start(uint32_t *first_sp, uint32_t sysclk_hz);

/* Ask for a swap to next_task. It happens once no handler is running and no
   critical section is held. */
void port_request_swap(void);

/* Hold off swaps, the tick and handlers that call Baton. They nest: exit
   restores what enter returned. */
uint32_t port_enter_critical(void);
void port_exit_critical(uint32_t saved);

/* Non-zero inside an interrupt or exception handler. */
uint32_t port_in_handler(void);

/* Sleep until the next interrupt. */
void port_idle(void);

/* A free-running CPU cycle counter. */
uint32_t port_cycles(void);

#endif
