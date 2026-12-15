#include "machine.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static void put16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}
static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}
static void make_elf(uint8_t image[260], uint32_t address) {
    memset(image, 0, 260u);
    image[0] = 0x7fu; image[1] = 'E'; image[2] = 'L'; image[3] = 'F';
    image[4] = 1u; image[5] = 1u; image[6] = 1u;
    put16(image + 16u, 2u); put16(image + 18u, 40u);
    put32(image + 20u, 1u); put32(image + 24u, address);
    put32(image + 28u, 52u); put16(image + 40u, 52u);
    put16(image + 42u, 32u); put16(image + 44u, 1u);
    put32(image + 52u, 1u); put32(image + 56u, 256u);
    put32(image + 60u, address); put32(image + 64u, address);
    put32(image + 68u, 4u); put32(image + 72u, 8u);
    put32(image + 76u, 7u); put32(image + 80u, 4u);
    image[256] = 0x11u; image[257] = 0x22u;
    image[258] = 0x33u; image[259] = 0x44u;
}
int main(void) {
    uint8_t shell_ram[64u * 1024u], exec_ram[256u * 1024u];
    uint8_t image[260];
    memset(shell_ram, 0xa5, sizeof(shell_ram));
    memset(exec_ram, 0, sizeof(exec_ram));
    const ddvm_machine_config config = {
        .ram = shell_ram, .ram_size = sizeof(shell_ram),
        .ram_base = 0x1000u,
        .exec_ram = exec_ram, .exec_ram_size = sizeof(exec_ram),
        .exec_ram_base = DDVM_MACHINE_EXEC_RAM_BASE,
        .timer_base = 0x20000u, .irqc_base = 0x20100u,
        .uart_base = 0x20200u, .timer_irq = 4u, .uart_irq = 5u
    };
    ddvm_machine machine;
    assert(ddvm_machine_init(&machine, &config, 0x1000u));
    assert(machine.running);
    make_elf(image, DDVM_MACHINE_EXEC_RAM_BASE);
    assert(ddvm_machine_load_exec_elf32(&machine, image, sizeof(image)));
    assert(exec_ram[0] == 0x11u && exec_ram[1] == 0x22u &&
           exec_ram[2] == 0x33u && exec_ram[3] == 0x44u);
    assert(exec_ram[4] == 0u && exec_ram[5] == 0u &&
           exec_ram[6] == 0u && exec_ram[7] == 0u);
    assert(shell_ram[0] == 0xa5u && shell_ram[sizeof(shell_ram) - 1u] == 0xa5u);

    make_elf(image, 0x1000u);
    assert(!ddvm_machine_load_exec_elf32(&machine, image, sizeof(image)));
    assert(shell_ram[0] == 0xa5u && shell_ram[4] == 0xa5u);

    make_elf(image, DDVM_MACHINE_EXEC_RAM_BASE +
                     (uint32_t)sizeof(exec_ram) -
                     DDVM_MACHINE_EXEC_STACK_SIZE);
    assert(!ddvm_machine_load_exec_elf32(&machine, image, sizeof(image)));
    assert(shell_ram[0] == 0xa5u);
    ddvm_machine_stop(&machine);
    puts("DDVM separate executable RAM bounds and shell isolation: PASS");
    return 0;
}
