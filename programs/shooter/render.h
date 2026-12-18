#ifndef RENDER_H
#define RENDER_H

#include "world.h"

/* Replace the back frame with this world. The caller starts the transfer. */
void render_world(const world_t *w);

#endif
