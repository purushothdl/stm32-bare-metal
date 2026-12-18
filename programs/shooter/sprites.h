#ifndef SPRITES_H
#define SPRITES_H

#include "world.h"

/* One byte per row. Bit 6 is the leftmost pixel of each 7x5 sprite. */
static const uint8_t SHIP_ROWS[SHIP_H] = {
    0x08u,     /* ...#... */
    0x1Cu,     /* ..###.. */
    0x1Cu,     /* ..###.. */
    0x7Fu,     /* ####### */
    0x7Fu,     /* ####### */
};

static const uint8_t ENEMY_ROWS[ENEMY_H] = {
    0x22u,     /* .#...#. */
    0x3Eu,     /* .#####. */
    0x6Bu,     /* ##.#.## */
    0x7Fu,     /* ####### */
    0x22u,     /* .#...#. */
};

#endif
