#include "baton.h"
#include "detect.h"
#include "recorder.h"
#include "sampler.h"

/* Written by the task. */
static volatile uint32_t g_received;
static volatile uint32_t g_missing;
static volatile uint32_t g_dead;
static reading_t g_latest;

/* The recording: a loop, reading n is in slot n % RECORDER_LENGTH. Record writes
   it. Detect sets g_knock, and Talk clears it. */
static reading_t g_recording[RECORDER_LENGTH];
static volatile uint32_t g_knock;           /* the reading that jumped, 0 if none */
static volatile uint32_t g_armed_at = 1u;   /* the first reading since arming */

/* ---------- the task ---------- */

/* SPI clocks in 15 bytes even with nothing connected: the line then usually
   reads all 0s or all 1s. A live sensor never does, because gravity, the
   temperature and noise are all in the bytes. */
static int is_dead(const reading_t *r)
{
    uint8_t first = r->bytes[0];

    if (first != 0x00u && first != 0xFFu) {
        return 0;
    }
    for (uint32_t i = 1u; i < MPU6500_SAMPLE_LEN; i++) {
        if (r->bytes[i] != first) {
            return 0;
        }
    }
    return 1;
}

void recorder_task(void)
{
    uint32_t last = 0u;
    reading_t r;

    sampler_start();

    for (;;) {
        sampler_receive(&r);

        g_missing += r.number - last - 1u;  /* 0 when the numbers follow on */
        last = r.number;
        g_received++;

        int dead = is_dead(&r);

        if (dead) {
            g_dead++;
        }

        uint32_t m = baton_enter_critical();

        g_latest = r;
        baton_exit_critical(m);

        if (g_knock == 0u || r.number < g_knock + RECORDER_AFTER) {
            g_recording[r.number % RECORDER_LENGTH] = r;
        }
        if (!dead) {                        /* an unplugged sensor is not a knock */
            detect_offer(&r);
        }
    }
}

void recorder_counts(recorder_counts_t *c)
{
    uint32_t m = baton_enter_critical();    /* keeps the counts together */

    c->received = g_received;
    c->missing = g_missing;
    c->dead = g_dead;
    baton_exit_critical(m);
}

void recorder_latest(reading_t *r)
{
    uint32_t m = baton_enter_critical();

    *r = g_latest;
    baton_exit_critical(m);
}

/* ---------- the recording ---------- */

void recorder_knock(uint32_t number)
{
    if (g_knock == 0u && number >= g_armed_at + RECORDER_BEFORE) {
        g_knock = number;
    }
}

void recorder_arm(void)
{
    uint32_t m = baton_enter_critical();    /* Record and Detect see both change at once */

    g_armed_at = g_latest.number + 1u;
    g_knock = 0u;
    baton_exit_critical(m);
}

uint32_t recorder_knock_number(void)
{
    return g_knock;
}

int recorder_saved(void)
{
    uint32_t m = baton_enter_critical();
    int saved = g_knock != 0u && g_latest.number >= g_knock + RECORDER_AFTER - 1u;

    baton_exit_critical(m);
    return saved;
}

const reading_t *recorder_reading(uint32_t number)
{
    const reading_t *r = &g_recording[number % RECORDER_LENGTH];

    return r->number == number ? r : 0;     /* a missed reading leaves an old one here */
}
