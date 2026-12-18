#include "cycles.h"
#include "draw.h"
#include "game.h"
#include "input.h"
#include "tick.h"

/* The ship: a 7x5 shape on the bottom row, moving sideways only.
 *
 *      ...#...      tip     1 wide, 1 high   (bullets leave from here)
 *      ..###..      body    3 wide, 2 high
 *      #######      wings   7 wide, 2 high
 */
#define SHIP_W          7
#define SHIP_H          5
#define SHIP_Y          (DRAW_HEIGHT - SHIP_H)      /* top of the ship: row 59 */
#define SHIP_SPEED      2                           /* pixels per tick: 60 a second at 30 Hz */

/* Bullets: 1x3 lines going straight up. */
#define BULLETS_MAX     4               /* small on purpose: fast pressing can fill it */
#define BULLET_H        3
#define BULLET_SPEED    3               /* pixels per tick: the screen in about 0.7 s at 30 Hz */

/* One slot in the bullet pool. alive = 0 means the slot is free and x, y
   mean nothing. */
typedef struct {
    int x;
    int y;                              /* top end */
    uint8_t alive;
} bullet_t;

/* The world: everything that carries over from one tick to the next. Every
   bullet that can ever exist has its slot here from the start: no memory is
   found or given back while the game runs. */
typedef struct {
    int ship_x;                         /* left edge */
    bullet_t bullets[BULLETS_MAX];
} world_t;

static int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

/* A new bullet at the ship's tip, in the first free slot. Returns 0 when
   every slot is taken: that shot is simply not fired. */
static int fire_bullet(world_t *w)
{
    for (int i = 0; i < BULLETS_MAX; i++) {
        bullet_t *b = &w->bullets[i];
        if (!b->alive) {
            b->x = w->ship_x + SHIP_W / 2;
            b->y = SHIP_Y - BULLET_H;
            b->alive = 1u;
            return 1;
        }
    }
    return 0;
}

/* One tick of time passes: move things. No drawing here. */
static void update(world_t *w, const input_t *in, game_stats_t *stats)
{
    w->ship_x = clamp(w->ship_x + in->dx * SHIP_SPEED, 0, DRAW_WIDTH - SHIP_W);

    /* Move the bullets already flying first, so a new one is drawn at the
       tip on its first frame instead of already 3 pixels up. */
    for (int i = 0; i < BULLETS_MAX; i++) {
        bullet_t *b = &w->bullets[i];
        if (!b->alive) {
            continue;
        }
        b->y -= BULLET_SPEED;
        if (b->y + BULLET_H <= 0) {     /* all of it above the top: the slot is free again */
            b->alive = 0u;
        }
    }

    if (in->fire_pressed) {
        if (fire_bullet(w)) {
            stats->shots++;
        } else {
            stats->refused++;
        }
    }
}

/* Draw the world as it is now. No moving here. */
static void render(const world_t *w)
{
    int x = w->ship_x;

    draw_clear();
    draw_rect(x + 3, SHIP_Y, 1, 1, 1);              /* tip */
    draw_rect(x + 2, SHIP_Y + 1, 3, 2, 1);          /* body */
    draw_rect(x, SHIP_Y + 3, SHIP_W, 2, 1);         /* wings */

    for (int i = 0; i < BULLETS_MAX; i++) {
        const bullet_t *b = &w->bullets[i];
        if (b->alive) {
            draw_rect(b->x, b->y, 1, BULLET_H, 1);  /* partly above the top is clipped */
        }
    }
}

/* Field by field: zeroing a whole struct this size makes the compiler call
   memset, and there is no C library here (same as adc_tick). */
static void world_start(world_t *w)
{
    w->ship_x = (DRAW_WIDTH - SHIP_W) / 2;
    for (int i = 0; i < BULLETS_MAX; i++) {
        w->bullets[i].alive = 0u;       /* every slot starts free */
    }
}

static void stats_clear(game_stats_t *s)
{
    s->ticks = 0u;
    s->frames = 0u;
    s->missed = 0u;
    s->work_max_us = 0u;
    s->work_total_us = 0u;
    s->shots = 0u;
    s->refused = 0u;
}

void game_run(uint32_t hz, int (*stop)(void), game_stats_t *stats)
{
    world_t w;
    input_t in;

    world_start(&w);
    stats_clear(stats);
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
        update(&w, &in, stats);
        render(&w);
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

    stats->ticks = tick_now();
    tick_stop();
    (void)draw_wait();
}
