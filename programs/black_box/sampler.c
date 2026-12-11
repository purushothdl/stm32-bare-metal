#include "stm32f4xx.h"
#include "baton.h"
#include "baton_queue.h"
#include "clock.h"
#include "delay.h"
#include "mpu6500_dma.h"
#include "sampler.h"
#include "spi.h"

#define SPI_BR          6u                  /* 703 kHz: the sensor's limit is 1 MHz */
#define SPI_MODE        0u
#define POWER_UP_MS     100u                /* sensor registers answer within 100 ms */

#define TIM3_TICK_HZ    1000000u            /* TIM3 counts microseconds */
#define TIM3_PRIORITY   1u                  /* above Baton, which then cannot delay a beat */

#define TRAY_LENGTH     16u                 /* so the task may be about 16 ms late */

static baton_queue_t g_tray;
static reading_t g_tray_items[TRAY_LENGTH];

/* Written by the two handlers. TIM3 can interrupt the DMA handler, but each
   count has one writer, and g_busy keeps TIM3 off SPI1 until a read is over. */
static volatile int g_busy;                 /* a read is running */
static volatile uint32_t g_beats;
static volatile uint32_t g_skipped;
static volatile uint32_t g_failed;
static volatile uint32_t g_lost;
static uint32_t g_reading_number;           /* the beat that started the running read */

/* ---------- handlers ---------- */

void TIM3_IRQHandler(void)
{
    TIM3->SR = ~TIM_SR_UIF;                 /* write 0 clears; the 1s change nothing */
    g_beats++;

    if (g_busy) {
        g_skipped++;                        /* starting now would cut the running read off */
        return;
    }
    g_busy = 1;
    g_reading_number = g_beats;
    mpu6500_dma_start(MPU6500_DMA_IRQ);
}

/* Runs at BATON_IRQ_PRIORITY, because it calls Baton. */
void DMA2_Stream0_IRQHandler(void)
{
    if (mpu6500_dma_finish()) {             /* already ended: no waiting here */
        const uint8_t *data = mpu6500_dma_data();
        reading_t r;

        r.number = g_reading_number;
        for (uint32_t i = 0u; i < MPU6500_SAMPLE_LEN; i++) {
            r.bytes[i] = data[i];
        }
        if (baton_queue_send(&g_tray, &r, 0u) != BATON_OK) {
            g_lost++;
        }
    } else {
        g_failed++;
    }
    g_busy = 0;                             /* last: TIM3 may start the next read now */
}

/* ---------- starting ---------- */

static sampler_setup_t g_setup;             /* written once, before Baton starts */

void sampler_init(void)
{
    spi_init(SPI_BR, SPI_MODE);
    mpu6500_dma_init();
    baton_queue_init(&g_tray, g_tray_items, sizeof(reading_t), TRAY_LENGTH);

    delay_ms(POWER_UP_MS);                  /* allowed here: Baton has not started */
    mpu6500_reset();
    g_setup.whoami = mpu6500_read(MPU6500_REG_WHO_AM_I);
    g_setup.range_set = mpu6500_set_range(SAMPLER_RANGE);
}

void sampler_start(void)
{
    RCC->APB1ENR |= RCC_APB1ENR_TIM3EN;
    (void)RCC->APB1ENR;
    TIM3->CR1 = 0u;
    TIM3->PSC = clock_tim_apb1_hz() / TIM3_TICK_HZ - 1u;
    TIM3->ARR = TIM3_TICK_HZ / SAMPLER_HZ - 1u;
    TIM3->EGR = TIM_EGR_UG;                 /* loads PSC, and sets UIF... */
    TIM3->SR = 0u;                          /* ...which must not count as a beat */
    TIM3->DIER = TIM_DIER_UIE;

    NVIC_SetPriority(DMA2_Stream0_IRQn, BATON_IRQ_PRIORITY);
    NVIC_SetPriority(TIM3_IRQn, TIM3_PRIORITY);
    NVIC_EnableIRQ(DMA2_Stream0_IRQn);      /* the finisher is ready first */
    NVIC_EnableIRQ(TIM3_IRQn);

    TIM3->CR1 = TIM_CR1_CEN;
}

/* ---------- for Record and Talk ---------- */

void sampler_receive(reading_t *r)
{
    (void)baton_queue_receive(&g_tray, r, BATON_WAIT_FOREVER);
}

void sampler_counts(sampler_counts_t *c)
{
    c->skipped = g_skipped;
    c->failed = g_failed;
    c->lost = g_lost;
    c->beats = g_beats;
}

const sampler_setup_t *sampler_setup(void)
{
    return &g_setup;
}
