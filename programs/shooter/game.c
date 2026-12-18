#include "cycles.h"
#include "draw.h"
#include "game.h"
#include "input.h"
#include "render.h"
#include "tick.h"
#include "world.h"

static void timing_clear(game_stats_t *s)
{
    s->ticks = 0u;
    s->frames = 0u;
    s->missed = 0u;
    s->work_max_us = 0u;
    s->work_total_us = 0u;
}

void game_run(uint32_t hz, int (*stop)(void), game_stats_t *stats)
{
    world_t w;
    input_t in;

    /* The seed: the stick's two readings, which wobble in their last bits
       from one reset to the next. The readings are 12 bits, so they cannot
       reach the constant's top bits: the seed is never 0. */
    input_read(&in);
    uint32_t seed = 0x9E3779B9u ^ ((uint32_t)in.raw_x << 16) ^ (uint32_t)in.raw_y;
    world_init(&w, seed);
    timing_clear(stats);
    cycles_start();                     /* measure frame work, excluding the tick wait */
    tick_start(hz);
    uint32_t last = tick_now();

    while (!stop || !stop()) {
        /* 1. Wait for the next tick. More than one step means we were late. */
        uint32_t now = tick_wait_after(last);
        stats->missed += now - last - 1u;
        last = now;

        uint32_t t0 = cycles_now();

        /* 2-4. One frame. */
        input_read(&in);
        world_update(&w, in.dx, in.fire_pressed);
        render_world(&w);
        if (draw_show_async() != I2C_OK) {
            break;
        }

        uint32_t work = cycles_to_us(cycles_since(t0));
        stats->work_total_us += work;
        if (work > stats->work_max_us) {
            stats->work_max_us = work;
        }
        stats->frames++;
    }

    stats->shots = w.shots;
    stats->refused = w.refused;
    stats->hits = w.hits;
    stats->rounds = w.rounds;
    stats->best = w.best;
    stats->ticks = tick_now();
    tick_stop();
    (void)draw_wait();
}
