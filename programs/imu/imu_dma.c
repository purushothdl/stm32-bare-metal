#include "stm32f4xx.h"
#include "clock.h"
#include "imu_dma.h"
#include "mpu6500_dma.h"

#define TIM3_TICK_HZ    1000000u                /* TIM3 counts microseconds */
#define STREAM_IRQ_PRIO 1u                      /* both the same: neither interrupts the other */
#define STOP_LIMIT      1000000u                /* bounds the wait for the last read */

static volatile imu_sample_t g_latest;      /* writer: the DMA interrupt */
static volatile int g_busy;                 /* a timed read is running: SPI1 is taken */
static volatile uint32_t g_skipped;         /* timer beats that found g_busy set */
static volatile uint32_t g_failed;          /* reads that ended with an error */

/* Times, in CPU cycles. Written by the two handlers (same priority, so one at a
   time); read by others only after the stream has stopped. */
static imu_stream_stats_t g_stats;
static volatile uint32_t g_beats;
static uint32_t g_beat_time;                /* when the last TIM3 handler ran */
static uint32_t g_read_began;               /* when the running read was started */

/* ---------- reading at a fixed rate ----------

   TIM3 update --> TIM3_IRQHandler: mpu6500_dma_start()
   DMA receive complete --> DMA2_Stream0_IRQHandler: finish, publish in g_latest
   caller: imu_stream_latest() copies g_latest

   These interrupts are on only between imu_stream_start() and imu_stream_stop(),
   and stop() returns only after they are off and no read is running. */

static void span_clear(imu_span_t *s)
{
    s->count = 0u;
    s->min = 0xFFFFFFFFu;
    s->max = 0u;
    s->sum = 0u;
}

/* A stopwatch on SysTick, not cycles.h: the main loop sleeps in WFI between
   beats, where the DWT count may stop. SysTick keeps going. It counts down
   and has 24 bits, so an interval must be under 93 ms at 180 MHz: the slowest
   stream, 20 Hz, is 50 ms. */
#define WATCH_MASK      0x00FFFFFFu

static void watch_start(void)
{
    SysTick->LOAD = WATCH_MASK;
    SysTick->VAL = 0u;
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_ENABLE_Msk;
}

static uint32_t watch_now(void)
{
    return SysTick->VAL;
}

/* Cycles from one reading to a later one; the earlier is the larger. */
static uint32_t watch_between(uint32_t earlier, uint32_t later)
{
    return (earlier - later) & WATCH_MASK;
}

static void span_add(imu_span_t *s, uint32_t cycles)
{
    s->count++;
    s->sum += cycles;
    if (cycles < s->min) {
        s->min = cycles;
    }
    if (cycles > s->max) {
        s->max = cycles;
    }
}

void TIM3_IRQHandler(void)
{
    uint32_t now = watch_now();            /* first, before any other work */

    TIM3->SR = ~TIM_SR_UIF;                 /* write 0 clears; the 1s change nothing */

    if (g_beats != 0u) {
        span_add(&g_stats.period, watch_between(g_beat_time, now));
    }
    g_beat_time = now;
    g_beats++;

    if (g_busy) {
        g_skipped++;                        /* starting now would cut the running read off */
        return;
    }
    g_busy = 1;
    g_read_began = now;
    mpu6500_dma_start(MPU6500_DMA_IRQ);
}

void DMA2_Stream0_IRQHandler(void)
{
    if (mpu6500_dma_finish()) {                 /* the flag is already set: no waiting here */
        for (uint32_t i = 0u; i < MPU6500_SAMPLE_LEN; i++) {
            g_latest.bytes[i] = mpu6500_dma_data()[i];
        }
        g_latest.number++;
        span_add(&g_stats.ready, watch_between(g_read_began, watch_now()));
    } else {
        g_failed++;
    }
    g_busy = 0;
}

/* A copy whose number and bytes belong to the same read: the DMA interrupt
   cannot change g_latest while interrupts are off. */
void imu_stream_latest(imu_sample_t *s)
{
    __disable_irq();
    s->number = g_latest.number;
    for (uint32_t i = 0u; i < MPU6500_SAMPLE_LEN; i++) {
        s->bytes[i] = g_latest.bytes[i];
    }
    __enable_irq();
}

void imu_stream_start(uint32_t hz)
{
    g_latest.number = 0u;
    g_busy = 0;
    g_skipped = 0u;
    g_failed = 0u;
    g_beats = 0u;
    span_clear(&g_stats.period);
    span_clear(&g_stats.ready);
    watch_start();

    RCC->APB1ENR |= RCC_APB1ENR_TIM3EN;
    (void)RCC->APB1ENR;
    TIM3->CR1 = 0u;
    TIM3->PSC = clock_tim_apb1_hz() / TIM3_TICK_HZ - 1u;
    TIM3->ARR = TIM3_TICK_HZ / hz - 1u;
    TIM3->EGR = TIM_EGR_UG;                 /* loads PSC, and sets UIF... */
    TIM3->SR = 0u;                          /* ...which must not count as a beat */
    TIM3->DIER = TIM_DIER_UIE;

    NVIC_SetPriority(DMA2_Stream0_IRQn, STREAM_IRQ_PRIO);
    NVIC_SetPriority(TIM3_IRQn, STREAM_IRQ_PRIO);
    NVIC_ClearPendingIRQ(DMA2_Stream0_IRQn);
    NVIC_ClearPendingIRQ(TIM3_IRQn);
    NVIC_EnableIRQ(DMA2_Stream0_IRQn);      /* the finisher is ready first */
    NVIC_EnableIRQ(TIM3_IRQn);
    
    TIM3->CR1 = TIM_CR1_CEN;                /* the beat starts */
}

/* Stops new reads first, then lets a running one finish. */
int imu_stream_stop(void)
{
    TIM3->CR1 = 0u;
    TIM3->DIER = 0u;
    NVIC_DisableIRQ(TIM3_IRQn);

    for (uint32_t i = 0u; i < STOP_LIMIT && g_busy; i++) {
    }
    NVIC_DisableIRQ(DMA2_Stream0_IRQn);
    __DSB();
    __ISB();                                /* the disable has taken effect (PM0214) */

    if (g_busy) {                           /* its interrupt never came: clean up here */
        (void)mpu6500_dma_finish();
        g_busy = 0;
        return 0;
    }
    return 1;
}

uint32_t imu_stream_skipped(void)
{
    return g_skipped;
}

uint32_t imu_stream_failed(void)
{
    return g_failed;
}

uint32_t imu_stream_beats(void)
{
    return g_beats;
}

const imu_stream_stats_t *imu_stream_stats(void)
{
    g_stats.beats = g_beats;
    return &g_stats;
}
