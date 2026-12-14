.syntax unified
.cpu cortex-a15
.arm

.section .text.boot, "ax"
.global _start
.type _start, %function

_start:
    /* Establish a private stack before entering C. */
    ldr sp, =__stack_top

    /* Clear .bss using 32-bit stores. */
    ldr r0, =__bss_start
    ldr r1, =__bss_end
    mov r2, #0
1:
    cmp r0, r1
    bhs 2f
    str r2, [r0], #4
    b 1b
2:
    bl kernel_main

3:
    wfi
    b 3b

.size _start, . - _start
