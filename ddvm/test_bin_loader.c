#include "machine.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    uint8_t low_ram[64u * 1024u];
    uint8_t bin_ram[1024u * 1024u];
    memset(low_ram, 0, sizeof(low_ram));
    memset(bin_ram, 0, sizeof(bin_ram));

    const ddvm_machine_config config = {
        .ram = low_ram,
        .ram_size = sizeof(low_ram),
        .bin_ram = bin_ram,
        .bin_ram_size = sizeof(bin_ram),
        .bin_ram_base = DDVM_MACHINE_BIN_RAM_BASE,
        .ram_base = 0x1000u,
        .timer_base = 0x20000u,
        .irqc_base = 0x20100u,
        .uart_base = 0x20200u,
        .timer_irq = 4u,
        .uart_irq = 5u
    };

    ddvm_machine machine;
    assert(ddvm_machine_init(&machine, &config, 0x1000u));
    /* RAM, BIN RAM, legacy timer/IRQ/UART, PL011 and two GICv2 windows. */
    assert(machine.cpu.bus.region_count == 8u);

    /* The reset path establishes the initial stack pointer. */
    assert(ddvm_machine_start(&machine));
    assert(machine.cpu.r[13] == 0x11000u);
    ddvm_machine_stop(&machine);

    const uint8_t payload[] = {
        0x11u, 0x22u, 0x33u, 0x44u,
        0x55u, 0x66u, 0x77u, 0x88u
    };
    assert(ddvm_machine_load_bin32(&machine, payload, sizeof(payload)));
    assert(machine.image_load_address == DDVM_BIN32_LOAD_ADDRESS);
    assert(machine.reset_entry == DDVM_BIN32_LOAD_ADDRESS +
                                 DDVM_BIN32_ENTRY_OFFSET);
    assert(machine.image_size == sizeof(payload));
    assert(memcmp(bin_ram + (DDVM_BIN32_LOAD_ADDRESS -
                             DDVM_MACHINE_BIN_RAM_BASE),
                  payload, sizeof(payload)) == 0);
    assert(low_ram[0] == 0u);

    const uint32_t previous_entry = machine.reset_entry;
    assert(!ddvm_machine_load_bin32(&machine, payload, 3u));
    assert(machine.reset_entry == previous_entry);
    assert(!ddvm_machine_load_flat_image(&machine, payload, sizeof(payload),
                                         0x90000000u, 0u));

    puts("DDVM secondary high RAM mapping and native ARM32 BIN loader: PASS");
    return 0;
}
