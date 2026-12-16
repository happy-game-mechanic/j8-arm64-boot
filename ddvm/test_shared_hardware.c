#include "machine.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>

static uint8_t framebuffer[DDVM_MACHINE_FRAMEBUFFER_SIZE];

typedef struct {
    uint8_t bytes[8];
    size_t length;
} uart_capture;

static bool capture_tx(void *context, uint8_t value) {
    uart_capture *capture = (uart_capture *)context;
    if (!capture || capture->length >= sizeof(capture->bytes)) return false;
    capture->bytes[capture->length++] = value;
    return true;
}

static void write32(ddvm_machine *machine, uint32_t address, uint32_t value) {
    assert(ddvm_bus_write(&machine->cpu.bus, address, 4u, value));
}

static uint32_t read32(ddvm_machine *machine, uint32_t address) {
    uint32_t value = 0u;
    assert(ddvm_bus_read(&machine->cpu.bus, address, 4u,
                         DDVM_ACCESS_READ, &value));
    return value;
}

static void write8(ddvm_machine *machine, uint32_t address, uint8_t value) {
    assert(ddvm_bus_write(&machine->cpu.bus, address, 1u, value));
}

static uint32_t read8(ddvm_machine *machine, uint32_t address) {
    uint32_t value = 0u;
    assert(ddvm_bus_read(&machine->cpu.bus, address, 1u,
                         DDVM_ACCESS_READ, &value));
    return value;
}

int main(void) {
    uint8_t ram[64u * 1024u] = {0};
    uart_capture output = {{0}, 0u};
    const ddvm_machine_config config = {
        .ram = ram, .ram_size = sizeof(ram), .ram_base = 0x1000u,
        .framebuffer = framebuffer,
        .framebuffer_size = sizeof(framebuffer),
        .framebuffer_base = DDVM_MACHINE_FRAMEBUFFER_BASE,
        .timer_base = 0x20000u, .irqc_base = 0x20100u,
        .uart_base = 0x20200u, .timer_irq = 4u, .uart_irq = 5u,
        .uart_tx_context = &output, .uart_tx = capture_tx
    };
    ddvm_machine machine;
    uint32_t framebuffer_word = 0u;
    assert(ddvm_machine_init(&machine, &config, 0x1000u));
    assert(machine.cpu.bus.region_count == 7u);
    assert(machine.framebuffer == framebuffer);
    assert(machine.framebuffer_base == DDVM_MACHINE_FRAMEBUFFER_BASE);
    assert(machine.framebuffer_size == sizeof(framebuffer));
    assert(read32(&machine, DDVM_MACHINE_DISPLAY_BASE + DDVM_DISPLAY_REG_FB_ADDRESS) ==
           DDVM_MACHINE_FRAMEBUFFER_BASE);
    assert(read32(&machine, DDVM_MACHINE_DISPLAY_BASE + DDVM_DISPLAY_REG_FB_SIZE) ==
           sizeof(framebuffer));
    assert(ddvm_bus_write(&machine.cpu.bus, DDVM_MACHINE_FRAMEBUFFER_BASE,
                          4u, UINT32_C(0x12345678)));
    assert(ddvm_bus_read(&machine.cpu.bus, DDVM_MACHINE_FRAMEBUFFER_BASE,
                         4u, DDVM_ACCESS_READ, &framebuffer_word));
    assert(framebuffer_word == UINT32_C(0x12345678));
    write32(&machine, DDVM_MACHINE_DISPLAY_BASE + DDVM_DISPLAY_REG_CONTROL,
            DDVM_DISPLAY_CONTROL_ENABLE);
    assert(read32(&machine, DDVM_MACHINE_DISPLAY_BASE + DDVM_DISPLAY_REG_STATUS) ==
           DDVM_DISPLAY_STATUS_ACTIVE);

    ddvm_machine_config invalid = config;
    invalid.framebuffer_base = config.ram_base;
    assert(!ddvm_machine_init(&machine, &invalid, 0x1000u));
    assert(machine.display_base == DDVM_MACHINE_DISPLAY_BASE);
    assert(read32(&machine, DDVM_MACHINE_DISPLAY_BASE + DDVM_DISPLAY_REG_ID) ==
           DDVM_DISPLAY_ID);
    assert(read32(&machine, DDVM_MACHINE_DISPLAY_BASE + DDVM_DISPLAY_REG_WIDTH) ==
           DDVM_DISPLAY_DEFAULT_WIDTH);
    assert(read32(&machine, DDVM_MACHINE_DISPLAY_BASE + DDVM_DISPLAY_REG_HEIGHT) ==
           DDVM_DISPLAY_DEFAULT_HEIGHT);

    /* Both guest-visible UART mappings share one device instance. */
    write32(&machine, DDVM_MACHINE_PL011_UART_BASE, 'B');
    write8(&machine, config.uart_base + DDVM_UART_REG_DATA, 'E');
    assert(output.length == 2u);
    assert(output.bytes[0] == 'B' && output.bytes[1] == 'E');

    assert(ddvm_machine_uart_receive(&machine, 'x'));
    assert(read32(&machine, DDVM_MACHINE_PL011_UART_BASE) == 'x');
    assert(!machine.uart.rx_ready);
    assert(ddvm_machine_uart_receive(&machine, 'y'));
    assert(read8(&machine, config.uart_base + DDVM_UART_REG_DATA) == 'y');
    assert(!machine.uart.rx_ready);

    /* Timer expiry is visible through IRQ-controller MMIO and CPU IRQ state. */
    write32(&machine, config.irqc_base + DDVM_IRQC_REG_ENABLE,
            UINT32_C(1) << config.timer_irq);
    write32(&machine, config.timer_base + DDVM_TIMER_REG_COMPARE, 2u);
    write32(&machine, config.timer_base + DDVM_TIMER_REG_CONTROL,
            DDVM_TIMER_ENABLE | DDVM_TIMER_IRQ_ENABLE);
    ddvm_machine_tick(&machine, 2u);
    assert((read32(&machine, config.irqc_base + DDVM_IRQC_REG_PENDING) &
            (UINT32_C(1) << config.timer_irq)) != 0u);
    assert(machine.cpu.irq_pending);

    write32(&machine, config.irqc_base + DDVM_IRQC_REG_ACK,
            UINT32_C(1) << config.timer_irq);
    ddvm_machine_tick(&machine, 0u);
    assert(!machine.cpu.irq_pending);

    /* Reset returns the same machine to its BIN entry and resets display state. */
    framebuffer[0] = 0xffu;
    framebuffer[1] = 0xffu;
    write32(&machine, DDVM_MACHINE_DISPLAY_BASE + DDVM_DISPLAY_REG_CONTROL,
            DDVM_DISPLAY_CONTROL_ENABLE);
    assert(read32(&machine, DDVM_MACHINE_DISPLAY_BASE + DDVM_DISPLAY_REG_STATUS) ==
           DDVM_DISPLAY_STATUS_ACTIVE);
    ddvm_machine_reset(&machine);
    assert(machine.running);
    assert(machine.cpu.r[15] == 0x1000u);
    assert(machine.caller_context_depth == 0u);
    assert(!machine.exec_program_active);
    assert(read32(&machine, DDVM_MACHINE_DISPLAY_BASE + DDVM_DISPLAY_REG_CONTROL) == 0u);
    assert(read32(&machine, DDVM_MACHINE_DISPLAY_BASE + DDVM_DISPLAY_REG_STATUS) == 0u);
    assert(read32(&machine, DDVM_MACHINE_DISPLAY_BASE + DDVM_DISPLAY_REG_FB_ADDRESS) ==
           DDVM_MACHINE_FRAMEBUFFER_BASE);
    assert(read32(&machine, DDVM_MACHINE_DISPLAY_BASE + DDVM_DISPLAY_REG_FB_SIZE) ==
           sizeof(framebuffer));
    assert(framebuffer[0] == 0u && framebuffer[1] == 0u);

    puts("DDVM shared hardware reset restores BIN CPU, devices and framebuffer: PASS");
    return 0;
}
