.syntax unified
.cpu cortex-a15
.arm

.section .text.boot, "ax"
.global _start
.type _start, %function

_start:
    /*
     * LK2ND's ARM32 handoff supplies:
     *   r0 = 0
     *   r1 = machine type
     *   r2 = physical DTB address
     *
     * Preserve r1/r2 in callee-saved registers while initializing BSS.
     */
    mov r4, r1
    mov r5, r2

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
    /* Pass the preserved boot handoff values to kernel_main(). */
    mov r0, r4
    mov r1, r5
    bl kernel_main

3:
    wfi
    b 3b

.size _start, . - _start
