#include "baton_sem.h"
#include "internal.h"
#include "list.h"
#include "port.h"

void baton_sem_init(baton_sem_t *s)
{
    s->count = 0u;
    list_init(&s->waiters);
}

baton_result_t baton_sem_take(baton_sem_t *s, uint32_t ms)
{
    sched_require_task();

    uint32_t m = port_enter_critical();

    if (s->count != 0u) {
        s->count = 0u;
        port_exit_critical(m);
        return BATON_OK;
    }
    if (ms == 0u) {
        port_exit_critical(m);
        return BATON_TIMEOUT;
    }
    sched_wait_on(&s->waiters, ms);
    port_exit_critical(m);

    return sched_wait_end();
}

void baton_sem_give(baton_sem_t *s)
{
    uint32_t m = port_enter_critical();

    if (list_is_empty(&s->waiters)) {
        s->count = 1u;
    } else {
        sched_wake_first(&s->waiters);  /* the give is used up: count stays 0 */
        sched_reschedule();
    }
    port_exit_critical(m);
}
