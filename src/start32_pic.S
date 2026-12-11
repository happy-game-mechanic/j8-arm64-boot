.syntax unified
.cpu cortex-a15
.arm

.section .text.boot, "ax"
.global _start
.type _start, %function

_start:
    /* Preserve LK2ND's ARM32 handoff before using scratch registers. */
    mov r4, r1
    mov r5, r2

    /*
     * Resolve the runtime stack from a PC-relative offset.
     * No fixed runtime load address is assumed.
     */
    ldr r0, .Lstack_offset
    adr r1, .Lstack_offset
    add sp, r0, r1
    bic sp, sp, #7

    /* Resolve and clear BSS using PC-relative offsets. */
    ldr r0, .Lbss_start_offset
    adr r1, .Lbss_start_offset
    add r0, r0, r1

    ldr r1, .Lbss_end_offset
    adr r2, .Lbss_end_offset
    add r1, r1, r2

    mov r2, #0
1:
    cmp r0, r1
    bhs 2f
    str r2, [r0], #4
    b 1b

2:
    /* AAPCS32: r0/r1 carry kernel_main arguments. */
    mov r0, r4
    mov r1, r5
    bl kernel_main

3:
    wfi
    b 3b

.align 2
.Lstack_offset:
    .word __stack_top - .Lstack_offset
.Lbss_start_offset:
    .word __bss_start - .Lbss_start_offset
.Lbss_end_offset:
    .word __bss_end - .Lbss_end_offset

.size _start, . - _start
