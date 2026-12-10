#include "stm32f4xx.h"
#include "dma.h"
#include "mpu6500_dma.h"
#include "spi.h"

/* A DMA read is one address byte and the sample: 15 bytes each way. rx[0]
   arrives while the address goes out and means nothing, so the data starts at
   rx[1]. */
#define DMA_LEN         (1u + MPU6500_SAMPLE_LEN)
#define DMA_POLL_LIMIT  1000000u                /* bounds a stuck wait: far above one read */

#define RX_IRQS         (DMA_SxCR_TCIE | DMA_SxCR_TEIE | DMA_SxCR_DMEIE)

/* SPI1_RX is DMA2 stream 0 and SPI1_TX is stream 3, both channel 3 (RM0390
   Table 29, p.204). Bytes on both sides, memory address goes up. */
#define SPI1_CHANNEL    (DMA_SxCR_CHSEL_0 | DMA_SxCR_CHSEL_1)
#define RX_CONFIG       (SPI1_CHANNEL | DMA_SxCR_MINC)                  /* DIR 00 */
#define TX_CONFIG       (SPI1_CHANNEL | DMA_SxCR_MINC | DMA_SxCR_DIR_0) /* memory to SPI */
#define RX_FLAGS        (DMA_LIFCR_CTCIF0 | DMA_LIFCR_CHTIF0 | DMA_LIFCR_CTEIF0 | \
                         DMA_LIFCR_CDMEIF0 | DMA_LIFCR_CFEIF0)
#define TX_FLAGS        (DMA_LIFCR_CTCIF3 | DMA_LIFCR_CHTIF3 | DMA_LIFCR_CTEIF3 | \
                         DMA_LIFCR_CDMEIF3 | DMA_LIFCR_CFEIF3)
#define DMA_ERRORS      (DMA_LISR_TEIF0 | DMA_LISR_DMEIF0 | DMA_LISR_TEIF3 | DMA_LISR_DMEIF3)

/* DMA's buffers: from mpu6500_dma_start() until mpu6500_dma_finish() returns, the CPU
   leaves both alone. */
static uint8_t g_dma_tx[DMA_LEN];           /* address byte, then zeros that only make the clock */
static uint8_t g_dma_rx[DMA_LEN];

void mpu6500_dma_init(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_DMA2EN;
    (void)RCC->AHB1ENR;                     /* let the clock enable settle */
}

void mpu6500_dma_start(int irq)
{
    uint32_t rx_irqs = (irq == MPU6500_DMA_IRQ) ? RX_IRQS : 0u;

    g_dma_tx[0] = (uint8_t)(MPU6500_ADDR_READ | MPU6500_REG_ACCEL_XOUT_H);

    while ((SPI1->SR & SPI_SR_BSY) != 0u) {
    }
    SPI1->CR1 &= ~SPI_CR1_SPE;              /* SPE goes last (RM0390 p.840) */

    dma_stream_stop(DMA2_Stream0);
    dma_stream_stop(DMA2_Stream3);
    DMA2->LIFCR = RX_FLAGS | TX_FLAGS;      /* an old TCIF0 would end the wait at once */

    DMA2_Stream0->PAR = (uint32_t)&SPI1->DR;
    DMA2_Stream0->M0AR = (uint32_t)g_dma_rx;
    DMA2_Stream0->NDTR = DMA_LEN;
    DMA2_Stream0->FCR = 0u;                 /* direct mode */
    DMA2_Stream0->CR = RX_CONFIG | rx_irqs;

    DMA2_Stream3->PAR = (uint32_t)&SPI1->DR;
    DMA2_Stream3->M0AR = (uint32_t)g_dma_tx;
    DMA2_Stream3->NDTR = DMA_LEN;
    DMA2_Stream3->FCR = 0u;
    DMA2_Stream3->CR = TX_CONFIG;

    spi_cs_low();
    __DMB();                                /* g_dma_tx is written before DMA may read it */

    /* the manual's order (p.840): receive side ready before anything is sent */
    SPI1->CR2 |= SPI_CR2_RXDMAEN;
    DMA2_Stream0->CR = RX_CONFIG | rx_irqs | DMA_SxCR_EN;
    DMA2_Stream3->CR = TX_CONFIG | DMA_SxCR_EN;
    SPI1->CR2 |= SPI_CR2_TXDMAEN;
    SPI1->CR1 |= SPI_CR1_SPE;               /* the bytes start to move */
}

int mpu6500_dma_arrived(void)
{
    return (DMA2->LISR & (DMA_LISR_TCIF0 | DMA_ERRORS)) != 0u;
}

const uint8_t *mpu6500_dma_data(void)
{
    return &g_dma_rx[1];
}

/* Waits until all received bytes are in g_dma_rx, ends the transfer and gives
   SPI1 back to the polled driver. */
int mpu6500_dma_finish(void)
{
    int ok = 0;

    for (uint32_t i = 0u; i < DMA_POLL_LIMIT; i++) {
        uint32_t flags = DMA2->LISR;

        if ((flags & DMA_ERRORS) != 0u) {
            break;
        }
        if ((flags & DMA_LISR_TCIF0) != 0u) {     /* receive complete: the later one */
            ok = 1;
            break;
        }
    }
    __DMB();                                /* g_dma_rx is read only after DMA is seen complete */
    DMA2->LIFCR = RX_FLAGS | TX_FLAGS;      /* a flag left set would raise the interrupt again */

    spi_cs_high();                          /* waits for SPI to be idle first */
    SPI1->CR2 &= ~(SPI_CR2_TXDMAEN | SPI_CR2_RXDMAEN);
    dma_stream_stop(DMA2_Stream0);          /* already off, unless the read failed */
    dma_stream_stop(DMA2_Stream3);
    (void)SPI1->DR;                         /* DR then SR: nothing stale is left for a */
    (void)SPI1->SR;                         /* polled read, even after a failure */
    return ok;
}
