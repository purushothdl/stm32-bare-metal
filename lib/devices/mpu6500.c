#include "delay.h"
#include "mpu6500.h"
#include "spi.h"

/* PWR_MGMT_1 (p.41) and SIGNAL_PATH_RESET (p.39) */
#define DEVICE_RESET        0x80u
#define PATH_RESET_ALL      0x07u               /* GYRO_RST | ACCEL_RST | TEMP_RST */
#define I2C_IF_DIS          0x10u               /* USER_CTRL bit 4 (p.40) */
#define FS_SEL_MAX          0x18u               /* bits 4:3 = 11 in registers 27 and 28 (p.14-15) */
#define GAP_US              100u                /* ours, not the datasheet's: a rest between transfers */
#define RESET_WAIT_MS       100u                /* both waits are 100 ms (p.42) */

uint8_t mpu6500_read(uint8_t reg)
{
    spi_cs_low();
    (void)spi_xfer((uint8_t)(MPU6500_ADDR_READ | reg));
    uint8_t value = spi_xfer(0x00u);
    spi_cs_high();
    return value;
}

void mpu6500_read_burst(uint8_t reg, uint8_t *buf, uint32_t len)
{
    spi_cs_low();
    (void)spi_xfer((uint8_t)(MPU6500_ADDR_READ | reg));
    for (uint32_t i = 0u; i < len; i++) {
        buf[i] = spi_xfer(0x00u);           /* the byte sent only makes the clock */
    }
    spi_cs_high();
}

void mpu6500_write(uint8_t reg, uint8_t value)
{
    spi_cs_low();
    (void)spi_xfer(reg);
    (void)spi_xfer(value);
    spi_cs_high();
}

void mpu6500_reset(void)
{
    mpu6500_write(MPU6500_REG_PWR_MGMT_1, DEVICE_RESET);
    delay_ms(RESET_WAIT_MS);
    mpu6500_write(MPU6500_REG_SIGNAL_PATH_RESET, PATH_RESET_ALL);
    delay_ms(RESET_WAIT_MS);
    mpu6500_write(MPU6500_REG_USER_CTRL, I2C_IF_DIS);
    delay_us(GAP_US);
}

int mpu6500_set_range(mpu6500_range_t range)
{
    uint8_t value = (range == MPU6500_RANGE_WIDE) ? FS_SEL_MAX : 0x00u;

    delay_us(GAP_US);
    mpu6500_write(MPU6500_REG_GYRO_CONFIG, value);
    delay_us(GAP_US);
    mpu6500_write(MPU6500_REG_ACCEL_CONFIG, value);
    delay_us(GAP_US);

    int gyro_ok = mpu6500_read(MPU6500_REG_GYRO_CONFIG) == value;

    delay_us(GAP_US);
    return gyro_ok && mpu6500_read(MPU6500_REG_ACCEL_CONFIG) == value;
}
