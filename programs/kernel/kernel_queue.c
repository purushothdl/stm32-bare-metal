#include <stddef.h>
#include "kernel.h"
#include "kernel_queue.h"
#include "kernel_private.h"
#include "port.h"

/*
 * The queue (see kernel_queue.h). It waits and wakes through the same
 * sched_* helpers as the semaphore; what is new is the item that travels with
 * the wake.
 *
 * Contract: the item of a waiting task is reached through task_t.xfer: a
 * receiver's xfer is where its item must be written, a sender's is where its
 * item is read from. The waker does the copy, inside the critical section,
 * before the waiter runs again; so a woken receiver always finds its item
 * already in its buffer, whatever ran in between. That holds because a
 * receiver waits only while the ring is empty and a sender only while it is
 * full, which every path below keeps true.
 */

void queue_init(queue_t *q, void *buf, uint32_t item_size, uint32_t length)
{
    if (buf == NULL || item_size == 0u || length == 0u) {
        kernel_panic("bad queue");
    }
    q->buf = (uint8_t *)buf;
    q->item_size = item_size;
    q->length = length;
    q->count = 0u;
    q->head = 0u;
    list_init(&q->receivers);
    list_init(&q->senders);
}

static void copy_bytes(void *dst, const void *src, uint32_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;

    while (n-- != 0u) {
        *d++ = *s++;
    }
}

/* Where item number i (counted from the oldest) lives in the ring. */
static uint8_t *slot(const queue_t *q, uint32_t i)
{
    return q->buf + ((q->head + i) % q->length) * q->item_size;
}

queue_result_t queue_send(queue_t *q, const void *item, uint32_t ms)
{
    if (ms != 0u) {
        sched_require_task();          /* a handler may send, but not wait */
    }

    uint32_t m = port_enter_critical();

    if (!list_is_empty(&q->receivers)) {
        /* The ring is empty (rule): give the item to the first receiver. */
        task_t *r = sched_wake_first(&q->receivers);

        copy_bytes(r->xfer, item, q->item_size);
        sched_reschedule();            /* a receiver that outranks us runs at once */
        port_exit_critical(m);
        return QUEUE_OK;
    }
    if (q->count < q->length) {
        copy_bytes(slot(q, q->count), item, q->item_size);
        q->count = q->count + 1u;
        port_exit_critical(m);
        return QUEUE_OK;
    }
    if (ms == 0u) {
        port_exit_critical(m);
        return QUEUE_TIMEOUT;          /* full and not willing to wait */
    }

    current_task->xfer = (void *)item; /* read-only: only ever copied from */
    sched_wait_on(&q->senders, ms);
    port_exit_critical(m);

    return sched_wait_end() != 0u ? QUEUE_TIMEOUT : QUEUE_OK;
}

queue_result_t queue_receive(queue_t *q, void *out, uint32_t ms)
{
    sched_require_task();

    uint32_t m = port_enter_critical();

    if (q->count != 0u) {
        copy_bytes(out, slot(q, 0u), q->item_size);
        q->head = (q->head + 1u) % q->length;
        q->count = q->count - 1u;
        if (!list_is_empty(&q->senders)) {
            /* A slot just freed and the ring was full: the first sender's item
               goes into it, and that sender is done. */
            task_t *s = sched_wake_first(&q->senders);

            copy_bytes(slot(q, q->count), s->xfer, q->item_size);
            q->count = q->count + 1u;
            sched_reschedule();
        }
        port_exit_critical(m);
        return QUEUE_OK;
    }
    if (ms == 0u) {
        port_exit_critical(m);
        return QUEUE_TIMEOUT;          /* empty and not willing to wait */
    }

    current_task->xfer = out;
    sched_wait_on(&q->receivers, ms);
    port_exit_critical(m);

    return sched_wait_end() != 0u ? QUEUE_TIMEOUT : QUEUE_OK;
}
