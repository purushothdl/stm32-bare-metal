#include "stm32f4xx.h"
#include "kernel.h"
#include "kernel_queue.h"

/*
 * Step 8 close-out: four checks on the queue, in one program.
 *
 * 1. A receive waking a waiting sender. P (priority 2) sends an item to q1
 *    every 100 ms and waits at most 50 ms; C (priority 1) receives one item,
 *    then sleeps 300 ms, so q1 fills. P knows q1 is full before a send
 *    (nothing can run between its check and its send: it is the top task), so
 *    p_full_tries counts the sends that had to wait, p_woken those that a
 *    receive served, p_drops those that timed out.
 *    Contract: p_full_tries == p_woken + p_drops; C sees strictly increasing
 *    seq and no corrupted item (c_bad 0); c_recv + q1.count == p_ok.
 * 2. A handler sending. Each cycle P raises EXTI line 13 six times in a row
 *    from software (EXTI->SWIER), so the handler (at KERNEL_IRQ_PRIORITY) runs
 *    six times and calls queue_send(&q4, &n, 0). H (priority 1) receives from
 *    q4 and checks the numbers are consecutive.
 *    Contract: h_trig == h_ok + h_drop; h_got + q4.count == h_ok; h_bad 0.
 *    Per burst: with H waiting, 1 item is handed over and 4 are stored, so
 *    5 are accepted and 1 is dropped; the very first burst (H not waiting yet)
 *    accepts 4 and drops 2.
 * 3. Three receivers on one queue. W1 (priority 1), W2 (priority 2) and W3
 *    (priority 1) each receive ONE item from q3 and stop. P sends 1, 2, 3 on
 *    its cycles 3, 4, 5. The waiting list is most important first, equals in
 *    arrival order: W2, W1, W3 (W2 outranks the others; W1 started waiting
 *    before W3). So the items go to W2, W1, W3.
 *    log_buf[i] = (value << 4) | receiver id: expect 0x12, 0x21, 0x33.
 * 4. A big item. Before the kernel starts, main() sends and receives a
 *    256-byte item and a 12-byte item through a queue and times each call
 *    with the DWT cycle counter (16 MHz: 16 cycles = 1 us). Contract: the
 *    256-byte copy comes back identical (big_ok 1), and the cycle counts show
 *    how long the critical section holds off the tick.
 */

#define LOG_N 8u
#define BURST 6u

typedef struct {
    uint32_t seq;
    uint32_t inv;
    uint32_t mix;
} item_t;

static item_t q1_buf[4];
static uint32_t q3_buf[4];
static uint32_t q4_buf[4];
static queue_t q1, q3, q4;

static volatile uint32_t p_attempts, p_ok, p_drops, p_full_tries, p_woken;
static volatile uint32_t c_recv, c_bad, c_gaps, c_last, c_seen_any;
static volatile uint32_t h_trig, h_ok, h_drop, h_next, h_got, h_bad, h_expect;
static volatile uint32_t log_buf[LOG_N];
static volatile uint32_t log_n;
static volatile uint32_t cyc_send_big, cyc_recv_big, cyc_send_small, cyc_recv_small;
static volatile uint32_t big_ok;

void EXTI15_10_IRQHandler(void)
{
    if ((EXTI->PR & EXTI_PR_PR13) != 0u) {
        EXTI->PR = EXTI_PR_PR13;                 /* write 1 to clear pending */
        h_trig = h_trig + 1u;
        if (queue_send(&q4, (const void *)&h_next, 0u) == QUEUE_OK) {
            h_ok = h_ok + 1u;
            h_next = h_next + 1u;
        } else {
            h_drop = h_drop + 1u;
        }
    }
}

static void led_init(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    GPIOA->MODER &= ~GPIO_MODER_MODER5;
    GPIOA->MODER |= GPIO_MODER_MODER5_0;
    GPIOA->OTYPER &= ~GPIO_OTYPER_OT5;
    GPIOA->OSPEEDR &= ~GPIO_OSPEEDR_OSPEED5;
    GPIOA->PUPDR &= ~GPIO_PUPDR_PUPD5;
}

/* Line 13 as a software interrupt only: no pin, no edge. */
static void exti_init(void)
{
    EXTI->IMR |= EXTI_IMR_MR13;
    NVIC_SetPriority(EXTI15_10_IRQn, KERNEL_IRQ_PRIORITY);
    NVIC_EnableIRQ(EXTI15_10_IRQn);
}

static void entry_p(void)
{
    uint32_t cycle = 0u;

    exti_init();
    for (;;) {
        item_t it;
        uint32_t full;

        it.seq = p_attempts;
        it.inv = ~it.seq;
        it.mix = it.seq * 7u + 1u;
        p_attempts = p_attempts + 1u;
        full = (q1.count == q1.length) ? 1u : 0u;
        if (full != 0u) {
            p_full_tries = p_full_tries + 1u;
        }
        if (queue_send(&q1, &it, 50u) == QUEUE_OK) {
            p_ok = p_ok + 1u;
            if (full != 0u) {
                p_woken = p_woken + 1u;
            }
        } else {
            p_drops = p_drops + 1u;
        }

        if (cycle >= 3u && cycle <= 5u) {
            uint32_t v = cycle - 2u;

            (void)queue_send(&q3, &v, 0u);
        }
        for (uint32_t i = 0u; i < BURST; i++) {
            EXTI->SWIER |= EXTI_SWIER_SWIER13;   /* the handler runs now */
        }
        cycle = cycle + 1u;
        kernel_delay(100u);
    }
}

static void entry_c(void)
{
    for (;;) {
        item_t it;

        (void)queue_receive(&q1, &it, KERNEL_WAIT_FOREVER);
        if (it.inv != ~it.seq || it.mix != it.seq * 7u + 1u) {
            c_bad = c_bad + 1u;
        }
        if (c_seen_any != 0u && it.seq <= c_last) {
            c_bad = c_bad + 1u;                 /* not increasing */
        } else {
            c_gaps = c_gaps + (it.seq - (c_seen_any != 0u ? c_last + 1u : 0u));
        }
        c_last = it.seq;
        c_seen_any = 1u;
        c_recv = c_recv + 1u;
        GPIOA->ODR ^= GPIO_ODR_OD5;
        kernel_delay(300u);
    }
}

static void log_item(uint32_t id, uint32_t v)
{
    uint32_t m = kernel_enter_critical();

    if (log_n < LOG_N) {
        log_buf[log_n] = (v << 4) | id;
        log_n = log_n + 1u;
    }
    kernel_exit_critical(m);
}

static void recv_once(uint32_t id)
{
    uint32_t v;

    (void)queue_receive(&q3, &v, KERNEL_WAIT_FOREVER);
    log_item(id, v);
    for (;;) {
        kernel_delay(1000u);
    }
}

static void entry_w1(void) { recv_once(1u); }
static void entry_w2(void) { recv_once(2u); }
static void entry_w3(void) { recv_once(3u); }

static void entry_h(void)
{
    for (;;) {
        uint32_t v;

        (void)queue_receive(&q4, &v, KERNEL_WAIT_FOREVER);
        if (v != h_expect) {
            h_bad = h_bad + 1u;
        }
        h_expect = v + 1u;
        h_got = h_got + 1u;
    }
}

/* Check 4: time one call, in cycles. */
static uint32_t timed_send(queue_t *q, const void *item)
{
    uint32_t t0 = DWT->CYCCNT;

    (void)queue_send(q, item, 0u);
    return DWT->CYCCNT - t0;
}

static uint32_t timed_recv(queue_t *q, void *out)
{
    uint32_t t0 = DWT->CYCCNT;

    (void)queue_receive(q, out, 0u);
    return DWT->CYCCNT - t0;
}

static void big_item_check(void)
{
    static uint8_t big_buf[2][256];
    static uint8_t small_buf[2][12];
    static queue_t qb, qs;
    uint8_t in[256], out[256];

    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0u;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

    for (uint32_t i = 0u; i < 256u; i++) {
        in[i] = (uint8_t)(i * 3u + 1u);
        out[i] = 0u;
    }
    queue_init(&qb, big_buf, 256u, 2u);
    queue_init(&qs, small_buf, 12u, 2u);

    cyc_send_big = timed_send(&qb, in);
    cyc_recv_big = timed_recv(&qb, out);
    cyc_send_small = timed_send(&qs, in);
    cyc_recv_small = timed_recv(&qs, out);

    uint32_t same = 1u;
    for (uint32_t i = 0u; i < 256u; i++) {
        if (out[i] != in[i]) {
            same = 0u;
        }
    }
    big_ok = same;
}

int main(void)
{
    led_init();
    queue_init(&q1, q1_buf, sizeof(item_t), 4u);
    queue_init(&q3, q3_buf, sizeof(uint32_t), 4u);
    queue_init(&q4, q4_buf, sizeof(uint32_t), 4u);
    big_item_check();
    kernel_task_create(entry_p, 2u);
    kernel_task_create(entry_c, 1u);
    kernel_task_create(entry_w1, 1u);
    kernel_task_create(entry_w2, 2u);
    kernel_task_create(entry_w3, 1u);
    kernel_task_create(entry_h, 1u);
    kernel_start();                     /* does not return */
}
