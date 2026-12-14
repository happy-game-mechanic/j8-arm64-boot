#include "machine.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { char bytes[256]; size_t length; } uart_capture;
typedef struct { char bytes[1024]; size_t length; } guest_capture;

static bool capture_uart(void *context, uint8_t value) {
    uart_capture *capture = (uart_capture *)context;
    if (!capture || capture->length >= sizeof(capture->bytes)) return false;
    capture->bytes[capture->length++] = (char)value;
    return true;
}

static bool capture_guest(void *context, uint32_t fd,
                          const uint8_t *data, size_t length) {
    guest_capture *capture = (guest_capture *)context;
    if (!capture || (fd != 1u && fd != 2u) ||
        length > sizeof(capture->bytes) - capture->length) return false;
    memcpy(capture->bytes + capture->length, data, length);
    capture->length += length;
    return true;
}

static uint8_t *read_file(const char *path, size_t *size) {
    FILE *file = fopen(path, "rb");
    if (!file) return NULL;
    if (fseek(file, 0, SEEK_END) != 0) { fclose(file); return NULL; }
    const long length = ftell(file);
    if (length < 4 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file); return NULL;
    }
    uint8_t *bytes = malloc((size_t)length);
    if (!bytes) { fclose(file); return NULL; }
    if (fread(bytes, 1u, (size_t)length, file) != (size_t)length) {
        free(bytes); fclose(file); return NULL;
    }
    fclose(file); *size = (size_t)length; return bytes;
}

int main(int argc, char **argv) {
    assert(argc == 3);
    size_t elf_size = 0u, bin_size = 0u;
    uint8_t *elf = read_file(argv[1], &elf_size);
    uint8_t *bin = read_file(argv[2], &bin_size);
    assert(elf != NULL && bin != NULL);

    uint8_t *ram = calloc(1u, 64u * 1024u);
    uint8_t *bin_ram = calloc(1u, DDVM_MACHINE_BIN_RAM_SIZE);
    assert(ram != NULL && bin_ram != NULL);
    uart_capture uart = {{0}, 0u};
    guest_capture console = {{0}, 0u};

    const ddvm_machine_config config = {
        .ram = ram, .ram_size = 64u * 1024u,
        .bin_ram = bin_ram, .bin_ram_size = DDVM_MACHINE_BIN_RAM_SIZE,
        .bin_ram_base = DDVM_MACHINE_BIN_RAM_BASE,
        .ram_base = 0x1000u, .timer_base = 0x20000u,
        .irqc_base = 0x20100u, .uart_base = 0x20200u,
        .timer_irq = 4u, .uart_irq = 5u,
        .uart_tx_context = &uart, .uart_tx = capture_uart,
        .guest_io_context = &console, .guest_write = capture_guest
    };

    ddvm_machine machine;
    assert(ddvm_machine_init(&machine, &config, 0x1000u));
    ddvm_machine_stop(&machine);
    assert(ddvm_machine_load_elf32(&machine, elf, elf_size));
    const uint32_t elf_entry = machine.elf_entry;
    assert(elf_entry != 0u);
    assert(ddvm_machine_load_bin32(&machine, bin, bin_size));
    assert(machine.image_load_address == DDVM_BIN32_LOAD_ADDRESS);
    assert(machine.image_size == bin_size);

    /* Start the ELF console while retaining the separately loaded BIN. */
    machine.reset_entry = elf_entry;
    const ddvm_uart *shared_uart = &machine.uart;
    const ddvm_virtual_timer *shared_timer = &machine.timer;
    const ddvm_irq_controller *shared_irqc = &machine.irqc;
    assert(ddvm_machine_start(&machine));
    assert(machine.cpu.r[15] == elf_entry);

    const char input[] = "bin\n";
    size_t input_offset = 0u;
    uint64_t steps = 0u;
    const char expected[] =
        "DroidDiag ARM32 raw payload\r\nBIN: Hello World!\r\n";
    while (uart.length < sizeof(expected) - 1u &&
           machine.running && steps < 1000000u) {
        if (!machine.uart.rx_ready && input_offset < sizeof(input) - 1u) {
            assert(ddvm_machine_uart_receive(&machine,
                                               (uint8_t)input[input_offset]));
            ++input_offset;
        }
        assert(ddvm_machine_step(&machine));
        ++steps;
    }

    assert(input_offset == sizeof(input) - 1u);
    assert(machine.running);
    assert(machine.last_exception == DDVM_MACHINE_EXCEPTION_SVC);
    assert((machine.cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_USR);
    assert(machine.cpu.r[15] >= DDVM_BIN32_LOAD_ADDRESS);
    assert(machine.cpu.r[15] < DDVM_BIN32_LOAD_ADDRESS + bin_size);
    assert((machine.cpu.r[13] & (DDVM_EXEC_STACK_ALIGNMENT - 1u)) == 0u);
    assert(uart.length == sizeof(expected) - 1u);
    assert(memcmp(uart.bytes, expected, sizeof(expected) - 1u) == 0);
    assert(&machine.uart == shared_uart);
    assert(&machine.timer == shared_timer);
    assert(&machine.irqc == shared_irqc);
    assert(console.length != 0u);
    console.bytes[console.length < sizeof(console.bytes) ?
                  console.length : sizeof(console.bytes) - 1u] = '\0';
    assert(strstr(console.bytes, "DroidDiag DDVM console\n") != NULL);
    assert(strstr(console.bytes, "dd> ") != NULL);

    puts("DDVM ELF-to-BIN handoff on the shared ARM32 machine: PASS");
    free(bin); free(elf); free(bin_ram); free(ram);
    return 0;
}
