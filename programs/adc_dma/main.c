#include "stm32f4xx.h"
#include "clock.h"
#include "cli.h"
#include "cycles.h"
#include "delay.h"
#include "dma.h"
#include "fmt.h"
#include "uart.h"

/*
 * Step 10c: ADC1 reads a two-axis joystick, DMA2 keeps a ring buffer filled.
 * See visualizations/adc/how-adc-works.html and adc1-joystick-dma.html.
 *
 *   Wiring (joystick pin -> Nucleo): GND -> GND, +5V -> 3V3 (NOT 5V: the inputs
 *   must stay at or below 3.3 V), VRx -> A0 (PA0, channel 0),
 *   VRy -> A1 (PA1, channel 1), SW unconnected.
 *
 *   read           X and Y, averaged over the half of the ring just completed
 *   watch          `read` every 200 ms until a key is pressed
 *   buf            one copy of the whole ring, a line per scan
 *   stats          min, max, average and spread of each axis (512 scans)
 *   rate           measured scans per second against the calculated figure
 *   smp <0-7>      restart with another sample time (3 ... 480 ADC cycles)
 *   dds <0|1>      restart with DDS off (0) or on (1): 0 should stop the ring
 *   regs           ADC1 and DMA2 stream 0 registers
 *
 * How it runs: ADC1 converts channel 0, then channel 1 (scan), and starts again
 * at once (continuous). After each conversion it asks DMA2 stream 0, channel 0
 * (RM0390 Table 29, p.204) to copy ADC_DR into g_ring. The stream is circular,
 * so after the last slot it starts again at slot 0. Even slots are X, odd slots
 * are Y. After adc_start() the CPU does nothing to keep this going.
 *
 * DDS = 1 keeps the ADC asking after the last transfer (p.364). Without it a
 * circular stream gets one lap and no more.
 *
 * Reading while DMA writes: HTIF0 sets when the first half is full, TCIF0 when
 * the second is. The half that just completed is not touched again for one half
 * period, so wait_half() returns that one.
 *
 * Order: the DMA stream is enabled before the ADC starts. The other way round,
 * the first result has no one to take it and the next one overruns it (OVR).
 *
 * Millivolts assume VREF+ = VDDA = 3.3 V. The ADC measures a fraction of VREF+,
 * not volts.
 */

/* ---------- constants ---------- */

#define CHANNELS        2u                  /* X then Y */
#define RING_SCANS      32u
#define RING_LEN        (RING_SCANS * CHANNELS)
#define HALF_LEN        (RING_LEN / 2u)
#define STATS_HALVES    32u                 /* 32 halves x 16 scans = 512 scans */

#define ADC_DIV         4u                  /* PCLK2 90 MHz / 4 = 22.5 MHz; the limit is 36 MHz */
#define ADC_PRESCALE    ADC_CCR_ADCPRE_0    /* ADCPRE = 01: divide by 4 */
#define ADC_CONV_CYCLES 12u                 /* 12-bit conversion, after the sample time */
#define SMP_56_CYCLES   3u                  /* SMPx code 011 (RM0390 p.384) */
#define SMP_MAX         7u
#define TSTAB_US        10u                 /* ADC power-up: 3 us max (datasheet table 74) */
#define ADC_FULL_SCALE  4096u
#define VDDA_MV         3300u

#define WATCH_MS        200u
#define HALF_TIMEOUT    1800000u            /* 10 ms at 180 MHz; the slowest half takes 0.7 ms */
#define RATE_CYCLES     9000000u            /* 50 ms at 180 MHz */
#define RATE_LIMIT      15000000u           /* give up here: 83 ms at 180 MHz */
#define EMPTY_SLOT      0xFFFFu             /* not a 12-bit result: DMA has not written here */

/* periph to memory (DIR = 00), channel 0, half-words on both sides because
   ADC_DR holds 16 bits, memory address goes up, circular */
#define STREAM_CONFIG   (DMA_SxCR_PSIZE_0 | DMA_SxCR_MSIZE_0 | DMA_SxCR_MINC | DMA_SxCR_CIRC)
#define STREAM_FLAGS    (DMA_LIFCR_CTCIF0 | DMA_LIFCR_CHTIF0 | DMA_LIFCR_CTEIF0 | \
                         DMA_LIFCR_CDMEIF0 | DMA_LIFCR_CFEIF0)

/* ADC cycles of each SMPx code 000..111 (RM0390 p.384) */
static const uint16_t g_smp_cycles[SMP_MAX + 1u] = { 3, 15, 28, 56, 84, 112, 144, 480 };

/* ---------- state ---------- */

static volatile uint16_t g_ring[RING_LEN];  /* written by DMA, read by the CPU */
static uint32_t g_smp = SMP_56_CYCLES;      /* sample time code, both channels */
static uint32_t g_dds = 1u;

/* ---------- setup ---------- */

static void clocks_init(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_DMA2EN;
    RCC->APB2ENR |= RCC_APB2ENR_ADC1EN;
    (void)RCC->APB2ENR;                     /* let the enables settle before the first access */
}

/* Analog mode (MODER = 11) disconnects the digital input; no pull resistor, it
   would shift the voltage. */
static void pins_init(void)
{
    GPIOA->MODER |= GPIO_MODER_MODER0 | GPIO_MODER_MODER1;
    GPIOA->PUPDR &= ~(GPIO_PUPDR_PUPD0 | GPIO_PUPDR_PUPD1);
}

static void adc_stop(void)
{
    ADC1->CR2 = 0u;                         /* ADON = 0: conversions stop */

    dma_stream_stop(DMA2_Stream0);
    DMA2->LIFCR = STREAM_FLAGS;
    ADC1->SR = 0u;                          /* the flags clear on a 0 (rc_w0, RM0390 p.378) */
}

static void dma_start(void)
{
    DMA2_Stream0->PAR = (uint32_t)&ADC1->DR;
    DMA2_Stream0->M0AR = (uint32_t)g_ring;
    DMA2_Stream0->NDTR = RING_LEN;
    DMA2_Stream0->FCR = 0u;                 /* direct mode */
    DMA2_Stream0->CR = STREAM_CONFIG;
    DMA2_Stream0->CR = STREAM_CONFIG | DMA_SxCR_EN;
}

static void adc_configure(void)
{
    ADC123_COMMON->CCR = ADC_PRESCALE;
    ADC1->SMPR2 = (g_smp << ADC_SMPR2_SMP0_Pos) | (g_smp << ADC_SMPR2_SMP1_Pos);
    ADC1->SQR1 = (CHANNELS - 1u) << ADC_SQR1_L_Pos;     /* L = conversions - 1 */
    ADC1->SQR3 = 1u << ADC_SQR3_SQ2_Pos;                /* SQ1 = channel 0, SQ2 = channel 1 */
    ADC1->CR1 = ADC_CR1_SCAN;                           /* RES = 00: 12 bit */
}

/* Stops whatever runs and starts again with g_smp and g_dds. Also the way out
   of an overrun: DMA set up again, OVR cleared, ADC triggered (RM0390 p.364). */
static void adc_start(void)
{
    adc_stop();
    for (uint32_t i = 0u; i < RING_LEN; i++) {
        g_ring[i] = EMPTY_SLOT;
    }
    adc_configure();
    dma_start();                                        /* before the ADC can produce a result */

    uint32_t cr2 = ADC_CR2_ADON | ADC_CR2_CONT | ADC_CR2_DMA | (g_dds ? ADC_CR2_DDS : 0u);
    ADC1->CR2 = cr2;
    delay_us(TSTAB_US);
    ADC1->CR2 = cr2 | ADC_CR2_SWSTART;                  /* once: CONT keeps it going */
}

/* ---------- reading the ring ---------- */

/* Waits for the next half to complete and returns it, or 0 if none arrives. */
static const volatile uint16_t *wait_half(void)
{
    const uint32_t both = DMA_LISR_HTIF0 | DMA_LISR_TCIF0;

    cycles_start();
    DMA2->LIFCR = DMA_LIFCR_CHTIF0 | DMA_LIFCR_CTCIF0;  /* only a fresh half counts */
    uint32_t t0 = cycles_now();
    while (cycles_since(t0) < HALF_TIMEOUT) {
        uint32_t flags = DMA2->LISR & both;
        if (flags == DMA_LISR_HTIF0) {
            return &g_ring[0];
        }
        if (flags == DMA_LISR_TCIF0) {
            return &g_ring[HALF_LEN];
        }
        if (flags == both) {                            /* we were late: wait for the next one */
            DMA2->LIFCR = DMA_LIFCR_CHTIF0 | DMA_LIFCR_CTCIF0;
        }
    }
    return 0;
}

static void average_half(const volatile uint16_t *half, uint32_t avg[CHANNELS])
{
    uint32_t sum[CHANNELS] = { 0u, 0u };

    for (uint32_t i = 0u; i < HALF_LEN; i++) {
        sum[i % CHANNELS] += half[i];
    }
    for (uint32_t c = 0u; c < CHANNELS; c++) {
        avg[c] = sum[c] / (HALF_LEN / CHANNELS);
    }
}

/* ---------- printing ---------- */

static void print_axis(const char *name, uint32_t code)
{
    cli_print_num(name, code);
    cli_print_num(" (", code * VDDA_MV / ADC_FULL_SCALE);
    uart_puts(" mV)");
}

static void print_stalled(void)
{
    cli_print_num("no new data. DMA NDTR = ", DMA2_Stream0->NDTR);
    uart_puts((ADC1->SR & ADC_SR_OVR) != 0u ? ", ADC OVR set" : ", ADC OVR clear");
    uart_puts(g_dds ? "\r\n" : " (DDS = 0: expected, `dds 1` restarts)\r\n");
}

/* Prints one averaged X, Y pair. Returns 0 if the ring has stopped. */
static int print_reading(void)
{
    const volatile uint16_t *half = wait_half();
    uint32_t avg[CHANNELS];

    if (half == 0) {
        print_stalled();
        return 0;
    }
    average_half(half, avg);
    print_axis("X ", avg[0]);
    print_axis("   Y ", avg[1]);
    uart_puts("\r\n");
    return 1;
}

/* ---------- commands ---------- */

static void cmd_read(char *args[])
{
    (void)args;
    (void)print_reading();
}

static void cmd_watch(char *args[])
{
    (void)args;
    uart_puts("any key stops\r\n");
    while (uart_rx_empty()) {
        if (!print_reading()) {
            return;
        }
        delay_ms(WATCH_MS);                     /* the ring keeps filling meanwhile */
    }
    (void)uart_rx_pop();
}

/* Copies first and prints afterwards: printing takes thousands of times longer
   than one lap. DMA still writes during the copy, so neighbouring lines can come
   from different laps. */
static void cmd_buf(char *args[])
{
    uint16_t copy[RING_LEN];
    (void)args;

    for (uint32_t i = 0u; i < RING_LEN; i++) {
        copy[i] = g_ring[i];
    }
    for (uint32_t i = 0u; i < RING_LEN; i += CHANNELS) {
        cli_print_num("[", i);
        if (copy[i] == EMPTY_SLOT || copy[i + 1u] == EMPTY_SLOT) {
            uart_puts("] not written yet\r\n");
            continue;
        }
        cli_print_num("] X ", copy[i]);
        cli_print_num("   Y ", copy[i + 1u]);
        uart_puts("\r\n");
    }
}

static void cmd_stats(char *args[])
{
    static const char *const name[CHANNELS] = { "X", "Y" };
    uint32_t lo[CHANNELS] = { ADC_FULL_SCALE, ADC_FULL_SCALE };
    uint32_t hi[CHANNELS] = { 0u, 0u };
    uint32_t sum[CHANNELS] = { 0u, 0u };
    (void)args;

    for (uint32_t h = 0u; h < STATS_HALVES; h++) {
        const volatile uint16_t *half = wait_half();
        if (half == 0) {
            print_stalled();
            return;
        }
        for (uint32_t i = 0u; i < HALF_LEN; i++) {
            uint32_t c = i % CHANNELS;
            uint32_t v = half[i];
            lo[c] = v < lo[c] ? v : lo[c];
            hi[c] = v > hi[c] ? v : hi[c];
            sum[c] += v;
        }
    }
    for (uint32_t c = 0u; c < CHANNELS; c++) {
        uart_puts(name[c]);
        cli_print_num("  min ", lo[c]);
        cli_print_num("  max ", hi[c]);
        cli_print_num("  avg ", sum[c] / (STATS_HALVES * HALF_LEN / CHANNELS));
        cli_print_num("  spread ", hi[c] - lo[c]);
        uart_puts("\r\n");
    }
}

/* One TCIF0 is one lap of RING_SCANS scans. Counting laps over 50 ms checks the
   ADC clock and the sample time without a scope. A lap missed by this loop would
   make the measured figure read low. */
static void cmd_rate(char *args[])
{
    uint32_t laps = 0u;
    uint32_t elapsed;
    (void)args;

    if (wait_half() == 0) {
        print_stalled();
        return;
    }
    DMA2->LIFCR = DMA_LIFCR_CTCIF0;
    cycles_start();
    uint32_t start = cycles_now();
    uint32_t first = 0u;                        /* time of the first lap end seen */
    do {
        elapsed = cycles_since(start);
        if ((DMA2->LISR & DMA_LISR_TCIF0) != 0u) {
            DMA2->LIFCR = DMA_LIFCR_CTCIF0;
            if (first == 0u) {
                first = elapsed;
            } else {
                laps++;
            }
            if (elapsed - first >= RATE_CYCLES) {
                break;
            }
        }
    } while (elapsed < RATE_LIMIT);

    if (laps == 0u) {
        print_stalled();
        return;
    }
    uint32_t us = (elapsed - first) / (clock_sysclk_hz() / 1000000u);
    uint32_t adcclk = clock_pclk2_hz() / ADC_DIV;
    uint32_t per_scan = CHANNELS * (g_smp_cycles[g_smp] + ADC_CONV_CYCLES);

    cli_print_num("measured   ", laps * RING_SCANS * 100000u / (us / 10u));
    cli_print_num(" scans/s (", laps);
    cli_print_num(" laps in ", us);
    cli_print_num(" us)\r\ncalculated ", adcclk / per_scan);
    cli_print_num(" scans/s (ADCCLK ", adcclk);
    cli_print_num(" Hz / ", per_scan);
    uart_puts(" cycles per scan)\r\n");
}

static void cmd_smp(char *args[])
{
    uint32_t v;

    if (!parse_u32(args[0], &v) || v > SMP_MAX) {
        uart_puts("usage: smp <0-7>  (3 15 28 56 84 112 144 480 cycles)\r\n");
        return;
    }
    g_smp = v;
    adc_start();
    cli_print_num("sample time ", g_smp_cycles[g_smp]);
    uart_puts(" ADC cycles on both channels, restarted\r\n");
}

static void cmd_dds(char *args[])
{
    uint32_t v;

    if (!parse_u32(args[0], &v) || v > 1u) {
        uart_puts("usage: dds <0|1>\r\n");
        return;
    }
    g_dds = v;
    adc_start();
    cli_print_num("DDS = ", g_dds);
    uart_puts(", restarted\r\n");
}

static void cmd_regs(char *args[])
{
    (void)args;
    cli_print_reg("ADC CCR  ", ADC123_COMMON->CCR);
    cli_print_reg("CR1      ", ADC1->CR1);
    cli_print_reg("CR2      ", ADC1->CR2);
    cli_print_reg("SMPR2    ", ADC1->SMPR2);
    cli_print_reg("SQR1     ", ADC1->SQR1);
    cli_print_reg("SQR3     ", ADC1->SQR3);
    cli_print_reg("SR       ", ADC1->SR);
    cli_print_reg("S0CR     ", DMA2_Stream0->CR);
    cli_print_reg("S0NDTR   ", DMA2_Stream0->NDTR);
    cli_print_reg("LISR     ", DMA2->LISR);
}

static const cli_cmd_t g_commands[] = {
    { "read",  0u, "read",      cmd_read },
    { "watch", 0u, "watch",     cmd_watch },
    { "buf",   0u, "buf",       cmd_buf },
    { "stats", 0u, "stats",     cmd_stats },
    { "rate",  0u, "rate",      cmd_rate },
    { "smp",   1u, "smp <0-7>", cmd_smp },
    { "dds",   1u, "dds <0|1>", cmd_dds },
    { "regs",  0u, "regs",      cmd_regs },
};

int main(void)
{
    clock_init();
    uart_init();
    clocks_init();
    pins_init();
    adc_start();

    cli_run(g_commands, sizeof g_commands / sizeof g_commands[0]);
}
