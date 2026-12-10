#include "stm32f4xx.h"
#include "kernel.h"
#include "kernel_queue.h"

/*
 * Tagged-event queue demo: one worker task listening to multiple event
 * sources through a single queue_t (no queue sets needed).
 *
 * Three producers push `app_event_t` structs into `evt_q`:
 *   - sensor_task (prio 2, every 50 ms)  -> EVT_SENSOR
 *   - btn_task    (prio 3, every 170 ms) -> EVT_BUTTON
 *   - timer_task  (prio 1, every 250 ms) -> EVT_HEARTBEAT
 *
 * worker_task (prio 4, highest) blocks on queue_receive(&evt_q, &evt, 300)
 * and dispatches on evt.type. Because producers send with ms == 0 (the same
 * pattern an ISR at KERNEL_IRQ_PRIORITY uses), they never block on a full
 * queue and `dropped` counts any overflow.
 */

#define SYSCLK_HZ    16000000u
#define STACK_WORDS  128u
#define EVT_Q_LEN    8u

typedef enum {
    EVT_SENSOR,
    EVT_BUTTON,
    EVT_HEARTBEAT
} evt_type_t;

typedef struct {
    evt_type_t type;
    uint32_t   arg;
} app_event_t;

static uint32_t stack_worker[STACK_WORDS] __attribute__((aligned(32)));
static uint32_t stack_sensor[STACK_WORDS] __attribute__((aligned(32)));
static uint32_t stack_btn[STACK_WORDS]    __attribute__((aligned(32)));
static uint32_t stack_timer[STACK_WORDS]  __attribute__((aligned(32)));

static queue_t evt_q;
static app_event_t evt_buf[EVT_Q_LEN];

static volatile uint32_t sensor_rx, btn_rx, hb_rx, rx_timeouts, dropped;
static volatile uint32_t last_sensor, last_btn, last_hb_tick;

static void led_init(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    GPIOA->MODER &= ~GPIO_MODER_MODER5;
    GPIOA->MODER |= GPIO_MODER_MODER5_0;
    GPIOA->OTYPER &= ~GPIO_OTYPER_OT5;
    GPIOA->OSPEEDR &= ~GPIO_OSPEEDR_OSPEED5;
    GPIOA->PUPDR &= ~GPIO_PUPDR_PUPD5;
}

static void delay_until(uint32_t target)
{
    int32_t rem = (int32_t)(target - kernel_ticks());

    if (rem > 0) {
        kernel_delay((uint32_t)rem);
    }
}

static void send_event(evt_type_t type, uint32_t arg)
{
    app_event_t evt = { .type = type, .arg = arg };

    if (queue_send(&evt_q, &evt, 0u) != QUEUE_OK) {
        dropped = dropped + 1u;
    }
}

static void entry_sensor(void)
{
    uint32_t next = 50u;
    uint32_t sample = 0u;

    for (;;) {
        delay_until(next);
        sample = sample + 1u;
        send_event(EVT_SENSOR, sample);
        next = next + 50u;
    }
}

static void entry_btn(void)
{
    uint32_t next = 170u;
    uint32_t presses = 0u;

    for (;;) {
        delay_until(next);
        presses = presses + 1u;
        send_event(EVT_BUTTON, presses);
        next = next + 170u;
    }
}

static void entry_timer(void)
{
    uint32_t next = 250u;

    for (;;) {
        delay_until(next);
        send_event(EVT_HEARTBEAT, kernel_ticks());
        next = next + 250u;
    }
}

static void entry_worker(void)
{
    app_event_t evt;

    for (;;) {
        if (queue_receive(&evt_q, &evt, 300u) == QUEUE_TIMEOUT) {
            rx_timeouts = rx_timeouts + 1u;
            continue;
        }
        switch (evt.type) {
        case EVT_SENSOR:
            last_sensor = evt.arg;
            sensor_rx = sensor_rx + 1u;
            break;
        case EVT_BUTTON:
            last_btn = evt.arg;
            btn_rx = btn_rx + 1u;
            GPIOA->ODR ^= GPIO_ODR_OD5;
            break;
        case EVT_HEARTBEAT:
            last_hb_tick = evt.arg;
            hb_rx = hb_rx + 1u;
            break;
        }
    }
}

int main(void)
{
    led_init();
    queue_init(&evt_q, evt_buf, sizeof(app_event_t), EVT_Q_LEN);
    kernel_task_create("worker", entry_worker, 4u, stack_worker, STACK_WORDS);
    kernel_task_create("btn",    entry_btn,    3u, stack_btn,    STACK_WORDS);
    kernel_task_create("sensor", entry_sensor, 2u, stack_sensor, STACK_WORDS);
    kernel_task_create("timer",  entry_timer,  1u, stack_timer,  STACK_WORDS);
    kernel_start(SYSCLK_HZ);            /* does not return */
}
