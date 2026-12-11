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

    /* Resolve the runtime stack top without an absolute address. */
    ldr r0, .Lstack_top_offset
    adr r1, .Lstack_top_offset
    add sp, r0, r1
    bic sp, sp, #7

    /* Clear BSS using runtime-resolved bounds. */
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
    /* Populate the runtime layout descriptor in cleared BSS. */
    ldr r6, .Llayout_offset
    adr r7, .Llayout_offset
    add r6, r6, r7

    ldr r0, .Limage_start_offset
    adr r1, .Limage_start_offset
    add r0, r0, r1
    str r0, [r6, #0]

    ldr r0, .Limage_end_offset
    adr r1, .Limage_end_offset
    add r0, r0, r1
    str r0, [r6, #4]

    ldr r0, .Lbss_start_offset
    adr r1, .Lbss_start_offset
    add r0, r0, r1
    str r0, [r6, #8]

    ldr r0, .Lbss_end_offset
    adr r1, .Lbss_end_offset
    add r0, r0, r1
    str r0, [r6, #12]

    ldr r0, .Lstack_bottom_offset
    adr r1, .Lstack_bottom_offset
    add r0, r0, r1
    str r0, [r6, #16]

    ldr r0, .Lstack_top_offset
    adr r1, .Lstack_top_offset
    add r0, r0, r1
    str r0, [r6, #20]

    /* AAPCS32: r0=machine type, r1=DTB, r2=runtime layout pointer. */
    mov r0, r4
    mov r1, r5
    mov r2, r6
    bl kernel_main

3:
    wfi
    b 3b

.align 2
.Lstack_top_offset:
    .word __stack_top - .Lstack_top_offset
.Lstack_bottom_offset:
    .word __stack_bottom - .Lstack_bottom_offset
.Limage_start_offset:
    .word __image_start - .Limage_start_offset
.Limage_end_offset:
    .word __payload_file_end - .Limage_end_offset
.Lbss_start_offset:
    .word __bss_start - .Lbss_start_offset
.Lbss_end_offset:
    .word __bss_end - .Lbss_end_offset
.Llayout_offset:
    .word runtime_layout - .Llayout_offset

.size _start, . - _start
