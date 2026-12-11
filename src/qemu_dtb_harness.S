.syntax unified
.cpu cortex-a15
.arm
.section .text.boot, "ax"
.global _start
.type _start, %function
_start:
    mov r1, #0
    ldr r2, =DTB_ADDRESS
    ldr r3, =PAYLOAD_ADDRESS
    bx r3
    .ltorg
.size _start, . - _start
