#include <stdint.h>
#include "memory_validate.h"

#define UART0_BASE 0x09000000U
#define UARTDR (*(volatile uint32_t *)(UART0_BASE + 0x00U))
#define UARTFR (*(volatile uint32_t *)(UART0_BASE + 0x18U))
#define UARTFR_TXFF (1U << 5)

static const char banner[] =
    "DroidDiag ARM32 position-independent payload\n";
static volatile uint32_t data_probe = 0x13579BDFU;
static volatile uint32_t bss_probe;

/* Nonzero initializer keeps the descriptor in the file-backed data segment. */
struct runtime_layout runtime_layout = {
    0x11111111U, 0x22222222U, 0x33333333U,
    0x44444444U, 0x55555555U, 0x66666666U
};

static void uart_putc(char c)
{
    while (UARTFR & UARTFR_TXFF) {}
    UARTDR = (uint32_t)c;
}

static void uart_puts(const char *s)
{
    while (*s) {
        if (*s == '\n')
            uart_putc('\r');
        uart_putc(*s++);
    }
}

void kernel_memory_failure(enum memory_check result)
{
    switch (result) {
    case MEMORY_CHECK_BAD_DTB:
        uart_puts("MEMORY CHECK FAILED: invalid DTB or runtime layout\n");
        break;
    case MEMORY_CHECK_NO_RAM:
        uart_puts("MEMORY CHECK FAILED: no usable RAM description\n");
        break;
    case MEMORY_CHECK_RANGE_OUTSIDE_RAM:
        uart_puts("MEMORY CHECK FAILED: payload or DTB outside RAM\n");
        break;
    case MEMORY_CHECK_RESERVED_OVERLAP:
        uart_puts("MEMORY CHECK FAILED: payload overlaps reserved memory\n");
        break;
    case MEMORY_CHECK_UNSUPPORTED_RESERVED:
        uart_puts("MEMORY CHECK FAILED: dynamic reserved-memory unsupported\n");
        break;
    default:
        uart_puts("MEMORY CHECK FAILED: DTB parse error\n");
        break;
    }
    for (;;) __asm__ volatile("wfi");
}

void kernel_main(uint32_t machine_type, uintptr_t dtb_address)
{
    (void)machine_type;
    (void)dtb_address;

    if (data_probe != 0x13579BDFU || bss_probe != 0U) {
        uart_puts("PIC C data/BSS check FAILED\n");
        for (;;) __asm__ volatile("wfi");
    }

    bss_probe = 1U;
    uart_puts(banner);
    if (bss_probe != 1U) {
        uart_puts("PIC C data/BSS check FAILED\n");
        for (;;) __asm__ volatile("wfi");
    }

    uart_puts("PIC C data/BSS check OK\n");
    uart_puts("MEMORY MAP VALIDATION OK\n");
    uart_puts("Hello from relocated ARM32 C!\n");
    for (;;) __asm__ volatile("wfi");
}
