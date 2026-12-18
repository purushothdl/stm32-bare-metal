#include "cycles.h"
#include "draw.h"
#include "font.h"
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

/* Enemies: drawn from a bitmap, falling straight down.
 *
 *      .#...#.     0x22
 *      .#####.     0x3E
 *      ##.#.##     0x6B
 *      #######     0x7F
 *      .#...#.     0x22
 */
#define ENEMIES_MAX     6
#define ENEMY_W         7
#define ENEMY_H         5
#define ENEMY_STEP_TICKS 3              /* down 1 pixel every 3 ticks: 10 a second at 30 Hz */
#define SPAWN_TICKS     30              /* a new one every 30 ticks: once a second at 30 Hz */

static const uint8_t ENEMY_ROWS[ENEMY_H] = { 0x22u, 0x3Eu, 0x6Bu, 0x7Fu, 0x22u };

/* One slot in the bullet pool. alive = 0 means the slot is free and x, y
   mean nothing. */
typedef struct {
    int x;
    int y;                              /* top end */
    uint8_t alive;
} bullet_t;

/* One slot in the enemy pool: the same idea as the bullets. */
typedef struct {
    int x;
    int y;                              /* top edge */
    uint8_t alive;
} enemy_t;

/* The world: everything that carries over from one tick to the next. Every
   bullet and enemy that can ever exist has its slot here from the start: no
   memory is found or given back while the game runs. */
typedef struct {
    int ship_x;                         /* left edge */
    bullet_t bullets[BULLETS_MAX];
    enemy_t enemies[ENEMIES_MAX];
    uint32_t ticks;                     /* ticks this round: paces enemy steps and spawns */
    uint32_t rng;                       /* random state; kept across rounds */
    uint8_t over;                       /* 1: an enemy got through; frozen until fire */
    uint32_t score;                     /* enemies hit this round */
    uint32_t best;                      /* highest score since play started; kept across rounds */
} world_t;

/* The GAME OVER panel: a dark box with an outline in the middle of the
   screen, three lines of text inside.
     width:  the widest line, "FIRE TO PLAY" (12 x 6 - 1 = 71), plus 5-6
             blank columns and the outline on each side = 84
     height: outline 1, blank 4, then 7 + 3 + 7 + 3 + 7 of text, blank 4,
             outline 1 = 37 */
#define PANEL_W         84
#define PANEL_H         37
#define PANEL_X         ((DRAW_WIDTH - PANEL_W) / 2)
#define PANEL_Y         ((DRAW_HEIGHT - PANEL_H) / 2)
#define LINE_GAP        (FONT_HEIGHT + 3)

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
            e->x = (int)(rng_next(w) % (uint32_t)(DRAW_WIDTH - ENEMY_W + 1));
            e->y = -ENEMY_H;            /* just above the screen: it slides in */
            e->alive = 1u;
            return;
        }
    }
}

/* Every bullet against every enemy: 4 x 6 = 24 checks a tick at most.
   A bullet moves 3 and is 3 long, so between two ticks it covers every
   row: it cannot jump over a 5-high enemy. */
static void hit_check(world_t *w, game_stats_t *stats)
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
                stats->hits++;
                w->score++;
                if (w->score > w->best) {
                    w->best = w->score;
                }
                break;                  /* this bullet is spent */
            }
        }
    }
}

static void world_start(world_t *w);

/* One tick of time passes: move things. No drawing here. */
static void update(world_t *w, const input_t *in, game_stats_t *stats)
{
    if (w->over) {
        if (in->fire_pressed) {         /* fire starts a new round */
            world_start(w);
        }
        return;                         /* otherwise the picture stays frozen */
    }
    w->ticks++;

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

    /* Enemies step down together, every ENEMY_STEP_TICKS ticks. One whose
       bottom reaches the ship's top row has got through: the round is over. */
    if (w->ticks % ENEMY_STEP_TICKS == 0u) {
        for (int i = 0; i < ENEMIES_MAX; i++) {
            enemy_t *e = &w->enemies[i];
            if (e->alive) {
                e->y++;
                if (e->y + ENEMY_H > SHIP_Y && !w->over) {
                    w->over = 1u;       /* two landing on one tick still lose one round */
                    stats->rounds++;
                }
            }
        }
    }

    hit_check(w, stats);
    if (w->over) {
        return;
    }

    if (w->ticks % SPAWN_TICKS == 0u) {
        spawn_enemy(w);
    }

    if (in->fire_pressed) {
        if (fire_bullet(w)) {
            stats->shots++;
        } else {
            stats->refused++;
        }
    }
}

static void text_centred(int y, const char *s)
{
    draw_text((DRAW_WIDTH - draw_text_width(s)) / 2, y, s);
}

/* Over the frozen picture: a dark box first, so nothing behind shows
   through the text, then the outline and the three lines. */
static void render_panel(const world_t *w)
{
    int y = PANEL_Y + 5;

    draw_rect(PANEL_X, PANEL_Y, PANEL_W, PANEL_H, 0);
    draw_frame(PANEL_X, PANEL_Y, PANEL_W, PANEL_H);

    text_centred(y, "GAME OVER");
    y += LINE_GAP;

    /* "SCORE 12": two pieces, measured together so the pair is centred. */
    int width = draw_text_width("SCORE ") + 1 + draw_number_width(w->score);
    draw_number(draw_text((DRAW_WIDTH - width) / 2, y, "SCORE "), y, w->score);
    y += LINE_GAP;

    text_centred(y, "FIRE TO PLAY");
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

    for (int i = 0; i < ENEMIES_MAX; i++) {
        const enemy_t *e = &w->enemies[i];
        if (e->alive) {
            draw_bitmap(e->x, e->y, ENEMY_ROWS, ENEMY_W, ENEMY_H);
        }
    }

    /* Glyphs only light pixels. Clear both score areas to hide enemies behind them. */
    draw_rect(0, 0, draw_number_width(w->score), FONT_HEIGHT, 0);
    draw_number(0, 0, w->score);
    int hi_w = draw_text_width("HI ") + 1 + draw_number_width(w->best);
    int hi_x = DRAW_WIDTH - hi_w;
    draw_rect(hi_x, 0, hi_w, FONT_HEIGHT, 0);
    draw_number(draw_text(hi_x, 0, "HI "), 0, w->best);

    if (w->over) {
        render_panel(w);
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
    for (int i = 0; i < ENEMIES_MAX; i++) {
        w->enemies[i].alive = 0u;
    }
    w->ticks = 0u;
    w->over = 0u;
    w->score = 0u;                      /* w->best is kept */
    /* w->rng is not touched: each round carries on from where the last one
       left it, so rounds differ. game_run seeds it once. */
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
    s->hits = 0u;
    s->rounds = 0u;
    s->best = 0u;
}

void game_run(uint32_t hz, int (*stop)(void), game_stats_t *stats)
{
    world_t w;
    input_t in;

    /* The seed: the stick's two readings, which wobble in their last bits
       from one reset to the next. The readings are 12 bits, so they cannot
       reach the constant's top bits: the seed is never 0. */
    input_read(&in);
    w.rng = 0x9E3779B9u ^ ((uint32_t)in.raw_x << 16) ^ (uint32_t)in.raw_y;
    w.best = 0u;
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

    stats->best = w.best;
    stats->ticks = tick_now();
    tick_stop();
    (void)draw_wait();
}
