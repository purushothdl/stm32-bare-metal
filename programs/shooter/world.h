#ifndef WORLD_H
#define WORLD_H

#include <stdint.h>

/* Coordinates and collision boxes in pixels. */
#define WORLD_WIDTH     128
#define WORLD_HEIGHT    64
#define SHIP_W          7
#define SHIP_H          5
#define SHIP_Y          (WORLD_HEIGHT - SHIP_H)
#define BULLETS_MAX     4
#define BULLET_H        3
#define ENEMIES_MAX     6
#define ENEMY_W         7
#define ENEMY_H         5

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
    /* Session totals survive a round restart. */
    uint32_t shots;
    uint32_t refused;
    uint32_t hits;
    uint32_t rounds;
} world_t;

/* A fixed seed and input sequence reproduce the same game. */
void world_init(world_t *w, uint32_t seed);

/* Advance one tick. dx is -1, 0 or 1. fire_pressed is a new press. */
void world_update(world_t *w, int dx, int fire_pressed);

#endif
