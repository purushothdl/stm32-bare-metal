#include "fmt.h"
#include "imu_values.h"
#include "uart.h"

/* Counts per unit in each range (product spec p.9-10). The gyro's are per
   10 deg/s, because the wide range has 16.4 per deg/s. */
#define ACCEL_PER_G_NARROW      16384
#define ACCEL_PER_G_WIDE        2048
#define GYRO_PER_10DPS_NARROW   1310
#define GYRO_PER_10DPS_WIDE     164

/* ---------- decoding: the only place that knows the bytes and the scales ---------- */

/* Two bytes, high first, make one signed (two's complement) value. */
static int32_t join(const uint8_t *p)
{
    return (int16_t)(((uint16_t)p[0] << 8) | p[1]);
}

/* accel at 0, temperature at 6 (skipped), gyro at 8 */
void imu_decode(const uint8_t *b, mpu6500_range_t range, imu_values_t *v)
{
    int wide = (range == MPU6500_RANGE_WIDE);
    int32_t accel_per_g = wide ? ACCEL_PER_G_WIDE : ACCEL_PER_G_NARROW;
    int32_t gyro_per_10dps = wide ? GYRO_PER_10DPS_WIDE : GYRO_PER_10DPS_NARROW;

    for (uint32_t i = 0u; i < 3u; i++) {
        v->accel_raw[i] = join(&b[2u * i]);
        v->gyro_raw[i] = join(&b[8u + 2u * i]);
        v->accel_mg[i] = v->accel_raw[i] * 1000 / accel_per_g;
        v->gyro_tenths[i] = v->gyro_raw[i] * 100 / gyro_per_10dps;
    }
}

/* ---------- printing values ---------- */

static const char AXIS[] = "XYZ";

static void print_signed(int32_t v)
{
    if (v < 0) {
        uart_putc('-');
        v = -v;
    }
    print_dec32(uart_putc, (uint32_t)v);
}

void imu_print_tenths(int32_t v)
{
    if (v < 0) {
        uart_putc('-');
        v = -v;
    }
    print_dec32(uart_putc, (uint32_t)v / 10u);
    uart_putc('.');
    uart_putc((char)('0' + (uint32_t)v % 10u));
}

/* "accel X  raw 348  = " */
static void print_row_start(const char *sensor, uint32_t axis, int32_t raw)
{
    uart_puts(sensor);
    uart_putc(AXIS[axis]);
    uart_puts("  raw ");
    print_signed(raw);
    uart_puts("  = ");
}

void imu_print_long(const imu_values_t *v)
{
    for (uint32_t i = 0u; i < 3u; i++) {
        print_row_start("accel ", i, v->accel_raw[i]);
        print_signed(v->accel_mg[i]);
        uart_puts(" mg\r\n");
    }
    for (uint32_t i = 0u; i < 3u; i++) {
        print_row_start("gyro  ", i, v->gyro_raw[i]);
        imu_print_tenths(v->gyro_tenths[i]);
        uart_puts(" deg/s\r\n");
    }
}

/* " X ..  Y ..  Z .." with each number printed by print_value. */
static void print_xyz(const int32_t *xyz, void (*print_value)(int32_t))
{
    for (uint32_t i = 0u; i < 3u; i++) {
        uart_putc(' ');
        uart_putc(AXIS[i]);
        uart_putc(' ');
        print_value(xyz[i]);
    }
}

void imu_print_short(const imu_values_t *v)
{
    uart_puts("accel mg");
    print_xyz(v->accel_mg, print_signed);
    uart_puts("   |   gyro deg/s");
    print_xyz(v->gyro_tenths, imu_print_tenths);
    uart_puts("\r\n");
}

void imu_print_csv(const imu_values_t *v)
{
    for (uint32_t i = 0u; i < 3u; i++) {
        uart_putc(',');
        print_signed(v->accel_mg[i]);
    }
    for (uint32_t i = 0u; i < 3u; i++) {
        uart_putc(',');
        imu_print_tenths(v->gyro_tenths[i]);
    }
}
