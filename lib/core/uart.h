#ifndef UART_H
#define UART_H

#include <stdint.h>

/*
 * Interrupt-driven USART2 (115200 8N1 on PA2/PA3). The baud divider comes from
 * the PCLK1 that lib/core/clock.h reports, so call clock_init() first if the program
 * uses it.
 *
 *   USART2 ISR  --RX ring-->  caller (uart_rx_pop)
 *   caller      --TX ring-->  USART2 ISR (TXE interrupt drains one byte)
 *
 * This module owns both rings and USART2_IRQHandler. The TX interrupt is
 * enabled only while bytes are queued, so an idle UART does not interrupt the
 * CPU.
 */
#define UART_IRQ_PRIORITY 1u

void uart_init(void);

/* Queued output: blocks only while the TX ring is full. */
void uart_putc(char c);
void uart_puts(const char *s);

/* Received bytes: pop only when !uart_rx_empty(). */
int uart_rx_empty(void);
uint8_t uart_rx_pop(void);

/* Received bytes thrown away: the ring was full (the reader was too slow), or
   the hardware got a new byte before the interrupt took the last (overrun). */
uint32_t uart_rx_dropped(void);
uint32_t uart_rx_overruns(void);

/* For a test: a byte as if it had arrived. Only from a handler at
   UART_IRQ_PRIORITY, which cannot run during USART2's own. */
void uart_rx_inject(uint8_t byte);

/* Polled output for the fault handler, where interrupts cannot be trusted.
   fault_flush() waits until the last frame has left the pin. */
void fault_putc(char c);
void fault_flush(void);

/* Finish polling existing bytes in buffer in the HardFault handler */
void uart_drain_polled(void);

#endif
