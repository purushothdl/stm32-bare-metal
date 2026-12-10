#ifndef BATON_QUEUE_H
#define BATON_QUEUE_H

#include "baton.h"

/*
 * Queue: a first-in first-out line of fixed-size items, copied in and out.
 *
 * A send to a waiting receiver hands it the item directly. Waiters are served
 * most important first, equals in arrival order. The copy happens inside a
 * critical section, so keep items small. Must not be moved or copied after
 * baton_queue_init().
 */
typedef struct {
    uint8_t *buf;                       /* the caller's storage */
    uint32_t item_size;                 /* bytes per item */
    uint32_t length;                    /* items it can hold */
    volatile uint32_t count;            /* items stored now */
    uint32_t head;                      /* index of the oldest item */
    baton_node_t receivers;             /* waiting for an item: only while empty */
    baton_node_t senders;               /* waiting for room: only while full */
} baton_queue_t;

/* `buf` must hold item_size * length bytes. */
void baton_queue_init(baton_queue_t *q, void *buf, uint32_t item_size, uint32_t length);

/* On BATON_TIMEOUT the item was not queued. */
baton_result_t baton_queue_send(baton_queue_t *q, const void *item, uint32_t ms);

/* On BATON_TIMEOUT `out` was not written. */
baton_result_t baton_queue_receive(baton_queue_t *q, void *out, uint32_t ms);

#endif
