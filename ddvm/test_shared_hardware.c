#include "machine.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>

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
        .timer_base = 0x20000u, .irqc_base = 0x20100u,
        .uart_base = 0x20200u, .timer_irq = 4u, .uart_irq = 5u,
        .uart_tx_context = &output, .uart_tx = capture_tx
    };
    ddvm_machine machine;
    assert(ddvm_machine_init(&machine, &config, 0x1000u));
    assert(machine.cpu.bus.region_count == 7u);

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

    /* CP15 timer registers are privileged; hold IRQs masked during this test. */
    machine.cpu.cpsr = DDVM_ARM32_MODE_SVC | DDVM_ARM32_I | DDVM_ARM32_F;
    /* ARM Generic Timer CP15 access: frequency, TVAL, control and GIC PPI 30. */
    assert(ddvm_bus_write(&machine.cpu.bus, 0x1000u, 4u, UINT32_C(0xee1e0f10)));
    assert(ddvm_machine_step(&machine));
    assert(machine.cpu.r[0] == UINT32_C(1000000));
    machine.cpu.r[1] = 2u;
    assert(ddvm_bus_write(&machine.cpu.bus, 0x1004u, 4u, UINT32_C(0xee0e1f12)));
    assert(ddvm_machine_step(&machine));
    machine.cpu.r[1] = 1u;
    assert(ddvm_bus_write(&machine.cpu.bus, 0x1008u, 4u, UINT32_C(0xee0e1f32)));
    assert(ddvm_machine_step(&machine));

    /* VB1 GICv2 is mapped and its output reaches the ARM CPU IRQ input. */
    write32(&machine, DDVM_MACHINE_GICD_BASE, 1u);
    write32(&machine, DDVM_MACHINE_GICC_BASE, 1u);
    write32(&machine, DDVM_MACHINE_GICC_BASE + 4u, 0xffu);
    write32(&machine, DDVM_MACHINE_GICD_BASE + 0x100u, 1u << 30);
    ddvm_machine_tick(&machine, 2u);
    assert((machine.gicv2.pending & (UINT64_C(1) << 30)) != 0u);
    assert(machine.cpu.irq_pending);
    write32(&machine, DDVM_MACHINE_GICD_BASE + 0x104u, 1u << 10);
    assert(ddvm_gicv2_raise(&machine.gicv2, 42u));
    assert(ddvm_gicv2_irq_asserted(&machine.gicv2));
    assert(ddvm_machine_step(&machine));
    assert(machine.cpu.irq_pending);

    puts("DDVM UART, legacy timer, ARM Generic Timer and GICv2: PASS");
    return 0;
}
