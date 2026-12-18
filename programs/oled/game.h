#ifndef GAME_H
#define GAME_H

#include <stdint.h>

/*
 * The game loop, on a fixed tick (lib/core/tick.h). Every tick:
 *
 *   wait for the tick -> read input -> update the world -> draw -> show
 *
 * The world moves a fixed amount per tick, so its speed is the tick rate,
 * not how fast frames can go out. A frame must finish (including waiting
 * for the last one to leave the wire) inside one tick, or ticks are missed:
 * at 400 kHz a send takes 23.6 ms, so up to about 40 Hz fits.
 *
 * The world so far (step 7): a ship on the bottom row that the stick moves
 * sideways, and bullets fired with the button. Bullets live in a fixed
 * pool of slots inside the world; a press with every slot in use fires
 * nothing (counted as refused).
 */
typedef struct {
    uint32_t ticks;                     /* ticks that passed while it ran */
    uint32_t frames;                    /* frames drawn and shown */
    uint32_t missed;                    /* ticks with no frame: the loop was late */
    uint32_t work_max_us;               /* longest frame, from the tick to show returning */
    uint32_t work_total_us;             /* for the average */
    uint32_t shots;                     /* bullets fired */
    uint32_t refused;                   /* presses with no free bullet slot */
} game_stats_t;

/* Runs at hz until stop() returns 1, then fills *stats. draw and input must
   be set up, and the display started. */
void game_run(uint32_t hz, int (*stop)(void), game_stats_t *stats);

#endif
