#include "stm32f4xx.h"
#include "dma.h"
#include "i2c_bus.h"
#include "i2c_dma.h"

/* I2C1_TX is DMA1 stream 6 or 7, channel 1 (RM0390 Table 28, p.204). Stream 7,
   because stream 6 is the only way to USART2_TX. */
#define STREAM          DMA1_Stream7
#define STREAM_IRQ      DMA1_Stream7_IRQn
#define CHANNEL_1       DMA_SxCR_CHSEL_0
#define CONFIG          (CHANNEL_1 | DMA_SxCR_MINC | DMA_SxCR_DIR_0 |  /* memory to I2C, bytes */ \
                         DMA_SxCR_TCIE | DMA_SxCR_TEIE)
#define FLAGS           (DMA_HIFCR_CTCIF7 | DMA_HIFCR_CHTIF7 | DMA_HIFCR_CTEIF7 | \
                         DMA_HIFCR_CDMEIF7 | DMA_HIFCR_CFEIF7)

/* Written by the interrupts, read by the caller. */
static volatile int g_busy;
static volatile i2c_result_t g_result;

void i2c_dma_init(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_DMA1EN;
    (void)RCC->AHB1ENR;                     /* let the clock enable settle */

    NVIC_SetPriority(STREAM_IRQ, I2C_DMA_IRQ_PRIORITY);
    NVIC_SetPriority(I2C1_ER_IRQn, I2C_DMA_IRQ_PRIORITY);  /* same level: never interrupt each other */
    NVIC_EnableIRQ(STREAM_IRQ);
    NVIC_EnableIRQ(I2C1_ER_IRQn);
}

/* Both interrupts end here. The order is RM0390 24.3.8 for a controller
   transmitter: DMA requests off, wait for BTF, then stop. */
static void finish(i2c_result_t r)
{
    I2C1->CR2 &= ~(I2C_CR2_DMAEN | I2C_CR2_ITERREN);
    dma_stream_stop(STREAM);                /* already off after a complete transfer */
    DMA1->HIFCR = FLAGS;
    g_result = i2c_end(r);                  /* up to 2 bytes still leaving: ~46 us at 400 kHz */
    g_busy = 0;
}

i2c_result_t i2c_dma_write(uint8_t addr, const uint8_t *data, uint32_t n)
{
    if (g_busy) {
        return I2C_BUSY;
    }

    dma_stream_stop(STREAM);
    DMA1->HIFCR = FLAGS;                    /* an old TCIF7 would end this one at once */
    STREAM->PAR = (uint32_t)&I2C1->DR;
    STREAM->M0AR = (uint32_t)data;
    STREAM->NDTR = n;
    STREAM->FCR = 0u;                       /* direct mode */
    __DMB();                                /* the caller's last buffer writes land before DMA reads */
    STREAM->CR = CONFIG | DMA_SxCR_EN;

    /* DMAEN before the address is answered (24.3.8). */
    g_busy = 1;
    I2C1->CR2 |= I2C_CR2_DMAEN;

    i2c_result_t r = i2c_begin(addr);       /* polled: about 50 us */
    if (r != I2C_OK) {
        I2C1->CR2 &= ~I2C_CR2_DMAEN;
        dma_stream_stop(STREAM);
        DMA1->HIFCR = FLAGS;
        g_result = r;
        g_busy = 0;
        return r;
    }

    /* Only now the error interrupt: during the address i2c_begin() handles
       a NACK itself. From here a refused byte (AF) must interrupt, because
       TxE never comes again and the transfer would just stall. An AF that
       is already set interrupts as soon as this is on.
       With interrupts off: for a short write the DMA interrupt could finish
       between our read and write of CR2, and we would switch DMAEN back on. */
    __disable_irq();
    if (g_busy) {
        I2C1->CR2 |= I2C_CR2_ITERREN;
    }
    __enable_irq();
    return r;
}

int i2c_dma_busy(void)
{
    return g_busy;
}

uint32_t i2c_dma_remaining(void)
{
    return STREAM->NDTR;
}

i2c_result_t i2c_dma_result(void)
{
    return g_result;
}

/* The last byte is in DR (TC) or the stream failed (TE). */
void DMA1_Stream7_IRQHandler(void)
{
    uint32_t flags = DMA1->HISR;

    finish((flags & DMA_HISR_TEIF7) != 0u ? I2C_DMA_ERROR : I2C_OK);
}

/* AF: the device did not acknowledge a byte. Other errors (bus error, lost
   arbitration) do not happen with one controller and good wiring, but are
   cleared the same way so they cannot repeat for ever. */
void I2C1_ER_IRQHandler(void)
{
    uint32_t sr1 = I2C1->SR1;

    I2C1->SR1 = ~(sr1 & (I2C_SR1_AF | I2C_SR1_BERR | I2C_SR1_ARLO | I2C_SR1_OVR));
    if (g_busy) {
        finish((sr1 & I2C_SR1_AF) != 0u ? I2C_NACK : I2C_DMA_ERROR);
    }
}
