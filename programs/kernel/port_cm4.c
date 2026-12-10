#include <stddef.h>
#include "stm32f4xx.h"
#include "kernel.h"
#include "port.h"
#include "kernel_private.h"

/*
 * Cortex-M4 port: how tasks are started, swapped and protected.
 *
 * What a task's stack holds while the task is NOT running:
 *
 *      stack[]  (grows down, high addresses at the bottom)
 *      +----------------------+  <- stack[0]  (lowest address)
 *      |  unused              |
 *      +----------------------+  <- task.sp   (PendSV loads PSP from here)
 *      |  R4  ...  R11        |  8 words pushed by PendSV (software)
 *      +----------------------+
 *      |  R0-R3, R12, LR,     |  8 words pushed by the core (hardware)
 *      |  PC, xPSR            |
 *      +----------------------+  <- stack[words], the top
 *
 * A brand-new task gets the same picture by hand, so the first swap into it
 * looks exactly like resuming a task that was swapped out before.
 *
 * Shared state: current_task and next_task are written by the scheduler
 * (SysTick or a task inside a critical section) and by PendSV. SysTick and
 * PendSV have the same priority, so they never run at the same time.
 */

/* PendSV saves R4-R11 but not S16-S31, so a build that lets the compiler use
   the FPU would let tasks corrupt each other's floats. __ARM_FP is defined by
   -mfloat-abi=hard and softfp, not by soft. */
#ifdef __ARM_FP
#error "the kernel does not save FPU registers: build with -mfloat-abi=soft"
#endif

/* ---- Cortex-M4 facts (PM0214) ---------------------------------------- */

#define FRAME_WORDS  8u                /* pushed by the core: 2.3.7 */
#define SW_REG_WORDS 8u                /* R4-R11, pushed by PendSV */

/* Hardware frame word order, lowest address first. */
enum { F_R0, F_R1, F_R2, F_R3, F_R12, F_LR, F_PC, F_XPSR };

/* xPSR bit 24 is the Thumb bit. A frame with it clear faults on return
   (PM0214 p.23). */
#define XPSR_THUMB   0x01000000u

/* EXC_RETURN 0xFFFFFFFD: return to Thread mode, pop the frame from PSP, keep
   running on PSP (PM0214 Table 18). Kept as text so the asm below can use it. */
#define EXC_RETURN_THREAD_PSP_STR "0xFFFFFFFD"

/* PendSV must be the lowest priority. The F446 implements 4 priority bits
   (__NVIC_PRIO_BITS), so 15 is the lowest. SHPR3.PRI_14, PM0214 p.234.
   SysTick_Config() puts SysTick at the same lowest priority. */
#define SWAP_PRIORITY ((1u << __NVIC_PRIO_BITS) - 1u)

/* The priority kernel.h tells interrupt handlers to use must be the swap level. */
_Static_assert(KERNEL_IRQ_PRIORITY == SWAP_PRIORITY, "KERNEL_IRQ_PRIORITY must be the swap level");

/* BASEPRI blocks every exception whose priority value is >= BASEPRI (PM0214
   p.25). Only bits 7:4 are implemented, so level 15 is written as 0xF0. That
   level is SysTick's and PendSV's, the only things that can swap tasks. */
#define SWAP_MASK (SWAP_PRIORITY << (8u - __NVIC_PRIO_BITS))

/* SysTick_Config() writes STK_LOAD = N-1, selects the processor clock and
   enables the counter and its interrupt (PM0214 4.5.1, 4.5.2). */

/* MPU Region 0: 32-byte no-access guard at the bottom of the active task's
   stack (PM0214 4.2, Table 41-43). SIZE=4 -> 2^(4+1)=32 B; AP=0 -> No access;
   XN=1; Internal SRAM attributes (TEX=0, C=1, B=0, S=1); SRD=0. */
#define MPU_GUARD_RASR (MPU_RASR_XN_Msk | (0u << MPU_RASR_AP_Pos) |            \
                        (0u << MPU_RASR_TEX_Pos) | MPU_RASR_S_Msk |            \
                        MPU_RASR_C_Msk | (4u << MPU_RASR_SIZE_Pos) |           \
                        MPU_RASR_ENABLE_Msk)

static volatile uint32_t mpu_cfsr  __attribute__((used));
static volatile uint32_t mpu_mmfar __attribute__((used));

_Static_assert(offsetof(task_t, sp) == 0, "PendSV assembly needs sp first");

static void dwt_init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0u;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

uint32_t port_cycles(void)
{
    return DWT->CYCCNT;
}

static void mpu_set_guard(const uint32_t *stack_base)
{
    MPU->RASR = 0u;
    MPU->RBAR = ((uint32_t)stack_base & MPU_RBAR_ADDR_Msk) |
                MPU_RBAR_VALID_Msk | 0u;
    MPU->RASR = MPU_GUARD_RASR;
    __DSB();
    __ISB();
}

static void mpu_init(const uint32_t *first_stack_base)
{
    SCB->SHCSR |= SCB_SHCSR_MEMFAULTENA_Msk;
    MPU->RNR = 0u;
    mpu_set_guard(first_stack_base);
    MPU->CTRL = MPU_CTRL_PRIVDEFENA_Msk | MPU_CTRL_ENABLE_Msk;
    __DSB();
    __ISB();
}

/* Called by PendSV after saving current_task->sp: disable Region 0 so
   kernel_check_stack() can inspect the outgoing stack's bottom words, then
   arm Region 0 for the incoming task and account CPU cycles. */
void port_on_switch(void)
{
    uint32_t t0 = DWT->CYCCNT;

    MPU->RASR = 0u;
    __DSB();
    kernel_check_stack();
    mpu_set_guard(next_task->stack_base);
    kernel_account_switch(t0, DWT->CYCCNT - t0);
}

/* ---- Setup ------------------------------------------------------------ */

/* Where a task function lands if it returns: its first frame's LR. */
static void task_returned(void)
{
    kernel_panic("task returned");
}

/* Build the stack of a task that has never run: the hardware frame at the
   top, and below it the R4-R11 block PendSV will pop on the first swap in.
   Registers hold recognisable values so the debugger shows the pops worked. */
uint32_t *port_stack_init(uint32_t *stack, uint32_t words, void (*entry)(void))
{
    uint32_t *sp = &stack[words] - FRAME_WORDS - SW_REG_WORDS;
    uint32_t *frame = sp + SW_REG_WORDS;

    for (uint32_t i = 0; i < SW_REG_WORDS; i++) {
        sp[i] = 0xC4u + i;                 /* R4..R11 */
    }

    frame[F_R0]   = 0xA0u;
    frame[F_R1]   = 0xA1u;
    frame[F_R2]   = 0xA2u;
    frame[F_R3]   = 0xA3u;
    frame[F_R12]  = 0xACu;
    frame[F_LR]   = (uint32_t)task_returned;  /* tasks must not return */
    frame[F_PC]   = (uint32_t)entry;
    frame[F_XPSR] = XPSR_THUMB;

    return sp;
}

/* The first task is started by SVC, not by PendSV, so its R4-R11 block is
   skipped: PSP points at the hardware frame. */
void port_start(uint32_t *first_sp, uint32_t sysclk_hz)
{
    uint32_t reload = sysclk_hz / KERNEL_TICK_HZ;

    dwt_init();
    mpu_init(current_task->stack_base);
    NVIC_SetPriority(PendSV_IRQn, SWAP_PRIORITY);
    __set_PSP((uint32_t)(first_sp + SW_REG_WORDS));
    if (reload == 0u || SysTick_Config(reload) != 0u) {
        kernel_panic("systick reload");
    }
    __asm volatile ("svc 0");
}

void port_request_swap(void)
{
    SCB->ICSR = SCB_ICSR_PENDSVSET_Msk;      /* PM0214 p.226 */
}

/* IPSR holds the number of the running exception, 0 in Thread mode (a task). */
uint32_t port_in_handler(void)
{
    return __get_IPSR();
}

void port_idle(void)
{
    __WFI();
}

/* ---- Critical section ------------------------------------------------- */

/* Returns the previous BASEPRI so that exit can restore it, not clear it. The
   "memory" clobber inside __set_BASEPRI keeps the compiler from moving the
   protected accesses out of the section. PM0214 does not say when a BASEPRI
   write takes effect relative to the next instruction (MSR, p.187; BASEPRI,
   p.25), so the ISB (p.185: flushes the pipeline, later instructions are
   fetched again) is kept as the conservative choice: it costs a few cycles.
   Exit has no ISB: the swap pended while masked may land a few instructions
   late, and kernel_delay's wait loop covers that. */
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

/* ---- Exception handlers ----------------------------------------------- */

/* SVC_Handler: nothing is saved or switched. It only chooses how to leave the
   exception: with LR = 0xFFFFFFFD the core pops the frame from PSP. The 8 words
   the SVC itself pushed on MSP are abandoned, harmless as main() never runs
   again. Naked: no compiler prologue touching LR or the stack. */
__attribute__((naked)) void SVC_Handler(void)
{
    __asm volatile (
        "ldr lr, =" EXC_RETURN_THREAD_PSP_STR "\n"
        "bx  lr \n");
}

/* The tick: the scheduler does the work, in kernel.c. */
void SysTick_Handler(void)
{
    kernel_tick();
}

/* MemManage_Handler: fires immediately when a task touches its 32-byte MPU
   stack guard (even on a single instruction past the boundary). */
void MemManage_Handler(void)
{
    mpu_cfsr  = SCB->CFSR;
    mpu_mmfar = SCB->MMFAR;
    kernel_panic("mpu stack guard");
}

/* PendSV_Handler: the context switch. Naked, so the compiler adds no code that
   would touch R4-R11 before they are saved. It calls one C function,
   port_on_switch, after they are saved. That call overwrites LR, which holds
   EXC_RETURN (0xFFFFFFFD, a task in Thread mode on PSP), and may overwrite
   R0-R3, so LR and R1 are kept on MSP across it.
     save:    push R4-R11 on the old task's stack, then store the LOWERED
              pointer in old->sp (after the push, or the block would be lost)
     hook:    port_on_switch: stack check, MPU guard, CPU time
     switch:  current_task = next_task
     restore: load PSP from new->sp, pop R4-R11 from it
   then bx lr: the core pops the new task's hardware frame and it resumes. */
__attribute__((naked)) void PendSV_Handler(void)
{
    __asm volatile (
        "mrs    r0, psp             \n"
        "stmdb  r0!, {r4-r11}       \n"
        "ldr    r1, =current_task   \n"
        "ldr    r2, [r1]            \n"
        "str    r0, [r2]            \n"   /* current_task->sp = r0 */
        "push   {r1, lr}            \n"   /* preserve &current_task + EXC_RETURN (8-byte aligned) */
        "bl     port_on_switch      \n"
        "pop    {r1, lr}            \n"
        "ldr    r3, =next_task      \n"
        "ldr    r2, [r3]            \n"
        "str    r2, [r1]            \n"   /* current_task = next_task */
        "ldr    r0, [r2]            \n"   /* r0 = new task's saved sp */
        "ldmia  r0!, {r4-r11}       \n"
        "msr    psp, r0             \n"
        "bx     lr                  \n");
}
