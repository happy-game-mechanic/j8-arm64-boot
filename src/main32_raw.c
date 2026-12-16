#include <stdint.h>
#include "device/display/display_driver.h"

#define UART0_BASE 0x09000000U
#define UARTDR (*(volatile uint32_t *)(UART0_BASE + 0x00U))
#define UARTFR (*(volatile uint32_t *)(UART0_BASE + 0x18U))
#define UARTFR_TXFF (1U << 5)
#define UARTFR_RXFE (1U << 4)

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

    /* Initialize the shared virtual display once, in the primary BIN. */
    (void)ddvm_builtin_display_initialize();

    uart_puts("DroidDiag ARM32 raw payload\n");
    uart_puts("BIN: Hello World!\n");
    uart_puts("Type elf to launch the ELF guest.\n");
    uart_puts("BIN UART> ");

    /*
     * Keep BIN primary interactive after startup. The PL011 receive FIFO is
     * modeled by DDVM; polling RXFE lets the host deliver one byte at a time.
     */
    char line[80];
    uint32_t used = 0u;
    for (;;) {
        while (UARTFR & UARTFR_RXFE) {
            __asm__ volatile("nop");
        }
        const char input = (char)(UARTDR & 0xffu);
        if (input == '\r') {
            continue;
        }
        if (input == '\n') {
            line[used] = '\0';
            if (used == 3u && line[0] == 'e' &&
                line[1] == 'l' && line[2] == 'f') {
                uart_puts("Starting ELF guest...\n");
                __asm__ volatile("svc #12" : : : "memory", "cc");
                uart_puts("ELF guest returned to BIN.\n");
            } else {
                uart_puts("BIN UART received: ");
                uart_puts(line);
                uart_puts("\n");
            }
            used = 0u;
            uart_puts("BIN UART> ");
        } else if (input == '\b' || (unsigned char)input == 0x7fu) {
            if (used != 0u) --used;
        } else if ((unsigned char)input >= 0x20u && used + 1u < sizeof(line)) {
            line[used++] = input;
        }
    }
}
