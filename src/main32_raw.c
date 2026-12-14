#include <stdint.h>

#define UART0_BASE 0x09000000U
#define UARTDR (*(volatile uint32_t *)(UART0_BASE + 0x00U))
#define UARTFR (*(volatile uint32_t *)(UART0_BASE + 0x18U))
#define UARTFR_TXFF (1U << 5)

static void uart_putc(char c)
{
    while (UARTFR & UARTFR_TXFF) {
        /* Wait while the transmit FIFO is full. */
    }
    UARTDR = (uint32_t)c;
}

static void uart_puts(const char *s)
{
    while (*s) {
        if (*s == '\n') {
            uart_putc('\r');
        }
        uart_putc(*s++);
    }
}

/*
 * machine_type and dtb_address are passed by the ARM32 boot handoff.
 * The QEMU test currently validates startup and execution; parsing the
 * device tree and selecting J8 hardware addresses are later milestones.
 */
void kernel_main(uint32_t machine_type, uintptr_t dtb_address)
{
    (void)machine_type;
    (void)dtb_address;

    uart_puts("DroidDiag ARM32 raw payload\n");
    uart_puts("BIN: Hello World!\n");

    /* Keep the payload resident; the BIN ABI does not require WFI support. */
    for (;;) {
        __asm__ volatile("b .");
    }
}
