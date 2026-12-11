#include <stdint.h>

#define UART0_BASE 0x09000000U
#define UARTDR (*(volatile uint32_t *)(UART0_BASE + 0x00U))
#define UARTFR (*(volatile uint32_t *)(UART0_BASE + 0x18U))
#define UARTFR_TXFF (1U << 5)

/*
 * QEMU PL011 test console only. This is not the J8 UART address.
 * The J8 UARTDM console will be a separate hardware-initialization task.
 */
static const char banner[] =
    "DroidDiag ARM32 position-independent payload\n";
static volatile uint32_t data_probe = 0x13579BDFU;
static volatile uint32_t bss_probe;

static void uart_putc(char c)
{
    while (UARTFR & UARTFR_TXFF) {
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

void kernel_main(uint32_t machine_type, uintptr_t dtb_address)
{
    (void)machine_type;
    (void)dtb_address;

    if (data_probe != 0x13579BDFU || bss_probe != 0U) {
        uart_puts("PIC C data/BSS check FAILED\n");
        for (;;) {
            __asm__ volatile("wfi");
        }
    }

    bss_probe = 1U;
    uart_puts(banner);

    if (bss_probe == 1U) {
        uart_puts("PIC C data/BSS check OK\n");
    }

    uart_puts("Hello from relocated ARM32 C!\n");

    for (;;) {
        __asm__ volatile("wfi");
    }
}
