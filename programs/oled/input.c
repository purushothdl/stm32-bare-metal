#include "stm32f4xx.h"
#include "adc.h"
#include "input.h"

#define CH_X            0u
#define CH_Y            1u
#define FIRE_PIN        8u              /* PA8, Arduino D7 (UM1724 Table 19) */

/* Which way round the module is held. Set to 1 if `stick` shows that
   axis backwards: pushing right gives "left", or pushing up gives "down". */
#define FLIP_X          0
#define FLIP_Y          0

static uint16_t g_centre_x;
static uint16_t g_centre_y;
static uint8_t g_fire_before;          /* the button at the last read: for the edge */

void input_init(void)
{
    adc_init();
    adc_channel_init(CH_X);
    adc_channel_init(CH_Y);
    /* GPIOA's clock is on from adc_init(). Input (MODER 00) with pull-up
       (PUPDR 01): released the pin floats high through the pull-up, pressed
       the button pulls it to GND. */
    GPIOA->MODER &= ~(3u << (FIRE_PIN * 2u));
    GPIOA->PUPDR &= ~(3u << (FIRE_PIN * 2u));
    GPIOA->PUPDR |= 1u << (FIRE_PIN * 2u);

    g_centre_x = adc_read(CH_X);
    g_centre_y = adc_read(CH_Y);
}

/* -1, 0 or +1 for one axis. */
static int8_t direction(uint16_t raw, uint16_t centre, int flip)
{
    int8_t d = 0;

    if (raw > centre + INPUT_DEAD_ZONE) {
        d = 1;
    } else if (raw + INPUT_DEAD_ZONE < centre) {    /* not centre - DEAD: unsigned would wrap */
        d = -1;
    }
    return flip ? (int8_t)-d : d;
}

void input_read(input_t *in)
{
    in->raw_x = adc_read(CH_X);
    in->raw_y = adc_read(CH_Y);
    in->dx = direction(in->raw_x, g_centre_x, FLIP_X);
    in->dy = direction(in->raw_y, g_centre_y, FLIP_Y);

    in->fire = (GPIOA->IDR & (1u << FIRE_PIN)) == 0u;    /* low = pressed */
    in->fire_pressed = in->fire && !g_fire_before;
    g_fire_before = in->fire;
}

uint16_t input_centre_x(void)
{
    return g_centre_x;
}

uint16_t input_centre_y(void)
{
    return g_centre_y;
}
