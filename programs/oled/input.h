#ifndef INPUT_H
#define INPUT_H

#include <stdint.h>

/*
 * The game's view of the joystick: a direction, not voltages.
 *
 *   VRx -> A0 (PA0, ADC channel 0)
 *   VRy -> A1 (PA1, ADC channel 1)
 *   +5V pin -> 3V3 (so the ends are 0 and VDDA), GND -> GND
 *   SW  -> D7 (PA8)   the push button in the stick: pressing joins it to GND,
 *                     so the pin has the internal pull-up and reads 0 when pressed
 *
 * input_init() reads the centre once, so the stick must be left alone then.
 * A reading counts as a push only past INPUT_DEAD_ZONE from that centre:
 * a resting stick is never exactly in the middle (2037 / 2063 measured in
 * adc_dma), and without the gap the cursor would creep on its own.
 *
 * The button is read once per input_read(). Read once a game frame (about
 * 24 ms apart), contact bounce (a few ms) is over before the next look, so
 * no debounce timer is needed at that rate.
 */
#define INPUT_DEAD_ZONE  600u           /* of 2048 each way: about a third of the travel */

typedef struct {
    uint16_t raw_x;                     /* 0-4095, as read */
    uint16_t raw_y;
    int8_t dx;                          /* -1 left, 0, +1 right */
    int8_t dy;                          /* -1 up, 0, +1 down: the same way as screen y */
    uint8_t fire;                       /* 1 while the button is held */
    uint8_t fire_pressed;               /* 1 only on the read where it went down: one shot per press */
} input_t;

void input_init(void);
void input_read(input_t *in);           /* two conversions and a pin, about 6 us */

uint16_t input_centre_x(void);
uint16_t input_centre_y(void);

#endif
