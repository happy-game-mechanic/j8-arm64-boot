#include "machine.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEST_CYCLES 5u
#define STEP_LIMIT 2000000u

typedef struct { char bytes[8192]; size_t length; } uart_capture;
typedef struct { char bytes[8192]; size_t length; } guest_capture;

static bool capture_uart(void *context, uint8_t value) {
    uart_capture *capture = (uart_capture *)context;
    if (!capture || capture->length + 1u >= sizeof(capture->bytes)) return false;
    capture->bytes[capture->length++] = (char)value;
    capture->bytes[capture->length] = '\0';
    return true;
}

static bool capture_guest(void *context, uint32_t fd,
                          const uint8_t *data, size_t length) {
    guest_capture *capture = (guest_capture *)context;
    if (!capture || (fd != 1u && fd != 2u) ||
        length >= sizeof(capture->bytes) - capture->length) return false;
    memcpy(capture->bytes + capture->length, data, length);
    capture->length += length;
    capture->bytes[capture->length] = '\0';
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

static void step_machine(ddvm_machine *machine) {
    assert(machine->running);
    assert(ddvm_machine_step(machine));
    assert(machine->running);
}

static void wait_uart_text(ddvm_machine *machine, const uart_capture *uart,
                           const char *expected) {
    for (uint64_t steps = 0u; steps < STEP_LIMIT; ++steps) {
        if (strstr(uart->bytes, expected) != NULL) return;
        step_machine(machine);
    }
    fprintf(stderr, "UART output did not contain: %s\n", expected);
    fprintf(stderr, "UART so far: %s\n", uart->bytes);
    assert(false);
}

static void wait_guest_prompt(ddvm_machine *machine,
                              const guest_capture *console,
                              size_t previous_length) {
    for (uint64_t steps = 0u; steps < STEP_LIMIT; ++steps) {
        if (console->length > previous_length &&
            strstr(console->bytes + previous_length,
                   "DroidDiag DDVM console\n") != NULL &&
            strstr(console->bytes + previous_length, "dd> ") != NULL)
            return;
        step_machine(machine);
    }
    fprintf(stderr, "ELF console did not reach its prompt.\n");
    assert(false);
}

/* The UART has one RX holding register: deliver exactly one consumed byte. */
static void send_line(ddvm_machine *machine, const char *line) {
    for (size_t offset = 0u; line[offset] != '\0'; ++offset) {
        assert(!machine->uart.rx_ready);
        assert(ddvm_machine_uart_receive(machine, (uint8_t)line[offset]));
        uint64_t steps = 0u;
        while (machine->uart.rx_ready && steps < STEP_LIMIT) {
            step_machine(machine);
            ++steps;
        }
        assert(!machine->uart.rx_ready);
    }
}

static unsigned count_text(const char *text, const char *needle) {
    unsigned count = 0u;
    size_t length = strlen(needle);
    const char *cursor = text;
    while ((cursor = strstr(cursor, needle)) != NULL) {
        ++count;
        cursor += length;
    }
    return count;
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
    assert(machine.reset_entry == DDVM_BIN32_LOAD_ADDRESS);

    /* Preserve identities for the complete VM lifetime. */
    const ddvm_uart *shared_uart = &machine.uart;
    const ddvm_virtual_timer *shared_timer = &machine.timer;
    const ddvm_irq_controller *shared_irqc = &machine.irqc;
    const ddvm_memory_bus *shared_bus = &machine.cpu.bus;
    const size_t shared_region_count = machine.cpu.bus.region_count;
    const uint32_t shared_image_address = machine.image_load_address;
    const uint32_t shared_image_size = machine.image_size;

    /* One initialization and one BIN primary start for all five round trips. */
    assert(ddvm_machine_start(&machine));
    assert(machine.cpu.r[15] == DDVM_BIN32_LOAD_ADDRESS);
    wait_uart_text(&machine, &uart, "BIN UART> ");

    uint32_t returned_pc = 0u, returned_sp = 0u, returned_cpsr = 0u;

    for (unsigned cycle = 1u; cycle <= TEST_CYCLES; ++cycle) {
        const size_t console_before = console.length;
        send_line(&machine, "elf\n");
        wait_guest_prompt(&machine, &console, console_before);
        assert(machine.caller_context_depth == 1u);
        assert((machine.cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_USR);
        assert(machine.cpu.r[15] >= elf_entry);

        send_line(&machine, "return\n");
        wait_uart_text(&machine, &uart,
                       "ELF guest returned to BIN.\r\nBIN UART> ");

        char probe[32];
        (void)snprintf(probe, sizeof(probe), "probe-%u\n", cycle);
        send_line(&machine, probe);
        char received[64];
        (void)snprintf(received, sizeof(received),
                       "BIN UART received: probe-%u\r\nBIN UART> ", cycle);
        wait_uart_text(&machine, &uart, received);

        /* RETURN must pop the ELF frame and resume the same BIN caller. */
        assert(machine.caller_context_depth == 0u);
        assert(machine.running && !machine.cpu.halted);
        assert((machine.cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_USR);
        assert(machine.cpu.r[15] >= DDVM_BIN32_LOAD_ADDRESS);
        assert(machine.cpu.r[15] < DDVM_BIN32_LOAD_ADDRESS + bin_size);
        if (cycle == 1u) {
            returned_pc = machine.cpu.r[15];
            returned_sp = machine.cpu.r[13];
            returned_cpsr = machine.cpu.cpsr;
        } else {
            assert(machine.cpu.r[15] == returned_pc);
            assert(machine.cpu.r[13] == returned_sp);
            assert(machine.cpu.cpsr == returned_cpsr);
        }
        assert((machine.cpu.r[13] &
                (DDVM_EXEC_STACK_ALIGNMENT - 1u)) == 0u);
        assert(machine.reset_entry == DDVM_BIN32_LOAD_ADDRESS);
        assert(machine.elf_entry == elf_entry);
        assert(machine.image_load_address == shared_image_address);
        assert(machine.image_size == shared_image_size);
        assert(&machine.uart == shared_uart);
        assert(&machine.timer == shared_timer);
        assert(&machine.irqc == shared_irqc);
        assert(&machine.cpu.bus == shared_bus);
        assert(machine.cpu.bus.region_count == shared_region_count);
    }

    assert(count_text(uart.bytes, "DroidDiag ARM32 raw payload\r\n") == 1u);
    assert(count_text(uart.bytes, "BIN: Hello World!\r\n") == 1u);
    assert(count_text(uart.bytes, "ELF guest returned to BIN.\r\n") ==
           TEST_CYCLES);
    assert(count_text(console.bytes, "DroidDiag DDVM console\n") ==
           TEST_CYCLES);
    assert(count_text(console.bytes, "dd> ") == TEST_CYCLES);
    assert(count_text(console.bytes, "return\\n") == TEST_CYCLES);

    puts("DDVM sustained BIN-to-ELF-to-BIN interactive return (5 cycles): PASS");
    free(bin); free(elf); free(bin_ram); free(ram);
    return 0;
}
