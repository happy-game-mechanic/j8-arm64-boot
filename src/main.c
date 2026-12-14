#include <stdint.h>

#define UART0_BASE 0x09000000UL
#define UARTDR (*(volatile uint32_t *)(UART0_BASE + 0x00))
#define UARTFR (*(volatile uint32_t *)(UART0_BASE + 0x18))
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

void kernel_main(void)
{
    uart_puts("J8 ARM64 boot\n");
    uart_puts("Hello World!\n");

    for (;;) {
        __asm__ volatile("wfe");
    }
}
