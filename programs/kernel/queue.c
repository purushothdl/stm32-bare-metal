#include <stddef.h>
#include "baton_queue.h"
#include "internal.h"
#include "list.h"
#include "port.h"

/*
 * The queue. Receivers wait only while it is empty, senders only while it is
 * full; every path below keeps that true.
 *
 * Whoever wakes a waiter copies its item first, through the waiter's xfer
 * pointer and inside the critical section. So a woken receiver already has
 * its item, and no other task can take it.
 */

static void copy_bytes(void *dst, const void *src, uint32_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;

    while (n-- != 0u) {
        *d++ = *s++;
    }
}

/* Where item i, counted from the oldest, is stored. */
static uint8_t *slot(const baton_queue_t *q, uint32_t i)
{
    return q->buf + ((q->head + i) % q->length) * q->item_size;
}

void baton_queue_init(baton_queue_t *q, void *buf, uint32_t item_size, uint32_t length)
{
    if (buf == NULL || item_size == 0u || length == 0u) {
        baton_panic("bad queue");
    }
    q->buf = (uint8_t *)buf;
    q->item_size = item_size;
    q->length = length;
    q->count = 0u;
    q->head = 0u;
    list_init(&q->receivers);
    list_init(&q->senders);
}

baton_result_t baton_queue_send(baton_queue_t *q, const void *item, uint32_t ms)
{
    if (ms != 0u) {
        sched_require_task();           /* a handler may send, but not wait */
    }

    uint32_t m = port_enter_critical();

    if (!list_is_empty(&q->receivers)) {
        baton_task_t *r = sched_wake_first(&q->receivers);

        copy_bytes(r->xfer, item, q->item_size);
        sched_reschedule();
        port_exit_critical(m);
        return BATON_OK;
    }
    if (q->count < q->length) {
        copy_bytes(slot(q, q->count), item, q->item_size);
        q->count = q->count + 1u;
        port_exit_critical(m);
        return BATON_OK;
    }
    if (ms == 0u) {
        port_exit_critical(m);
        return BATON_TIMEOUT;
    }
    current_task->xfer = (void *)item;  /* only ever read */
    sched_wait_on(&q->senders, ms);
    port_exit_critical(m);

    return sched_wait_end();
}

baton_result_t baton_queue_receive(baton_queue_t *q, void *out, uint32_t ms)
{
    sched_require_task();

    uint32_t m = port_enter_critical();

    if (q->count != 0u) {
        copy_bytes(out, slot(q, 0u), q->item_size);
        q->head = (q->head + 1u) % q->length;
        q->count = q->count - 1u;
        if (!list_is_empty(&q->senders)) {
            /* The first waiting sender's item takes the freed slot. */
            baton_task_t *s = sched_wake_first(&q->senders);

            copy_bytes(slot(q, q->count), s->xfer, q->item_size);
            q->count = q->count + 1u;
            sched_reschedule();
        }
        port_exit_critical(m);
        return BATON_OK;
    }
    if (ms == 0u) {
        port_exit_critical(m);
        return BATON_TIMEOUT;
    }
    current_task->xfer = out;
    sched_wait_on(&q->receivers, ms);
    port_exit_critical(m);

    return sched_wait_end();
}
