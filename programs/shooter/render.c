#include "render.h"
#include "draw.h"
#include "font.h"
#include "sprites.h"

_Static_assert(WORLD_WIDTH == DRAW_WIDTH && WORLD_HEIGHT == DRAW_HEIGHT,
               "The game world must fit the framebuffer");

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
void render_world(const world_t *w)
{
    draw_clear();
    draw_bitmap(w->ship_x, SHIP_Y, SHIP_ROWS, SHIP_W, SHIP_H);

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
