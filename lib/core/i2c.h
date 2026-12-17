#ifndef I2C_H
#define I2C_H

#include <stdint.h>

/*
 * I2C1 as a polled controller (master), 7-bit addresses, write only so far.
 * One call is one whole transaction: start, address, bytes, stop.
 *
 *   SCL  PB8  AF4  Arduino D15
 *   SDA  PB9  AF4  Arduino D14     (UM1724 Table 19, datasheet Table 11)
 *
 * Both pins are open-drain: the chip only pulls a line low, and a pull-up
 * resistor brings it back high. The 4-pin OLED modules carry their own
 * pull-ups, so the internal ones stay off.
 *
 * The clock comes from PCLK1, so call clock_init() first if the program uses
 * it: 45 MHz after clock_init(), 16 MHz without it.
 *
 * Every wait has a time limit, so a missing or stuck device gives an error
 * instead of hanging the program. Polled only: one owner, one thread.
 */
#define I2C_STANDARD_HZ  100000u
#define I2C_FAST_HZ      400000u        /* the SSD1306 limit too: 2.5 us clock cycle, its Table 13-6 */

typedef enum {
    I2C_OK = 0,
    I2C_NACK,           /* nobody answered the address (or a byte) */
    I2C_TIMEOUT,        /* a step never finished: wiring, pull-ups, or a stuck device */
    I2C_BUSY,           /* the bus looked in use before we started (SDA or SCL held low),
                           or a DMA write (i2c_dma.h) still has it */
    I2C_DMA_ERROR,      /* the DMA stream reported a transfer error */
} i2c_result_t;

/* hz: I2C_STANDARD_HZ or I2C_FAST_HZ. */
void i2c_init(uint32_t hz);

/* The SCL rate the settings give, which may be a little under the one asked for. */
uint32_t i2c_scl_hz(void);

/* Start, the address with "write", stop. I2C_OK means a device acknowledged. */
i2c_result_t i2c_probe(uint8_t addr);

/* Start, address, prefix, then n bytes of data, stop. The prefix is the one
   byte most devices want first: a register number, or for the SSD1306 the
   control byte that says whether commands or pixels follow. Stops at the
   first refused byte. */
i2c_result_t i2c_write(uint8_t addr, uint8_t prefix, const uint8_t *data, uint32_t n);

const char *i2c_result_name(i2c_result_t r);

#endif
