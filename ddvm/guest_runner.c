#include "machine.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct { char bytes[128]; size_t length; uint32_t fd; } guest_capture;
static bool capture_guest_output(void *context, uint32_t fd, const uint8_t *data, size_t length) {
    guest_capture *capture = (guest_capture *)context;
    if (!capture || length > sizeof(capture->bytes) - capture->length) return false;
    memcpy(capture->bytes + capture->length, data, length);
    capture->length += length; capture->fd = fd; return true;
}
static uint8_t *read_file(const char *path, size_t *size) {
    FILE *file = fopen(path, "rb");
    if (!file) return NULL;
    if (fseek(file, 0, SEEK_END) != 0) { fclose(file); return NULL; }
    const long length = ftell(file);
    if (length < 0 || fseek(file, 0, SEEK_SET) != 0) { fclose(file); return NULL; }
    uint8_t *bytes = malloc((size_t)length);
    if (!bytes) { fclose(file); return NULL; }
    if (fread(bytes, 1u, (size_t)length, file) != (size_t)length) {
        free(bytes); fclose(file); return NULL;
    }
    fclose(file); *size = (size_t)length; return bytes;
}
int main(int argc, char **argv) {
    assert(argc == 2);
    size_t elf_size = 0u;
    uint8_t *elf = read_file(argv[1], &elf_size);
    assert(elf != NULL);
    uint8_t *ram = calloc(1u, 64u * 1024u);
    assert(ram != NULL);
    guest_capture output = {{0}, 0u, 0u};
    const ddvm_machine_config config = {
        .ram = ram, .ram_size = 64u * 1024u, .ram_base = 0x1000u,
        .timer_base = 0x20000u, .irqc_base = 0x20100u, .uart_base = 0x20200u,
        .timer_irq = 4u, .uart_irq = 5u,
        .guest_io_context = &output, .guest_write = capture_guest_output
    };
    ddvm_machine machine;
    assert(ddvm_machine_init(&machine, &config, 0x1000u));
    ddvm_machine_stop(&machine);
    assert(ddvm_machine_load_elf32(&machine, elf, elf_size));
    assert(machine.reset_entry == 0x1000u);
    assert(ddvm_machine_start(&machine));
    machine.cpu.r[13] = 0x10ff0u;
    const ddvm_stop_reason reason = ddvm_machine_run(&machine, 1000u);
    static const char expected[] = "DroidDiag ARM32 guest: hello from DDVM\n";
    assert(reason == DDVM_STOP_GUEST_EXIT);
    assert(machine.exit_status == 19u);
    assert(output.fd == 1u && output.length == sizeof(expected) - 1u);
    assert(memcmp(output.bytes, expected, sizeof(expected) - 1u) == 0);
    printf("DDVM guest ELF: PASS (exit=%u, output=%zu bytes)\n", machine.exit_status, output.length);
    free(ram); free(elf); return 0;
}
