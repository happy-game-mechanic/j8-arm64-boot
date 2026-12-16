#include "machine.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    char guest_output[32];
    size_t guest_length;
    char uart_output[32];
    size_t uart_length;
    uint32_t last_fd;
} capture_state;

static bool capture_guest(void *opaque, uint32_t fd,
                          const uint8_t *data, size_t length) {
    capture_state *state = (capture_state *)opaque;
    if (!state || (!data && length) ||
        length > sizeof(state->guest_output) - state->guest_length)
        return false;
    state->last_fd = fd;
    memcpy(state->guest_output + state->guest_length, data, length);
    state->guest_length += length;
    return true;
}

static bool capture_uart(void *opaque, uint8_t value) {
    capture_state *state = (capture_state *)opaque;
    if (!state || state->uart_length >= sizeof(state->uart_output))
        return false;
    state->uart_output[state->uart_length++] = (char)value;
    return true;
}

int main(void) {
    uint8_t ram[4096] = {0};
    uint8_t exec_ram[128u * 1024u] = {0};
    capture_state capture = {0};
    const ddvm_machine_config config = {
        .ram = ram, .ram_size = sizeof(ram), .ram_base = 0x1000u,
        .exec_ram = exec_ram, .exec_ram_size = sizeof(exec_ram),
        .exec_ram_base = DDVM_MACHINE_EXEC_RAM_BASE,
        .timer_base = 0x20000u, .irqc_base = 0x20100u,
        .uart_base = 0x20200u, .timer_irq = 4u, .uart_irq = 5u,
        .uart_tx_context = &capture, .uart_tx = capture_uart,
        .guest_io_context = &capture, .guest_write = capture_guest
    };
    ddvm_machine machine;
    assert(ddvm_machine_init(&machine, &config, 0x1000u));

    /* SVC #1 writes a string held in the separate executable RAM region. */
    const uint32_t program[] = {
        UINT32_C(0xe3a00001), /* mov r0, #1 (stdout) */
        UINT32_C(0xe59f1008), /* ldr r1, [pc, #8] */
        UINT32_C(0xe3a02005), /* mov r2, #5 */
        UINT32_C(0xef000001), /* svc #1 */
        UINT32_C(0xeafffffe), /* b . */
        DDVM_MACHINE_EXEC_RAM_BASE
    };
    memcpy(ram, program, sizeof(program));
    memcpy(exec_ram, "ELF!\n", 5u);
    for (unsigned i = 0; i < 4u; ++i)
        assert(ddvm_machine_step(&machine));
    assert(capture.guest_length == 5u);
    assert(capture.last_fd == 1u);
    assert(memcmp(capture.guest_output, "ELF!\n", 5u) == 0);

    /* stderr is delivered through the same host capture with its fd intact. */
    machine.cpu.r[0] = 2u;
    machine.cpu.r[1] = DDVM_MACHINE_EXEC_RAM_BASE;
    machine.cpu.r[2] = 5u;
    /* Reuse the guest SVC instruction after restoring the CPU to its caller. */
    machine.cpu.r[15] = 0x100cu;
    assert(ddvm_machine_step(&machine));
    assert(capture.guest_length == 10u);
    assert(capture.last_fd == 2u);
    assert(memcmp(capture.guest_output + 5u, "ELF!\n", 5u) == 0);

    /* Direct PL011 UART writes reach the independent UART capture callback. */
    assert(ddvm_bus_write(&machine.cpu.bus,
        DDVM_MACHINE_PL011_UART_BASE, 4u, 'U'));
    assert(ddvm_bus_write(&machine.cpu.bus,
        DDVM_MACHINE_PL011_UART_BASE, 4u, 'A'));
    assert(ddvm_bus_write(&machine.cpu.bus,
        DDVM_MACHINE_PL011_UART_BASE, 4u, 'R'));
    assert(ddvm_bus_write(&machine.cpu.bus,
        DDVM_MACHINE_PL011_UART_BASE, 4u, 'T'));
    assert(capture.uart_length == 4u);
    assert(memcmp(capture.uart_output, "UART", 4u) == 0);

    puts("DDVM guest stdout/stderr from executable RAM and PL011 UART capture: PASS");
    return 0;
}
