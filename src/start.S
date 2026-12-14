.section .text.boot, "ax"
.global _start
.type _start, %function

_start:
    /* Set up a private stack before entering C. */
    ldr x0, =__stack_top
    mov sp, x0

    /* Clear .bss so C globals start at zero. */
    ldr x0, =__bss_start
    ldr x1, =__bss_end
1:
    cmp x0, x1
    b.hs 2f
    str xzr, [x0], #8
    b 1b
2:
    bl kernel_main

3:
    wfe
    b 3b

.size _start, . - _start
