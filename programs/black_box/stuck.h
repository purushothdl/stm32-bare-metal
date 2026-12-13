#ifndef STUCK_H
#define STUCK_H

#include <stdint.h>

/*
 * A test for step 4c: a task that stops cooperating. When asked, the task
 * spins in a loop for a while, never sleeping, as a bug might make it.
 *
 *   Talk   --> stuck_ask(): "Detect, get stuck for 5000 ms"
 *   Detect --> stuck_here(), called once per reading: spins if it was asked
 *
 * `stuck timer` is the other kind of fault: nothing spins, Record just waits
 * for readings that do not come (talk.c, sampler_pause()).
 */

typedef enum {
    STUCK_RECORD,
    STUCK_DETECT,
    STUCK_TASKS
} stuck_task_t;

/* For Talk. A new request replaces one not yet taken. */
void stuck_ask(stuck_task_t task, uint32_t ms);

/* For the task itself. Returns at once unless it was asked. */
void stuck_here(stuck_task_t task);

/* Spins for ms. Talk uses it directly to get stuck itself. */
void stuck_spin(uint32_t ms);

#endif
