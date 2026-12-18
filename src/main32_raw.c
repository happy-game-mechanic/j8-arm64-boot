#include <stdint.h>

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

#define DDVM_DIAG_POST_RAM       (1U << 0)
#define DDVM_DIAG_POST_ROM       (1U << 1)
#define DDVM_DIAG_POST_UART      (1U << 2)
#define DDVM_DIAG_POST_GICV2     (1U << 3)
#define DDVM_DIAG_POST_TIMER     (1U << 4)
#define DDVM_DIAG_POST_PASSED    (1U << 5)
#define DDVM_DIAG_NETWORK_ATTACHED (1U << 6)
#define DDVM_DIAG_NETWORK_PASSED (1U << 7)

static uint32_t hardware_diagnostics(void)
{
    register uint32_t result __asm__("r0");
    __asm__ volatile("svc #17"
                     : "=r"(result)
                     :
                     : "memory", "cc", "r1", "r2", "r3", "r12", "lr");
    return result;
}

static void print_hardware_diagnostics(void)
{
    const uint32_t status = hardware_diagnostics();
    uart_puts("DDVM HARDWARE DIAGNOSTICS\n");

    if (status & DDVM_DIAG_POST_PASSED) {
        uart_puts("BIOS POST: PASS\n");
        uart_puts(status & DDVM_DIAG_POST_RAM ? "RAM: PASS\n" : "RAM: FAIL\n");
        uart_puts(status & DDVM_DIAG_POST_ROM ? "ROM: PASS\n" : "ROM: FAIL\n");
        uart_puts(status & DDVM_DIAG_POST_UART ? "UART: PASS\n" : "UART: FAIL\n");
        uart_puts(status & DDVM_DIAG_POST_GICV2 ? "GICv2: PASS\n" : "GICv2: FAIL\n");
        uart_puts(status & DDVM_DIAG_POST_TIMER ? "GENERIC TIMER: PASS\n" :
                                                    "GENERIC TIMER: FAIL\n");
    } else {
        uart_puts("BIOS POST: NOT RUN\n");
    }

    if (status & DDVM_DIAG_NETWORK_ATTACHED) {
        uart_puts(status & DDVM_DIAG_NETWORK_PASSED
                      ? "NETWORK: PASS (4 virtual interfaces)\n"
                      : "NETWORK: FAIL\n");
    } else {
        uart_puts("NETWORK: NOT ATTACHED\n");
    }

    uart_puts("DISPLAY: NOT IMPLEMENTED\n");
    uart_puts("DIAGNOSTICS COMPLETE\n");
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
    uart_puts("Type elf to load /kernel.elf from USB.\n");
    print_hardware_diagnostics();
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
                uart_puts("Kernel loading...\n");
                register uint32_t kernel_result __asm__("r0");
                __asm__ volatile("svc #12"
                                 : "=r"(kernel_result)
                                 :
                                 : "memory", "cc", "r1", "r2", "r3",
                                   "r12", "lr");
                if (kernel_result == 0u) {
                    uart_puts("Kernel returned to BIN.\n");
                } else {
                    uart_puts("Kernel load failed.\n");
                }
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
