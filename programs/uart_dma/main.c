#include "stm32f4xx.h"
#include "clock.h"
#include "cli.h"
#include "cycles.h"
#include "delay.h"
#include "dma.h"
#include "fmt.h"
#include "uart.h"

/*
 * Step 11: UART with DMA. USART1 talks to itself through a jumper, so USART2
 * stays free for the console.
 *
 *   USART1_TX  PA9   AF7  Arduino D8  (CN5 pin 1)  --jumper--+
 *   USART1_RX  PA10  AF7  Arduino D2  (CN9 pin 3)  <---------+
 *
 * Pins: datasheet table 11 (AF7), UM1724 table 19.
 *
 *   listen <word>    send a word, show which interrupts fired, then read and
 *                    print the new bytes. Sent by the CPU, byte by byte
 *   burst <word>     the same word sent by DMA; the CPU reads what arrives while
 *                    it is still being sent, and times the two "complete" flags
 *   flood <word>     a DMA send with interrupts off until it has all arrived:
 *                    shows what g_write and the reader can no longer see
 *
 * Receive path, with no code in it:
 *
 *   RX pin --> USART1 --request--> DMA2 stream 2, channel 4 --> g_rx_buf
 *                                  (RM0390 table 29, p.204)     (circular)
 *
 * DMA is the only writer of g_rx_buf. NDTR counts the slots left before it
 * wraps, so the next slot it will write is RX_LEN - NDTR.
 *
 * Two counters of bytes since the start, each with one writer:
 *   g_write   the interrupts. Bytes DMA has stored, as far as they know.
 *   g_read    main(). Bytes it has read, or skipped because they were lost.
 * A counter's slot is counter % RX_LEN.
 *
 * Three events say WHEN to look: DMA half transfer, DMA transfer complete and
 * the USART idle line. All three do the same thing; NDTR says WHERE DMA is.
 * RULE: g_write must be updated before DMA moves a whole lap (RX_LEN bytes), or
 * the lap is invisible. Half and full give two looks per lap.
 *
 * Transmit path of `burst`:
 *
 *   g_tx_buf --> DMA2 stream 7, channel 4 --> USART1 --> TX pin
 *                (once, not circular)
 *
 * g_tx_buf belongs to DMA from the start of a burst until the transfer is
 * complete; nobody may change it in between. Two different "complete" flags
 * (RM0390 p.809):
 *   DMA TCIF7    DMA has written the last byte into USART1->DR
 *   USART TC     the last frame has left the pin
 */

/* ---------- constants ---------- */

#define LINK_BAUD           115200u
#define LINK_AF             7u
#define RX_LEN              16u         /* small on purpose: it wraps while you watch */
#define SETTLE_US           200u        /* two frames or so: time for the idle line to be seen */
#define RX_IRQ_PRIORITY     1u          /* the same for both: neither interrupts the other */
#define LOG_LEN             12u         /* events kept for printing */
#define TX_LEN              64u         /* room for the longest word the CLI accepts */
#define TX_TIMEOUT_US       20000u      /* TX_LEN bytes take under 6 ms */

/* channel 4, peripheral to memory, bytes on both sides, memory up, circular */
#define RX_STREAM_CONFIG    ((4u << DMA_SxCR_CHSEL_Pos) | DMA_SxCR_MINC | DMA_SxCR_CIRC | \
                             DMA_SxCR_HTIE | DMA_SxCR_TCIE)
#define RX_STREAM_FLAGS     (DMA_LIFCR_CTCIF2 | DMA_LIFCR_CHTIF2 | DMA_LIFCR_CTEIF2 | \
                             DMA_LIFCR_CDMEIF2 | DMA_LIFCR_CFEIF2)

/* channel 4, memory to peripheral, bytes on both sides, memory up, one pass */
#define TX_STREAM_CONFIG    ((4u << DMA_SxCR_CHSEL_Pos) | DMA_SxCR_DIR_0 | DMA_SxCR_MINC)
#define TX_STREAM_FLAGS     (DMA_HIFCR_CTCIF7 | DMA_HIFCR_CHTIF7 | DMA_HIFCR_CTEIF7 | \
                             DMA_HIFCR_CDMEIF7 | DMA_HIFCR_CFEIF7)

/* ---------- shared with the interrupts ---------- */

typedef struct {
    const char *source;
    uint32_t added;                         /* new bytes found by this look */
    uint32_t write;                         /* g_write afterwards */
} rx_event_t;

static volatile uint8_t g_rx_buf[RX_LEN];   /* written by DMA only */
static uint8_t g_tx_buf[TX_LEN];            /* read by DMA during a burst */
static volatile uint32_t g_write;           /* written by the two handlers only */
static volatile rx_event_t g_log[LOG_LEN];  /* written by the two handlers */
static volatile uint32_t g_events;          /* reset by main() while the line is quiet */
static uint32_t g_read;                     /* main() only */

/* ---------- setup ---------- */

static void link_pins_init(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    (void)RCC->AHB1ENR;

    GPIOA->AFR[1] &= ~(GPIO_AFRH_AFSEL9 | GPIO_AFRH_AFSEL10);
    GPIOA->AFR[1] |= (LINK_AF << GPIO_AFRH_AFSEL9_Pos) |
                     (LINK_AF << GPIO_AFRH_AFSEL10_Pos);

    /* Pull-up on RX: a UART line rests high. Without it, a missing jumper leaves
       the pin floating and noise could look like data. */
    GPIOA->PUPDR &= ~(GPIO_PUPDR_PUPD9 | GPIO_PUPDR_PUPD10);
    GPIOA->PUPDR |= GPIO_PUPDR_PUPD10_0;

    GPIOA->MODER &= ~(GPIO_MODER_MODER9 | GPIO_MODER_MODER10);
    GPIOA->MODER |= GPIO_MODER_MODER9_1 | GPIO_MODER_MODER10_1;
}

/* 8 data bits, no parity, 1 stop bit. USART1 is on APB2. */
static void link_init(void)
{
    RCC->APB2ENR |= RCC_APB2ENR_USART1EN;
    (void)RCC->APB2ENR;

    USART1->CR1 = 0u;
    USART1->CR2 = 0u;
    USART1->CR3 = 0u;
    USART1->BRR = (clock_pclk2_hz() + LINK_BAUD / 2u) / LINK_BAUD;
    USART1->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE;
}

/* Throws away anything left in the receiver: reading SR then DR clears RXNE and
   the error flags (RM0390 25.6.1). */
static void link_flush_rx(void)
{
    (void)USART1->SR;
    (void)USART1->DR;
}

/* The stream is ready before the USART may ask it for anything (RM0390
   p.810). The flush comes first, so no old byte becomes the first one stored. */
static void rx_dma_start(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_DMA2EN;
    (void)RCC->AHB1ENR;

    dma_stream_stop(DMA2_Stream2);
    DMA2->LIFCR = RX_STREAM_FLAGS;
    DMA2_Stream2->PAR = (uint32_t)&USART1->DR;
    DMA2_Stream2->M0AR = (uint32_t)g_rx_buf;
    DMA2_Stream2->NDTR = RX_LEN;
    DMA2_Stream2->FCR = 0u;                 /* direct mode */
    DMA2_Stream2->CR = RX_STREAM_CONFIG;
    link_flush_rx();
    DMA2_Stream2->CR = RX_STREAM_CONFIG | DMA_SxCR_EN;

    NVIC_SetPriority(DMA2_Stream2_IRQn, RX_IRQ_PRIORITY);
    NVIC_SetPriority(USART1_IRQn, RX_IRQ_PRIORITY);
    NVIC_EnableIRQ(DMA2_Stream2_IRQn);
    NVIC_EnableIRQ(USART1_IRQn);

    USART1->CR3 = USART_CR3_DMAR;           /* from now on, each byte is a DMA request */
    USART1->CR1 |= USART_CR1_IDLEIE;
}

/* ---------- the interrupts ---------- */

/* Catches g_write up with DMA. g_write % RX_LEN is where DMA was at the last
   look, so the difference to where it is now is the number of new bytes. The
   mask works because RX_LEN is a power of two. */
static void rx_update(const char *source)
{
    uint32_t slot = RX_LEN - DMA2_Stream2->NDTR;
    uint32_t added = (slot - g_write) & (RX_LEN - 1u);

    g_write += added;

    if (g_events < LOG_LEN) {
        g_log[g_events].source = source;
        g_log[g_events].added = added;
        g_log[g_events].write = g_write;
        g_events++;
    }
}

void DMA2_Stream2_IRQHandler(void)
{
    uint32_t flags = DMA2->LISR & (DMA_LISR_HTIF2 | DMA_LISR_TCIF2);

    DMA2->LIFCR = flags;                    /* clear bits sit where the flags do */

    if ((flags & DMA_LISR_HTIF2) != 0u) {
        rx_update("half");
    }
    if ((flags & DMA_LISR_TCIF2) != 0u) {
        rx_update("full");
    }
}

/* IDLE is cleared by reading SR then DR (RM0390 25.6.1). The line is quiet, so
   DMA has already taken the last byte and this read of DR takes nothing. */
void USART1_IRQHandler(void)
{
    if ((USART1->SR & USART_SR_IDLE) != 0u) {
        (void)USART1->DR;
        rx_update("idle");
    }
}

/* ---------- sending (polled) ---------- */

/* Returns the number of bytes sent, after the last one has left the pin. */
static uint32_t link_send(const char *text)
{
    uint32_t n = 0u;

    while (text[n] != '\0') {
        while ((USART1->SR & USART_SR_TXE) == 0u) {
        }
        USART1->DR = (uint8_t)text[n];
        n++;
    }
    while ((USART1->SR & USART_SR_TC) == 0u) {
    }
    return n;
}

/* ---------- sending (DMA) ---------- */

/* Copies the word into g_tx_buf and returns its length. */
static uint32_t tx_load(const char *text)
{
    uint32_t n = 0u;

    while (n < TX_LEN && text[n] != '\0') {
        g_tx_buf[n] = (uint8_t)text[n];
        n++;
    }
    return n;
}

/* Starts sending len bytes of g_tx_buf and returns at once. The old TC is
   cleared before the stream starts, or it would say "all sent" immediately
   (RM0390 p.809). TC clears by writing 0; the 1s leave other flags alone. */
static void tx_dma_start(uint32_t len)
{
    dma_stream_stop(DMA2_Stream7);
    DMA2->HIFCR = TX_STREAM_FLAGS;
    DMA2_Stream7->PAR = (uint32_t)&USART1->DR;
    DMA2_Stream7->M0AR = (uint32_t)g_tx_buf;
    DMA2_Stream7->NDTR = len;
    DMA2_Stream7->FCR = 0u;                 /* direct mode */
    DMA2_Stream7->CR = TX_STREAM_CONFIG;

    USART1->SR = ~USART_SR_TC;
    USART1->CR3 |= USART_CR3_DMAT;
    __DMB();                                /* g_tx_buf is written before DMA may read it */
    DMA2_Stream7->CR = TX_STREAM_CONFIG | DMA_SxCR_EN;
}

/* ---------- reading ---------- */

/* Prints every byte from g_read up to g_write. More than RX_LEN unread means
   DMA has written over some of them: skip to the present. */
static void read_new_bytes(void)
{
    uint32_t write = g_write;               /* one copy: it may move while we print */

    cli_print_num("read ", g_read);
    cli_print_num(" -> ", write);

    if (write - g_read > RX_LEN) {
        cli_print_num("   LOST: unread ", write - g_read);
        uart_puts(", more than the buffer holds\r\n");
        g_read = write;
        return;
    }

    uart_puts("   new |");
    while (g_read != write) {
        uart_putc((char)g_rx_buf[g_read % RX_LEN]);
        g_read++;
    }
    uart_puts("|\r\n");
}

/* Moves unread bytes into out[], without printing. Returns 0 if some were
   overwritten before they could be read. */
static int collect_new_bytes(char *out, uint32_t *count, uint32_t max)
{
    uint32_t write = g_write;

    if (write - g_read > RX_LEN) {
        g_read = write;
        return 0;
    }
    while (g_read != write && *count < max) {
        out[*count] = (char)g_rx_buf[g_read % RX_LEN];
        (*count)++;
        g_read++;
    }
    return 1;
}

/* ---------- printing ---------- */

/* The raw buffer, slot 0 first ('.' = never written), with a mark under the
   slot DMA will write next. */
static void print_rx_buffer(void)
{
    uint32_t ndtr = DMA2_Stream2->NDTR;
    uint32_t next = RX_LEN - ndtr;

    cli_print_num("NDTR ", ndtr);
    cli_print_num("   next write: slot ", next);
    uart_puts("\r\nbuffer |");
    for (uint32_t i = 0u; i < RX_LEN; i++) {
        uint8_t byte = g_rx_buf[i];
        uart_putc(byte == 0u ? '.' : (char)byte);
    }
    uart_puts("|\r\n        ");              /* as wide as "buffer |" */
    for (uint32_t i = 0u; i < next; i++) {
        uart_putc(' ');
    }
    uart_puts("^\r\n");
}

static void print_events(void)
{
    for (uint32_t i = 0u; i < g_events; i++) {
        uart_puts("  ");
        uart_puts(g_log[i].source);
        cli_print_num("   +", g_log[i].added);
        cli_print_num("   write ", g_log[i].write);
        uart_puts("\r\n");
    }
}

/* ---------- commands ---------- */

static void cmd_listen(char *args[])
{
    g_events = 0u;
    uint32_t sent = link_send(args[0]);
    delay_us(SETTLE_US);

    cli_print_num("sent ", sent);
    uart_puts(" bytes\r\n");
    print_events();
    read_new_bytes();
    print_rx_buffer();
}

/* Only loads, flag reads and copies happen between the start and the end:
   printing waits, so that it does not disturb the times. */
static void cmd_burst(char *args[])
{
    char received[TX_LEN + 1u];
    uint32_t count = 0u;
    uint32_t passes = 0u;
    uint32_t dma_done = 0u;                 /* cycles after t0; 0 = not seen yet */
    uint32_t uart_done = 0u;
    int lost = 0;

    uint32_t per_us = clock_sysclk_hz() / 1000000u;
    uint32_t len = tx_load(args[0]);

    g_events = 0u;
    cycles_start();
    uint32_t t0 = cycles_now();
    tx_dma_start(len);
    uint32_t started = cycles_since(t0);

    while (uart_done == 0u && cycles_since(t0) < TX_TIMEOUT_US * per_us) {
        if (dma_done == 0u) {
            if ((DMA2->HISR & DMA_HISR_TCIF7) != 0u) {
                dma_done = cycles_since(t0);
            }
        } else if ((USART1->SR & USART_SR_TC) != 0u) {
            uart_done = cycles_since(t0);
        }
        lost |= !collect_new_bytes(received, &count, TX_LEN);
        passes++;                           /* each pass is CPU time DMA left free */
    }
    USART1->CR3 &= ~USART_CR3_DMAT;

    delay_us(SETTLE_US);                    /* the tail arrives with the idle event */
    lost |= !collect_new_bytes(received, &count, TX_LEN);
    received[count] = '\0';

    if (uart_done == 0u) {
        uart_puts("send did not complete\r\n");
        return;
    }
    cli_print_num("sent ", len);
    cli_print_num(" bytes by DMA\r\n  start took     ", started);
    cli_print_num(" cycles\r\n  DMA complete   at ", dma_done / per_us);
    cli_print_num(" us\r\n  UART complete  at ", uart_done / per_us);
    cli_print_num(" us\r\n  loop passes    ", passes);
    uart_puts("\r\n");
    print_events();
    cli_print_num("received ", count);
    uart_puts(lost != 0 ? "   LOST some" : "");
    uart_puts("   |");
    uart_puts(received);
    uart_puts("|\r\n");
}

/* Both DMA streams run on with interrupts off; only the handlers wait. So
   g_write gets one late look however many bytes went by. cycles.h and
   delay_us() only read counters, so they work with interrupts off. Printing waits until the end:
   the console needs its interrupt too. */
static void cmd_flood(char *args[])
{
    uint32_t per_us = clock_sysclk_hz() / 1000000u;
    uint32_t len = tx_load(args[0]);
    uint32_t before = g_write;

    g_events = 0u;
    cycles_start();

    __disable_irq();
    uint32_t t0 = cycles_now();
    tx_dma_start(len);
    while ((USART1->SR & USART_SR_TC) == 0u &&
           cycles_since(t0) < TX_TIMEOUT_US * per_us) {
    }
    USART1->CR3 &= ~USART_CR3_DMAT;
    delay_us(SETTLE_US);                    /* the last byte lands, the line goes idle */
    uint32_t waiting = DMA2->LISR;          /* read before the handler clears them */
    __enable_irq();
    __ISB();                                /* the waiting handlers run here */

    cli_print_num("sent ", len);
    uart_puts(" bytes with interrupts off\r\n  waiting at the end:");
    uart_puts((waiting & DMA_LISR_HTIF2) != 0u ? "  HT yes" : "  HT no");
    uart_puts((waiting & DMA_LISR_TCIF2) != 0u ? "  TC yes" : "  TC no");
    uart_puts("\r\n");
    print_events();
    cli_print_num("g_write counted ", g_write - before);
    cli_print_num(" of ", len);
    uart_puts("\r\n");
    read_new_bytes();
    print_rx_buffer();
}

/* ---------- main ---------- */

static const cli_cmd_t g_commands[] = {
    { "listen", 1u, "listen <word>", cmd_listen },
    { "burst",  1u, "burst <word>",  cmd_burst },
    { "flood",  1u, "flood <word>",  cmd_flood },
};

int main(void)
{
    clock_init();
    uart_init();
    link_pins_init();
    link_init();
    rx_dma_start();

    cli_run(g_commands, sizeof g_commands / sizeof g_commands[0]);
}
