#ifndef TALK_H
#define TALK_H

#include "baton.h"

/*
 * The Talk task: the command line.
 *
 *   status         uptime, readings received and missed, whether the sensor is
 *                  there, the biggest jump since the last status, the
 *                  latest reading
 *   knock          whether a knock has been saved, and the readings around it
 *   dump           print the saved recording, oldest first, as CSV
 *   flood <n>      a test: n characters typed at full speed (flood.c)
 *   stuck <task> <s>  a test: record, detect or talk stops sleeping for s
 *                  seconds, or `timer` stops the readings (stuck.c)
 *   arm            forget the knock and wait for the next one
 */

/* Before baton_start(): the tasks whose free stack `status` shows. */
void talk_init(baton_task_t *record, baton_task_t *detect);

void talk_task(void);

#endif
