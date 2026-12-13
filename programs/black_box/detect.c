#include "baton.h"
#include "baton_queue.h"
#include "detect.h"
#include "imu_values.h"
#include "recorder.h"
#include "stuck.h"

#define TRAY_LENGTH     16u                 /* so Detect may be about 16 ms late */

static baton_queue_t g_detect_tray;         /* Record fills it, Detect empties it */
static reading_t g_detect_tray_items[TRAY_LENGTH];

static volatile uint32_t g_dropped;         /* written by Record */
static volatile uint32_t g_offered;         /* written by Record: copies put in the tray */
static volatile uint32_t g_taken;           /* written by Detect: copies taken out */
static volatile uint32_t g_biggest;         /* raised by Detect, cleared by the reader */

void detect_init(void)
{
    baton_queue_init(&g_detect_tray, g_detect_tray_items, sizeof(reading_t), TRAY_LENGTH);
}

void detect_offer(const reading_t *r)
{
    if (baton_queue_send(&g_detect_tray, r, 0u) == BATON_OK) {
        g_offered++;
    } else {
        g_dropped++;
    }
}

static uint32_t jump_mg(const imu_values_t *a, const imu_values_t *b)
{
    uint32_t sum = 0u;

    for (uint32_t i = 0u; i < 3u; i++) {
        int32_t change = b->accel_mg[i] - a->accel_mg[i];

        sum += (uint32_t)(change < 0 ? -change : change);
    }
    return sum;
}

void detect_task(void)
{
    uint32_t last_number = 0u;
    static imu_values_t last;               /* static: no libc here to zero a local one */

    for (;;) {
        reading_t r;
        imu_values_t now;

        (void)baton_queue_receive(&g_detect_tray, &r, BATON_WAIT_FOREVER);
        g_taken++;
        stuck_here(STUCK_DETECT);
        imu_decode(r.bytes, SAMPLER_RANGE, &now);

        /* Only neighbours are compared: over a gap (the first reading, or a
           sensor that was unplugged) any change could be slow movement. */
        if (last_number != 0u && r.number == last_number + 1u) {
            uint32_t jump = jump_mg(&last, &now);

            if (jump > g_biggest) {
                g_biggest = jump;
            }
            if (jump >= KNOCK_MG) {
                recorder_knock(r.number);
            }
        }
        last_number = r.number;
        last = now;
    }
}

uint32_t detect_take_biggest(void)
{
    uint32_t m = baton_enter_critical();    /* or a jump between the two lines is lost */
    uint32_t biggest = g_biggest;

    g_biggest = 0u;
    baton_exit_critical(m);
    return biggest;
}

uint32_t detect_dropped(void)
{
    return g_dropped;
}

/* Each count has one writer, so reading them needs no lock. Read taken first:
   offered can only grow after it, so waiting never comes out below 0. */
void detect_progress(uint32_t *taken, uint32_t *waiting)
{
    uint32_t t = g_taken;

    *taken = t;
    *waiting = g_offered - t;
}
