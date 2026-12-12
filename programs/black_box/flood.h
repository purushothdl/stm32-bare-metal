#ifndef FLOOD_H
#define FLOOD_H

#include <stdint.h>

/*
 * A test for step 4b: typing faster than anyone can, without the USB link
 * (which freezes first). TIM5 pushes `count` characters into the UART's receive
 * buffer, one every 87 us: the same as a full-speed line at 115200 baud. They
 * are lines like "xxxxx xxxxx ...", so Talk tries to run each as a command.
 *
 * Owns TIM5.
 */

/* Returns 0 if a flood is already running. */
int flood_start(uint32_t count);

#endif
