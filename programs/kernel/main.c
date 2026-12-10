#include "stm32f4xx.h"
#include "kernel.h"

/*
 * 32-bit task notifications demo: one worker task listening to multiple event
 * sources without any queue or semaphore objects.
 *
 * Three producers set bits in worker_task's notification word:
 *   - sensor_task (prio 2, every 50 ms)  -> BIT_SENSOR    (bit 0)
 *   - btn_task    (prio 3, every 170 ms) -> BIT_BUTTON    (bit 1)
 *   - timer_task  (prio 1, every 250 ms) -> BIT_HEARTBEAT (bit 2)
 *
 * worker_task (prio 4, highest) blocks on kernel_notify_wait(300u). When one
 * or more bits are set, it receives the OR'd mask and handles each set bit.
 */

#define SYSCLK_HZ     16000000u
#define STACK_WORDS   128u

#define BIT_SENSOR    (1u << 0)
#define BIT_BUTTON    (1u << 1)
#define BIT_HEARTBEAT (1u << 2)

static uint32_t stack_worker[STACK_WORDS] __attribute__((aligned(32)));
static uint32_t stack_sensor[STACK_WORDS] __attribute__((aligned(32)));
static uint32_t stack_btn[STACK_WORDS]    __attribute__((aligned(32)));
static uint32_t stack_timer[STACK_WORDS]  __attribute__((aligned(32)));

static kernel_task_t *worker_task;

static volatile uint32_t sensor_rx, btn_rx, hb_rx, rx_timeouts;
static volatile uint32_t sensor_latest;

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

static void entry_sensor(void)
{
    uint32_t next = 50u;
    uint32_t sample = 0u;

    for (;;) {
        delay_until(next);
        sample = sample + 1u;
        sensor_latest = sample;
        kernel_notify(worker_task, BIT_SENSOR);
        next = next + 50u;
    }
}

static void entry_btn(void)
{
    uint32_t next = 170u;

    for (;;) {
        delay_until(next);
        kernel_notify(worker_task, BIT_BUTTON);
        next = next + 170u;
    }
}

static void entry_timer(void)
{
    uint32_t next = 250u;

    for (;;) {
        delay_until(next);
        kernel_notify(worker_task, BIT_HEARTBEAT);
        next = next + 250u;
    }
}

static void entry_worker(void)
{
    for (;;) {
        uint32_t ev = kernel_notify_wait(300u);

        if (ev == 0u) {
            rx_timeouts = rx_timeouts + 1u;
            continue;
        }
        if ((ev & BIT_SENSOR) != 0u) {
            sensor_rx = sensor_rx + 1u;
        }
        if ((ev & BIT_BUTTON) != 0u) {
            btn_rx = btn_rx + 1u;
            GPIOA->ODR ^= GPIO_ODR_OD5;
        }
        if ((ev & BIT_HEARTBEAT) != 0u) {
            hb_rx = hb_rx + 1u;
        }
    }
}

int main(void)
{
    led_init();
    worker_task = kernel_task_create("worker", entry_worker, 4u, stack_worker, STACK_WORDS);
    kernel_task_create("btn",    entry_btn,    3u, stack_btn,    STACK_WORDS);
    kernel_task_create("sensor", entry_sensor, 2u, stack_sensor, STACK_WORDS);
    kernel_task_create("timer",  entry_timer,  1u, stack_timer,  STACK_WORDS);
    kernel_start(SYSCLK_HZ);            /* does not return */
}
