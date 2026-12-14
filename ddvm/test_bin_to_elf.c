#include "machine.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char bytes[1024];
    size_t length;
    uint32_t fd;
} guest_capture;

static bool capture_guest_output(void *context, uint32_t fd,
                                 const uint8_t *data, size_t length) {
    guest_capture *capture = (guest_capture *)context;
    if (!capture || length > sizeof(capture->bytes) - capture->length)
        return false;
    memcpy(capture->bytes + capture->length, data, length);
    capture->length += length;
    capture->fd = fd;
    return true;
}

static uint8_t *read_file(const char *path, size_t *size) {
    FILE *file = fopen(path, "rb");
    if (!file) return NULL;
    if (fseek(file, 0, SEEK_END) != 0) { fclose(file); return NULL; }
    const long length = ftell(file);
    if (length < 52 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return NULL;
    }
    uint8_t *bytes = malloc((size_t)length);
    if (!bytes) { fclose(file); return NULL; }
    if (fread(bytes, 1u, (size_t)length, file) != (size_t)length) {
        free(bytes);
        fclose(file);
        return NULL;
    }
    fclose(file);
    *size = (size_t)length;
    return bytes;
}

int main(int argc, char **argv) {
    assert(argc == 2);
    size_t elf_size = 0u;
    uint8_t *elf = read_file(argv[1], &elf_size);
    assert(elf != NULL);

    uint8_t *ram = calloc(1u, 64u * 1024u);
    uint8_t *bin_ram = calloc(1u, DDVM_MACHINE_BIN_RAM_SIZE);
    assert(ram != NULL && bin_ram != NULL);

    guest_capture output = {{0}, 0u, 0u};
    const ddvm_machine_config config = {
        .ram = ram,
        .ram_size = 64u * 1024u,
        .bin_ram = bin_ram,
        .bin_ram_size = DDVM_MACHINE_BIN_RAM_SIZE,
        .bin_ram_base = DDVM_MACHINE_BIN_RAM_BASE,
        .ram_base = 0x1000u,
        .timer_base = 0x20000u,
        .irqc_base = 0x20100u,
        .uart_base = 0x20200u,
        .timer_irq = 4u,
        .uart_irq = 5u,
        .guest_io_context = &output,
        .guest_write = capture_guest_output
    };

    ddvm_machine machine;
    assert(ddvm_machine_init(&machine, &config, 0x1000u));
    ddvm_machine_stop(&machine);

    /* Preload both executables into their distinct RAM windows. The BIN
       remains the primary entry; its SVC #12 transfers control to the ELF. */
    assert(ddvm_machine_load_elf32(&machine, elf, elf_size));
    const uint32_t elf_entry = machine.elf_entry;
    assert(elf_entry != 0u);
    static const uint8_t bin_handoff[] = {0x0cu, 0x00u, 0x00u, 0xefu};
    assert(ddvm_machine_load_bin32(&machine, bin_handoff,
                                   sizeof(bin_handoff)));
    assert(machine.reset_entry == DDVM_BIN32_LOAD_ADDRESS);

    const ddvm_uart *shared_uart = &machine.uart;
    const ddvm_virtual_timer *shared_timer = &machine.timer;
    const ddvm_irq_controller *shared_irqc = &machine.irqc;

    assert(ddvm_machine_start(&machine));
    assert(machine.cpu.r[15] == DDVM_BIN32_LOAD_ADDRESS);
    assert(ddvm_machine_step(&machine));

    assert(machine.running);
    assert(machine.last_exception == DDVM_MACHINE_EXCEPTION_SVC);
    assert(machine.last_exception_address == DDVM_BIN32_LOAD_ADDRESS);
    assert(machine.cpu.r[15] == elf_entry);
    assert((machine.cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_USR);
    assert(machine.cpu.r[13] == 0x11000u);
    assert((machine.cpu.r[13] & (DDVM_EXEC_STACK_ALIGNMENT - 1u)) == 0u);
    assert(machine.cpu.r[0] == DDVM_EXEC_ABI_VERSION);
    assert(machine.cpu.r[1] == 0u && machine.cpu.r[2] == 0u);
    assert(&machine.uart == shared_uart);
    assert(&machine.timer == shared_timer);
    assert(&machine.irqc == shared_irqc);

    const char input[] = "exit\n";
    size_t input_offset = 0u;
    uint64_t steps = 0u;
    while (machine.running && steps < 1000000u) {
        if (!machine.uart.rx_ready && input_offset < sizeof(input) - 1u) {
            assert(ddvm_machine_uart_receive(
                &machine, (uint8_t)input[input_offset]));
            ++input_offset;
        }
        assert(ddvm_machine_step(&machine));
        ++steps;
    }

    assert(input_offset == sizeof(input) - 1u);
    assert(!machine.running);
    assert(machine.stop_reason == DDVM_STOP_GUEST_EXIT);
    assert(machine.exit_status == 0u);
    assert(output.fd == 1u && output.length < sizeof(output.bytes));
    output.bytes[output.length] = '\0';
    assert(strstr(output.bytes, "DroidDiag DDVM console\n") != NULL);
    assert(strstr(output.bytes, "dd> ") != NULL);

    puts("DDVM BIN-to-ELF handoff on the shared ARM32 machine: PASS");
    free(bin_ram);
    free(ram);
    free(elf);
    return 0;
}
