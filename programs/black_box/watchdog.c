#include "stm32f446xx.h"
#include "watchdog.h"

/* Keys written to IWDG_KR (RM0390 20.4.1). */
#define KEY_START   0xCCCCu
#define KEY_KICK    0xAAAAu
#define KEY_UNLOCK  0x5555u                 /* lets PR and RLR be written */

/* LSI 32 kHz / 32 = 1 kHz, so one count is 1 ms (RM0390 Table 121, PR = 3).
   The LSI is only roughly 32 kHz (see the datasheet's LSI table), so the
   timeout is roughly 1 s. */
#define PRESCALE_32 3u
#define TIMEOUT_MS  1000u

static const char *g_last_reset = "unknown";

/* Every reset drives the NRST pin, so the pin flag comes with the others:
   check the specific causes first. */
static void save_reset_cause(void)
{
    uint32_t csr = RCC->CSR;

    if (csr & RCC_CSR_IWDGRSTF) {
        g_last_reset = "watchdog";
    } else if (csr & RCC_CSR_WWDGRSTF) {
        g_last_reset = "window watchdog";
    } else if (csr & RCC_CSR_LPWRRSTF) {
        g_last_reset = "low power";
    } else if (csr & RCC_CSR_SFTRSTF) {
        g_last_reset = "software";          /* also what a flash or debugger reset is */
    } else if (csr & RCC_CSR_PORRSTF) {
        g_last_reset = "power on";
    } else if (csr & RCC_CSR_BORRSTF) {
        g_last_reset = "brownout";
    } else if (csr & RCC_CSR_PINRSTF) {
        g_last_reset = "reset pin";
    }
    RCC->CSR |= RCC_CSR_RMVF;               /* flags stay until cleared: next reset starts clean */
}

void watchdog_start(void)
{
    save_reset_cause();

    /* Without this, halting the core in the debugger would let it run out. */
    DBGMCU->APB1FZ |= DBGMCU_APB1_FZ_DBG_IWDG_STOP;

    /* Start first: that turns the LSI on, and PR and RLR only take a new value
       on LSI cycles. Starting counts from 0xFFF at /4 (512 ms), plenty of time
       to set the real values. */
    IWDG->KR = KEY_START;
    IWDG->KR = KEY_UNLOCK;
    IWDG->PR = PRESCALE_32;
    IWDG->RLR = TIMEOUT_MS - 1u;
    while (IWDG->SR & (IWDG_SR_PVU | IWDG_SR_RVU)) {
        /* up to 5 LSI cycles each (RM0390 20.4.4) */
    }
    IWDG->KR = KEY_KICK;                    /* load the new count; also locks PR and RLR again */
}

void watchdog_kick(void)
{
    IWDG->KR = KEY_KICK;
}

const char *watchdog_last_reset(void)
{
    return g_last_reset;
}
