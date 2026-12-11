#include "machine.h"

#include <string.h>

static bool valid_irq(unsigned irq) {
    return irq < 32u;
}

static bool valid_region(uint32_t base, uint32_t size) {
    return size != 0u &&
           (uint64_t)base + size <= UINT64_C(0x100000000);
}

static bool overlaps(uint32_t a, uint32_t as, uint32_t b, uint32_t bs) {
    return (uint64_t)a < (uint64_t)b + bs &&
           (uint64_t)b < (uint64_t)a + as;
}

static bool config_valid(const ddvm_machine_config *config, uint32_t entry) {
    if (!config || !config->ram || config->ram_size < 4u ||
        config->ram_size > UINT32_MAX ||
        !valid_region(config->ram_base, (uint32_t)config->ram_size) ||
        !valid_region(config->timer_base, DDVM_MACHINE_TIMER_SIZE) ||
        !valid_region(config->irqc_base, DDVM_MACHINE_IRQC_SIZE) ||
        !valid_region(config->uart_base, DDVM_MACHINE_UART_SIZE) ||
        !valid_irq(config->timer_irq) || !valid_irq(config->uart_irq) ||
        config->timer_irq == config->uart_irq || (entry & 3u) != 0u ||
        entry < config->ram_base ||
        (uint64_t)entry + 4u > (uint64_t)config->ram_base + config->ram_size)
        return false;

    const uint32_t ram_size = (uint32_t)config->ram_size;
    return !overlaps(config->ram_base, ram_size, config->timer_base,
                     DDVM_MACHINE_TIMER_SIZE) &&
           !overlaps(config->ram_base, ram_size, config->irqc_base,
                     DDVM_MACHINE_IRQC_SIZE) &&
           !overlaps(config->ram_base, ram_size, config->uart_base,
                     DDVM_MACHINE_UART_SIZE) &&
           !overlaps(config->timer_base, DDVM_MACHINE_TIMER_SIZE,
                     config->irqc_base, DDVM_MACHINE_IRQC_SIZE) &&
           !overlaps(config->timer_base, DDVM_MACHINE_TIMER_SIZE,
                     config->uart_base, DDVM_MACHINE_UART_SIZE) &&
           !overlaps(config->irqc_base, DDVM_MACHINE_IRQC_SIZE,
                     config->uart_base, DDVM_MACHINE_UART_SIZE);
}

bool ddvm_machine_init(ddvm_machine *machine,
                       const ddvm_machine_config *config, uint32_t entry) {
    if (!machine || !config_valid(config, entry))
        return false;

    memset(machine, 0, sizeof(*machine));
    if (!ddvm_bus_init(&machine->cpu.bus) ||
        !ddvm_bus_map_ram(&machine->cpu.bus, config->ram_base, config->ram,
                          (uint32_t)config->ram_size,
                          DDVM_MACHINE_RAM_PERMISSIONS))
        return false;

    ddvm_irqc_init(&machine->irqc);
    ddvm_timer_init(&machine->timer, &machine->irqc, config->timer_irq);
    ddvm_uart_init(&machine->uart, &machine->irqc, config->uart_irq,
                   config->uart_tx_context, config->uart_tx);

    if (!ddvm_devices_map(&machine->cpu.bus, &machine->timer, &machine->irqc,
                          config->timer_base, config->irqc_base) ||
        !ddvm_uart_map(&machine->cpu.bus, &machine->uart, config->uart_base))
        return false;

    machine->reset_entry = entry;
    machine->timer_base = config->timer_base;
    machine->irqc_base = config->irqc_base;
    machine->uart_base = config->uart_base;
    machine->timer_irq = config->timer_irq;
    machine->uart_irq = config->uart_irq;
    machine->uart_tx_context = config->uart_tx_context;
    machine->uart_tx = config->uart_tx;
    machine->initialized = true;
    ddvm_arm32_reset(&machine->cpu, entry);
    return true;
}

void ddvm_machine_reset(ddvm_machine *machine) {
    if (!machine || !machine->initialized)
        return;

    ddvm_irqc_init(&machine->irqc);
    ddvm_timer_init(&machine->timer, &machine->irqc, machine->timer_irq);
    ddvm_uart_init(&machine->uart, &machine->irqc, machine->uart_irq,
                   machine->uart_tx_context, machine->uart_tx);
    ddvm_arm32_reset(&machine->cpu, machine->reset_entry);
}

static void sync_irq(ddvm_machine *machine) {
    ddvm_arm32_set_irq_line(&machine->cpu,
                            ddvm_irqc_irq_asserted(&machine->irqc));
}

bool ddvm_machine_step(ddvm_machine *machine) {
    if (!machine || !machine->initialized)
        return false;

    sync_irq(machine);
    return ddvm_arm32_step(&machine->cpu);
}

void ddvm_machine_tick(ddvm_machine *machine, uint32_t ticks) {
    if (!machine || !machine->initialized)
        return;

    ddvm_timer_tick(&machine->timer, ticks);
    sync_irq(machine);
}

bool ddvm_machine_uart_receive(ddvm_machine *machine, uint8_t value) {
    if (!machine || !machine->initialized)
        return false;

    const bool accepted = ddvm_uart_receive(&machine->uart, value);
    sync_irq(machine);
    return accepted;
}
