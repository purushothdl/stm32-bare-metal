#include "clock.h"
#include "cycles.h"
#include "draw.h"
#include "game.h"
#include "input.h"
#include "tick.h"

#define CURSOR_SIZE     4
#define RING_GAP        2
#define HZ_PER_MHZ      1000000u

/* The world: everything that carries over from one tick to the next. */
typedef struct {
    int x;
    int y;
    uint8_t ring;
} world_t;

static int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

/* One tick of time passes: move things. No drawing here. */
static void update(world_t *w, const input_t *in)
{
    w->x = clamp(w->x + in->dx, 0, DRAW_WIDTH - CURSOR_SIZE);
    w->y = clamp(w->y + in->dy, 0, DRAW_HEIGHT - CURSOR_SIZE);
    w->ring = in->fire;
}

/* Draw the world as it is now. No moving here. */
static void render(const world_t *w)
{
    draw_clear();
    draw_rect(w->x, w->y, CURSOR_SIZE, CURSOR_SIZE, 1);
    if (w->ring) {
        int side = CURSOR_SIZE + 2 * (RING_GAP + 1);
        draw_frame(w->x - RING_GAP - 1, w->y - RING_GAP - 1, side, side);
    }
}

void game_run(uint32_t hz, int (*stop)(void), game_stats_t *stats)
{
    world_t w = { (DRAW_WIDTH - CURSOR_SIZE) / 2, (DRAW_HEIGHT - CURSOR_SIZE) / 2, 0u };
    input_t in;
    uint32_t cycles_per_us = clock_sysclk_hz() / HZ_PER_MHZ;

    *stats = (game_stats_t){ 0 };
    cycles_start();                     /* frame timing: up to 93 ms, far over a tick */
    tick_start(hz);
    uint32_t last = tick_now();

    while (!stop()) {
        /* 1. Wait for the next tick. More than one step means we were late. */
        uint32_t now = tick_wait_after(last);
        stats->missed += now - last - 1u;
        last = now;

        uint32_t t0 = cycles_now();

        /* 2-4. One frame. */
        input_read(&in);
        update(&w, &in);
        render(&w);
        if (draw_show_async() != I2C_OK) {
            break;
        }

        uint32_t work = cycles_since(t0) / cycles_per_us;
        stats->work_total_us += work;
        if (work > stats->work_max_us) {
            stats->work_max_us = work;
        }
        stats->frames++;
    }

    stats->ticks = tick_now();
    tick_stop();
    (void)draw_wait();
}
