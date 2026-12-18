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
 * The game has a ship on the bottom row that the stick
 * moves sideways, bullets fired with the button, and enemies that fall from
 * random places at the top. Bullets and enemies each live in a fixed pool
 * of slots inside the world. A bullet that touches an enemy frees both
 * slots and scores 1; an enemy that reaches the ship's row ends the round.
 * The display shows the score top left, the best (HI) top right, and a
 * GAME OVER panel over the frozen picture until fire starts the next round.
 */
typedef struct {
    uint32_t ticks;                     /* ticks that passed while it ran */
    uint32_t frames;                    /* frames drawn and shown */
    uint32_t missed;                    /* ticks with no frame: the loop was late */
    uint32_t work_max_us;               /* longest frame, from the tick to show returning */
    uint32_t work_total_us;             /* for the average */
    uint32_t shots;                     /* bullets fired */
    uint32_t refused;                   /* presses with no free bullet slot */
    uint32_t hits;                      /* enemies shot down, all rounds */
    uint32_t rounds;                    /* rounds lost: an enemy got through */
    uint32_t best;                      /* best score of any round */
} game_stats_t;

/* The caller starts the display and initialises input. Pass a null stop
   callback for continuous play. On exit, *stats holds the session totals. */
void game_run(uint32_t hz, int (*stop)(void), game_stats_t *stats);

#endif
