#ifndef ADC_H
#define ADC_H

#include <stdint.h>

/*
 * ADC1, one polled conversion at a time. For readings taken now and then
 * (once a game frame), where a DMA ring would be machinery with nothing to
 * win. programs/adc_dma and adc_tick show the continuous ways.
 *
 * Channels 0-7 are pins PA0-PA7 (datasheet Table 10). On the Nucleo:
 * channel 0 = PA0 = A0, channel 1 = PA1 = A1.
 *
 * The ADC clock is PCLK2 / 4: 22.5 MHz after clock_init() (the limit is
 * 36 MHz), 4 MHz without it. One reading = 56 sample + 12 conversion cycles,
 * about 3 us at 22.5 MHz. Call clock_init() first if the program uses it.
 */
#define ADC_FULL_SCALE  4096u           /* 12 bit: readings are 0-4095 */

void adc_init(void);

/* Pin to analog mode and the sample time, once per channel (0-7). */
void adc_channel_init(uint32_t channel);

/* Converts one channel and waits for it: 0 (0 V) to 4095 (VDDA). */
uint16_t adc_read(uint32_t channel);

#endif
