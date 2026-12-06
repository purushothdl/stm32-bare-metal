#include "stm32f4xx.h"
#include "kernel.h"
#include "kernel_queue.h"

/*
 * Step 8b: the queue, two tests in one program.
 *
 * Test 1, fill and block. P (priority 2) sends an item to q1 every 100 ms,
 * waiting at most 50 ms for room. C (priority 1) receives, then sleeps 300 ms,
 * so the 4-slot queue fills, P blocks, and some sends time out. An item is
 * 12 bytes: seq, ~seq, seq * 7 + 1; seq counts every ATTEMPT, so a timed-out
 * send leaves a gap.
 * Contract: C sees strictly increasing seq; no item is corrupted (c_bad 0);
 * every gap in what C sees is a send that timed out, so
 *   p_ok + p_drops == seq attempted,  c_recv + q1.count (+1 if P waits) == p_ok.
 *
 * Test 2, hand-off and order. R1 and R2 (priority 1) both wait forever on an
 * empty q2; P also sends a counter to q2 every cycle (ms 0). Each item goes
 * straight to the longest-waiting receiver, so they alternate: R1, R2, R1, ...
 * log_buf[i] = (value << 4) | receiver id, for the first LOG_N items.
 *
 * Read with the debugger: the counters, q1, q2, log_n, log_buf and the task
 * records (tasks in creation order: P, C, R1, R2).
 */

#define LOG_N 32u

typedef struct {
    uint32_t seq;
    uint32_t inv;
    uint32_t mix;
} item_t;

static item_t q1_buf[4];
static uint32_t q2_buf[4];
static queue_t q1;
static queue_t q2;

static volatile uint32_t p_attempts, p_ok, p_drops, q2_drops;
static volatile uint32_t c_recv, c_bad, c_gaps, c_last, c_seen_any;
static volatile uint32_t r1_n, r2_n;
static volatile uint32_t log_buf[LOG_N];
static volatile uint32_t log_n;

static void led_init(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    GPIOA->MODER &= ~GPIO_MODER_MODER5;
    GPIOA->MODER |= GPIO_MODER_MODER5_0;
    GPIOA->OTYPER &= ~GPIO_OTYPER_OT5;
    GPIOA->OSPEEDR &= ~GPIO_OSPEEDR_OSPEED5;
    GPIOA->PUPDR &= ~GPIO_PUPDR_PUPD5;
}

static void entry_p(void)
{
    uint32_t n2 = 0u;

    for (;;) {
        item_t it;

        it.seq = p_attempts;
        it.inv = ~it.seq;
        it.mix = it.seq * 7u + 1u;
        p_attempts = p_attempts + 1u;
        if (queue_send(&q1, &it, 50u) == QUEUE_OK) {
            p_ok = p_ok + 1u;
        } else {
            p_drops = p_drops + 1u;
        }
        if (queue_send(&q2, &n2, 0u) == QUEUE_OK) {
            n2 = n2 + 1u;
        } else {
            q2_drops = q2_drops + 1u;
        }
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

static void entry_r1(void)
{
    for (;;) {
        uint32_t v;

        (void)queue_receive(&q2, &v, KERNEL_WAIT_FOREVER);
        log_item(1u, v);
        r1_n = r1_n + 1u;
    }
}

static void entry_r2(void)
{
    for (;;) {
        uint32_t v;

        (void)queue_receive(&q2, &v, KERNEL_WAIT_FOREVER);
        log_item(2u, v);
        r2_n = r2_n + 1u;
    }
}

int main(void)
{
    led_init();
    queue_init(&q1, q1_buf, sizeof(item_t), 4u);
    queue_init(&q2, q2_buf, sizeof(uint32_t), 4u);
    kernel_task_create(entry_p, 2u);
    kernel_task_create(entry_c, 1u);
    kernel_task_create(entry_r1, 1u);
    kernel_task_create(entry_r2, 1u);
    kernel_start();                     /* does not return */
}
