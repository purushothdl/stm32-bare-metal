#include <stddef.h>
#include "stm32f4xx.h"
#include "internal.h"
#include "port.h"

/*
 * The Cortex-M4 port: starting, swapping and guarding tasks.
 *
 * The stack of a task that is not running:
 *
 *      high addresses
 *      +--------------------+  <- &stack[words]
 *      |  ...               |  the task's own use
 *      +--------------------+
 *      |  xPSR, PC, LR, R12 |  8 words pushed by the core
 *      |  R3 - R0           |
 *      +--------------------+
 *      |  R11 - R4          |  8 words pushed by PendSV
 *      +--------------------+  <- task->sp
 *      |  unused            |
 *      +--------------------+
 *      |  32-byte MPU guard |
 *      +--------------------+  <- &stack[0]
 *      low addresses
 *
 * A new task's stack is filled in the same way by hand, so the first swap to
 * it is like any other. PM0214 is ST's Cortex-M4 programming manual.
 */

/* PendSV does not save S16-S31, so tasks using the FPU would corrupt each
   other. __ARM_FP is defined by -mfloat-abi=hard and softfp, not by soft. */
#ifdef __ARM_FP
#error "Baton does not save FPU registers: build with -mfloat-abi=soft"
#endif

#define FRAME_WORDS  8u                 /* pushed by the core (PM0214 2.3.7) */
#define SW_REG_WORDS 8u                 /* R4-R11, pushed by PendSV */

/* The core's frame, lowest address first. */
enum { F_R0, F_R1, F_R2, F_R3, F_R12, F_LR, F_PC, F_XPSR };

/* The Thumb bit. A frame without it faults on return (PM0214 p.23). */
#define XPSR_THUMB 0x01000000u

/* PendSV, SysTick and every handler that calls Baton share the lowest
   priority, so none can cut into another, and a swap waits for all of them.
   The F446 has 4 priority bits, so the lowest is 15 (PM0214 p.234). */
#define SWAP_PRIORITY ((1u << __NVIC_PRIO_BITS) - 1u)

/* BASEPRI holds back that level. The bits sit at the top of the byte: 0xF0
   (PM0214 p.25). */
#define SWAP_MASK (SWAP_PRIORITY << (8u - __NVIC_PRIO_BITS))

/* A 32-byte region (SIZE 4 = 2^5 bytes) with no access: AP and TEX stay 0.
   PM0214 4.2. */
#define MPU_GUARD_RASR (MPU_RASR_XN_Msk | MPU_RASR_S_Msk | MPU_RASR_C_Msk |    \
                        (4u << MPU_RASR_SIZE_Pos) | MPU_RASR_ENABLE_Msk)

_Static_assert(BATON_IRQ_PRIORITY == SWAP_PRIORITY, "BATON_IRQ_PRIORITY must be the swap level");
_Static_assert(offsetof(struct baton_task, sp) == 0, "PendSV assembly needs sp first");

/* For the debugger: what MemManage_Handler saw. */
static volatile uint32_t mpu_cfsr;
static volatile uint32_t mpu_mmfar;

/* ---- Stack guard ------------------------------------------------------- */

static void mpu_set_guard(const uint32_t *stack_base)
{
    MPU->RASR = 0u;
    MPU->RBAR = ((uint32_t)stack_base & MPU_RBAR_ADDR_Msk) | MPU_RBAR_VALID_Msk;
    MPU->RASR = MPU_GUARD_RASR;
    __DSB();
    __ISB();
}

/* PRIVDEFENA keeps all other memory accessible as if the MPU were off. */
static void mpu_init(const uint32_t *first_stack_base)
{
    SCB->SHCSR |= SCB_SHCSR_MEMFAULTENA_Msk;
    MPU->RNR = 0u;
    mpu_set_guard(first_stack_base);
    MPU->CTRL = MPU_CTRL_PRIVDEFENA_Msk | MPU_CTRL_ENABLE_Msk;
    __DSB();
    __ISB();
}

/* A task touched its guard. */
void MemManage_Handler(void)
{
    mpu_cfsr = SCB->CFSR;
    mpu_mmfar = SCB->MMFAR;
    baton_panic("mpu stack guard");
}

/* ---- Starting ---------------------------------------------------------- */

/* Where a task function lands if it returns. */
static void task_returned(void)
{
    baton_panic("task returned");
}

/* The register values are arbitrary, just easy to recognise in a debugger. */
uint32_t *port_stack_init(uint32_t *stack, uint32_t words, void (*entry)(void))
{
    uint32_t *sp = &stack[words] - FRAME_WORDS - SW_REG_WORDS;
    uint32_t *frame = sp + SW_REG_WORDS;

    for (uint32_t i = 0u; i < SW_REG_WORDS; i++) {
        sp[i] = 0xC4u + i;              /* R4 to R11 */
    }
    frame[F_R0]   = 0xA0u;
    frame[F_R1]   = 0xA1u;
    frame[F_R2]   = 0xA2u;
    frame[F_R3]   = 0xA3u;
    frame[F_R12]  = 0xACu;
    frame[F_LR]   = (uint32_t)task_returned;
    frame[F_PC]   = (uint32_t)entry;
    frame[F_XPSR] = XPSR_THUMB;
    return sp;
}

static void dwt_init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0u;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

/* SVC starts the first task. It pops only the core's frame, so PSP skips the
   R4-R11 block. SysTick_Config() gives the tick the lowest priority. */
void port_start(uint32_t *first_sp, uint32_t sysclk_hz)
{
    uint32_t reload = sysclk_hz / BATON_TICK_HZ;

    dwt_init();
    mpu_init(current_task->stack_base);
    NVIC_SetPriority(PendSV_IRQn, SWAP_PRIORITY);
    __set_PSP((uint32_t)(first_sp + SW_REG_WORDS));
    if (reload == 0u || SysTick_Config(reload) != 0u) {
        baton_panic("systick reload");
    }
    __asm volatile ("svc 0");
}

/* LR = 0xFFFFFFFD leaves the exception into Thread mode on PSP (PM0214 Table
   18): the first task. What is left on MSP is main()'s, never used again. */
__attribute__((naked)) void SVC_Handler(void)
{
    __asm volatile (
        "ldr lr, =0xFFFFFFFD \n"
        "bx  lr              \n");
}

/* ---- Swapping ---------------------------------------------------------- */

void port_request_swap(void)
{
    SCB->ICSR = SCB_ICSR_PENDSVSET_Msk; /* PM0214 p.226 */
}

/* Called by PendSV between the old task and the new. The guard is off while
   the old stack's is checked. */
void port_on_switch(void)
{
    uint32_t start = DWT->CYCCNT;

    MPU->RASR = 0u;
    __DSB();
    task_check_stack();
    mpu_set_guard(next_task->stack_base);
    stats_on_switch(start, DWT->CYCCNT - start);
}

/* The context switch. Naked, so the compiler adds nothing that would touch
   R4-R11 before they are saved. The C call overwrites LR (which holds
   EXC_RETURN) and may overwrite R1, so both are kept on MSP across it. */
__attribute__((naked)) void PendSV_Handler(void)
{
    __asm volatile (
        "mrs    r0, psp             \n"
        "stmdb  r0!, {r4-r11}       \n"
        "ldr    r1, =current_task   \n"
        "ldr    r2, [r1]            \n"
        "str    r0, [r2]            \n"   /* current_task->sp = r0 */

        "push   {r1, lr}            \n"
        "bl     port_on_switch      \n"
        "pop    {r1, lr}            \n"

        "ldr    r3, =next_task      \n"
        "ldr    r2, [r3]            \n"
        "str    r2, [r1]            \n"   /* current_task = next_task */
        "ldr    r0, [r2]            \n"   /* r0 = current_task->sp */
        "ldmia  r0!, {r4-r11}       \n"
        "msr    psp, r0             \n"
        "bx     lr                  \n");
}

/* ---- Critical sections ------------------------------------------------- */

/* PM0214 does not say when a BASEPRI write takes effect, so the ISB makes sure
   it has. Exit needs none: a swap landing a few instructions late is expected
   (see sched_wait_end()). */
uint32_t port_enter_critical(void)
{
    uint32_t saved = __get_BASEPRI();

    __set_BASEPRI(SWAP_MASK);
    __ISB();
    return saved;
}

void port_exit_critical(uint32_t saved)
{
    __set_BASEPRI(saved);
}

/* ---- Small things ------------------------------------------------------ */

void SysTick_Handler(void)
{
    sched_tick();
}

/* IPSR is the number of the running exception, 0 in a task. */
uint32_t port_in_handler(void)
{
    return __get_IPSR();
}

void port_idle(void)
{
    __WFI();
}

uint32_t port_cycles(void)
{
    return DWT->CYCCNT;
}
