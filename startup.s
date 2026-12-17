.syntax unified
.cpu cortex-m4
.thumb

.extern main
.extern _sidata
.extern _sdata
.extern _edata
.extern _sbss
.extern _ebss

.section .isr_vector, "a", %progbits
.align 2
.word _estack                /* 0x00  initial stack pointer  */
.word Reset_Handler          /* 0x04  reset                  */
.word Default_Handler        /* 0x08  NMI                    */
.word HardFault_Handler      /* 0x0C  HardFault              */
.word MemManage_Handler      /* 0x10  MemManage              */
.word Default_Handler        /* 0x14  BusFault               */
.word Default_Handler        /* 0x18  UsageFault             */
.word Default_Handler        /* 0x1C  reserved               */
.word Default_Handler        /* 0x20  reserved               */
.word Default_Handler        /* 0x24  reserved               */
.word Default_Handler        /* 0x28  reserved               */
.word SVC_Handler            /* 0x2C  SVCall                 */
.word Default_Handler        /* 0x30  DebugMonitor           */
.word Default_Handler        /* 0x34  reserved               */
.word PendSV_Handler         /* 0x38  PendSV                 */
.word SysTick_Handler        /* 0x3C  SysTick (exception 15) */

/* Peripheral IRQs: exception number = IRQ + 16, so IRQ n lives at 0x40 + 4n. */
.rept 29                     /* 0x40..0xB0  IRQ 0..28 (no handler yet) */
.word Default_Handler
.endr
.word TIM3_IRQHandler        /* 0xB4  TIM3 (IRQ 29) */
.word Default_Handler        /* 0xB8  IRQ 30 (no handler yet) */
.word Default_Handler        /* 0xBC  IRQ 31 (no handler yet) */
.word I2C1_ER_IRQHandler     /* 0xC0  I2C1 error (IRQ 32) */
.rept 4                      /* 0xC4..0xD0  IRQ 33..36 (no handler yet) */
.word Default_Handler
.endr
.word USART1_IRQHandler      /* 0xD4  USART1 (IRQ 37) */
.word USART2_IRQHandler      /* 0xD8  USART2 (IRQ 38) */
.word Default_Handler        /* 0xDC  IRQ 39 (no handler yet) */
.word EXTI15_10_IRQHandler   /* 0xE0  EXTI15_10 (IRQ 40) */
.rept 6                      /* 0xE4..0xF8  IRQ 41..46 (no handler yet) */
.word Default_Handler
.endr
.word DMA1_Stream7_IRQHandler /* 0xFC  DMA1 stream 7 (IRQ 47) */
.word Default_Handler        /* 0x100 IRQ 48 (no handler yet) */
.word Default_Handler        /* 0x104 IRQ 49 (no handler yet) */
.word TIM5_IRQHandler        /* 0x108 TIM5 (IRQ 50) */
.rept 3                      /* 0x10C..0x114  IRQ 51..53 (no handler yet) */
.word Default_Handler
.endr
.word TIM6_DAC_IRQHandler    /* 0x118 TIM6 and DAC (IRQ 54) */
.word Default_Handler        /* 0x11C IRQ 55 (no handler yet) */
.word DMA2_Stream0_IRQHandler /* 0x120 DMA2 stream 0 (IRQ 56) */
.word Default_Handler        /* 0x124 IRQ 57 (no handler yet) */
.word DMA2_Stream2_IRQHandler /* 0x128 DMA2 stream 2 (IRQ 58) */

.section .text.Reset_Handler, "ax", %progbits
.thumb_func
.global Reset_Handler
.type Reset_Handler, %function
Reset_Handler:
    /* Copy initialized data from Flash to SRAM. */
    ldr r0, =_sidata
    ldr r1, =_sdata
    ldr r2, =_edata
1:
    cmp r1, r2
    bcs 2f
    ldr r3, [r0], #4
    str r3, [r1], #4
    b 1b

    /* Clear the zero-initialized data section. */
2:
    ldr r1, =_sbss
    ldr r2, =_ebss
    movs r3, #0
3:
    cmp r1, r2
    bcs 4f
    str r3, [r1], #4
    b 3b

4:
    bl main
5:
    b 5b
.size Reset_Handler, . - Reset_Handler

.section .text.Default_Handler, "ax", %progbits
.thumb_func
.global Default_Handler
.type Default_Handler, %function
Default_Handler:
    b Default_Handler
.size Default_Handler, . - Default_Handler

/* A program may define a real SysTick_Handler; if it does not, this weak
   default is used so every program links. */
.weak SysTick_Handler
.thumb_set SysTick_Handler, Default_Handler

/* SVCall (exception 11): the kernel program uses it to start its first task. */
.weak SVC_Handler
.thumb_set SVC_Handler, Default_Handler

/* PendSV (exception 14): the kernel program swaps tasks here. */
.weak PendSV_Handler
.thumb_set PendSV_Handler, Default_Handler

/* Same weak-default trick for EXTI15_10 (IRQ 40) and USART2 (IRQ 38). */
.weak EXTI15_10_IRQHandler
.thumb_set EXTI15_10_IRQHandler, Default_Handler

.weak USART2_IRQHandler
.thumb_set USART2_IRQHandler, Default_Handler

.weak TIM5_IRQHandler
.thumb_set TIM5_IRQHandler, Default_Handler

.weak DMA2_Stream0_IRQHandler
.thumb_set DMA2_Stream0_IRQHandler, Default_Handler

.weak TIM3_IRQHandler
.thumb_set TIM3_IRQHandler, Default_Handler

.weak USART1_IRQHandler
.thumb_set USART1_IRQHandler, Default_Handler

.weak DMA2_Stream2_IRQHandler
.thumb_set DMA2_Stream2_IRQHandler, Default_Handler

.weak I2C1_ER_IRQHandler
.thumb_set I2C1_ER_IRQHandler, Default_Handler

.weak DMA1_Stream7_IRQHandler
.thumb_set DMA1_Stream7_IRQHandler, Default_Handler

.weak TIM6_DAC_IRQHandler
.thumb_set TIM6_DAC_IRQHandler, Default_Handler

/* Only programs that need fault reports define HardFault_Handler. */
.weak HardFault_Handler
.thumb_set HardFault_Handler, Default_Handler

/* Only programs that enable MPU / MemManage define MemManage_Handler. */
.weak MemManage_Handler
.thumb_set MemManage_Handler, Default_Handler
