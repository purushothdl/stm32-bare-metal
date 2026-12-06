#ifndef KERNEL_QUEUE_H
#define KERNEL_QUEUE_H

#include <stdint.h>
#include "kernel.h"
#include "kernel_list.h"

/*
 * Queue: a first-in first-out line of fixed-size items, copied in by a sender
 * and out by a receiver. The storage is the caller's (queue_init gets it), so
 * the kernel allocates nothing.
 *
 * Contract: items are raw bytes, item_size each, up to `length` of them. A
 * send copies the item in; the caller's copy is free to change at once. Two
 * rules always hold: receivers wait only while the queue is EMPTY, senders
 * wait only while it is FULL. So a send that finds a receiver waiting hands
 * the item straight into that receiver's buffer (nothing is stored, nobody can
 * take it first), and a receive that frees a slot while a sender waits moves
 * that sender's item into the slot. Waiters are ordered most important first,
 * equals in the order they began to wait. The copy happens inside a critical
 * section, so keep items small. A queue needs queue_init() before first use,
 * and neither it nor its storage may move afterwards.
 */
typedef struct {
    uint8_t *buf;                       /* the caller's storage: item_size * length bytes */
    uint32_t item_size;                 /* bytes per item */
    uint32_t length;                    /* items the queue can hold */
    volatile uint32_t count;            /* items stored now */
    uint32_t head;                      /* index of the oldest item */
    node_t receivers;                   /* tasks waiting for an item (queue empty) */
    node_t senders;                     /* tasks waiting for room (queue full) */
} queue_t;

/* How a queue_send or queue_receive ended. */
typedef enum { QUEUE_OK, QUEUE_TIMEOUT } queue_result_t;

/* Start empty on `buf`, which must hold item_size * length bytes. A zero
   item_size or length stops forever (a setup mistake). */
void queue_init(queue_t *q, void *buf, uint32_t item_size, uint32_t length);

/* Copy the item in. If a receiver waits, it gets the item and runs at once if
   it outranks the sender. If the queue is full, wait at most `ms` for room:
   QUEUE_TIMEOUT if none came (the item was NOT queued). ms == 0 never waits;
   KERNEL_WAIT_FOREVER waits with no limit. From an interrupt handler (at
   KERNEL_IRQ_PRIORITY) only ms == 0 is allowed. Otherwise never call it from
   an interrupt, from the idle task or inside a critical section. */
queue_result_t queue_send(queue_t *q, const void *item, uint32_t ms);

/* Copy the oldest item out. If the queue is empty, wait at most `ms` for one:
   QUEUE_TIMEOUT if none came (`out` was not written). Same rules for ms and
   for where it may be called as queue_send, except that a handler may not
   receive at all. */
queue_result_t queue_receive(queue_t *q, void *out, uint32_t ms);

#endif
