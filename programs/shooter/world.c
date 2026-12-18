#include "world.h"

#define SHIP_SPEED      2                           /* pixels per tick: 60 a second at 30 Hz */
#define BULLET_SPEED    3               /* pixels per tick: the screen in about 0.7 s at 30 Hz */
#define ENEMY_STEP_TICKS 3              /* down 1 pixel every 3 ticks: 10 a second at 30 Hz */
#define SPAWN_TICKS     30              /* a new one every 30 ticks: once a second at 30 Hz */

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

/* xorshift32 (Marsaglia, 2003): three shifts and XORs, a new number from
   the last one. Not random enough for anything secret; plenty for where an
   enemy appears. The state must never be 0, or it stays 0. */
static uint32_t rng_next(world_t *w)
{
    uint32_t x = w->rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    w->rng = x;
    return x;
}

/* Do two rectangles share at least one pixel? */
static int overlap(int ax, int ay, int aw, int ah, int bx, int by, int bw, int bh)
{
    return ax < bx + bw && bx < ax + aw && ay < by + bh && by < ay + ah;
}

/* A new enemy at the top, at a random x, in the first free slot. With every
   slot taken this spawn is skipped. */
static void spawn_enemy(world_t *w)
{
    for (int i = 0; i < ENEMIES_MAX; i++) {
        enemy_t *e = &w->enemies[i];
        if (!e->alive) {
            e->x = (int)(rng_next(w) % (uint32_t)(WORLD_WIDTH - ENEMY_W + 1));
            e->y = -ENEMY_H;            /* just above the screen: it slides in */
            e->alive = 1u;
            return;
        }
    }
}

/* Every bullet against every enemy: 4 x 6 = 24 checks a tick at most.
   A bullet moves 3 and is 3 long, so between two ticks it covers every
   row: it cannot jump over a 5-high enemy. */
static void hit_check(world_t *w)
{
    for (int i = 0; i < BULLETS_MAX; i++) {
        bullet_t *b = &w->bullets[i];
        if (!b->alive) {
            continue;
        }
        for (int j = 0; j < ENEMIES_MAX; j++) {
            enemy_t *e = &w->enemies[j];
            if (e->alive && overlap(b->x, b->y, 1, BULLET_H, e->x, e->y, ENEMY_W, ENEMY_H)) {
                b->alive = 0u;          /* both slots free again */
                e->alive = 0u;
                w->hits++;
                w->score++;
                if (w->score > w->best) {
                    w->best = w->score;
                }
                break;                  /* this bullet is spent */
            }
        }
    }
}

/* Field by field: zeroing a whole struct this size makes the compiler call
   memset, and there is no C library here (same as adc_tick). */
static void world_start(world_t *w)
{
    w->ship_x = (WORLD_WIDTH - SHIP_W) / 2;
    for (int i = 0; i < BULLETS_MAX; i++) {
        w->bullets[i].alive = 0u;       /* every slot starts free */
    }
    for (int i = 0; i < ENEMIES_MAX; i++) {
        w->enemies[i].alive = 0u;
    }
    w->ticks = 0u;
    w->over = 0u;
    w->score = 0u;                      /* w->best is kept */
    /* w->rng is not touched: each round carries on from where the last one
       left it, so rounds differ. world_init seeds it once. */
}

void world_init(world_t *w, uint32_t seed)
{
    w->rng = seed ? seed : 1u;          /* xorshift cannot leave zero */
    w->best = 0u;
    w->shots = 0u;
    w->refused = 0u;
    w->hits = 0u;
    w->rounds = 0u;
    world_start(w);
}

/* One tick of time passes: move things. No drawing here. */
void world_update(world_t *w, int dx, int fire_pressed)
{
    if (w->over) {
        if (fire_pressed) {         /* fire starts a new round */
            world_start(w);
        }
        return;                         /* otherwise the picture stays frozen */
    }
    w->ticks++;

    w->ship_x = clamp(w->ship_x + dx * SHIP_SPEED, 0, WORLD_WIDTH - SHIP_W);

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

    /* Enemies step down together, every ENEMY_STEP_TICKS ticks. One whose
       bottom reaches the ship's top row has got through: the round is over. */
    if (w->ticks % ENEMY_STEP_TICKS == 0u) {
        for (int i = 0; i < ENEMIES_MAX; i++) {
            enemy_t *e = &w->enemies[i];
            if (e->alive) {
                e->y++;
                if (e->y + ENEMY_H > SHIP_Y && !w->over) {
                    w->over = 1u;       /* two landing on one tick still lose one round */
                    w->rounds++;
                }
            }
        }
    }

    hit_check(w);
    if (w->over) {
        return;
    }

    if (w->ticks % SPAWN_TICKS == 0u) {
        spawn_enemy(w);
    }

    if (fire_pressed) {
        if (fire_bullet(w)) {
            w->shots++;
        } else {
            w->refused++;
        }
    }
}
