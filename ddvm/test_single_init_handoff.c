#include "machine.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char bytes[4096];
    size_t length;
} capture;

static bool capture_uart(void *context, uint8_t value) {
    capture *out = (capture *)context;
    if (!out || out->length >= sizeof(out->bytes)) return false;
    out->bytes[out->length++] = (char)value;
    return true;
}

static bool capture_guest(void *context, uint32_t fd,
                          const uint8_t *data, size_t length) {
    capture *out = (capture *)context;
    if (!out || (fd != 1u && fd != 2u) ||
        length > sizeof(out->bytes) - out->length) return false;
    memcpy(out->bytes + out->length, data, length);
    out->length += length;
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

static void put_le32(uint8_t *destination, uint32_t value) {
    destination[0] = (uint8_t)value;
    destination[1] = (uint8_t)(value >> 8);
    destination[2] = (uint8_t)(value >> 16);
    destination[3] = (uint8_t)(value >> 24);
}

static void drive_until_return(ddvm_machine *machine,
                               const char *input, size_t input_length) {
    size_t offset = 0u;
    uint64_t steps = 0u;
    bool entered_guest = machine->caller_context_depth != 0u;
    while (machine->running &&
           (!entered_guest || machine->caller_context_depth != 0u) &&
           steps < 1000000u) {
        if (machine->caller_context_depth != 0u)
            entered_guest = true;
        if (!machine->uart.rx_ready && offset < input_length) {
            assert(ddvm_machine_uart_receive(machine, (uint8_t)input[offset]));
            ++offset;
        }
        assert(ddvm_machine_step(machine));
        ++steps;
    }
    assert(entered_guest);
    assert(machine->caller_context_depth == 0u);
    assert(offset == input_length);
    assert(machine->running);
}

static void drive_until_exit(ddvm_machine *machine,
                             const char *input, size_t input_length) {
    size_t offset = 0u;
    uint64_t steps = 0u;
    while (machine->running && steps < 1000000u) {
        if (!machine->uart.rx_ready && offset < input_length) {
            assert(ddvm_machine_uart_receive(machine, (uint8_t)input[offset]));
            ++offset;
        }
        assert(ddvm_machine_step(machine));
        ++steps;
    }
    assert(offset == input_length);
    assert(!machine->running);
    assert(machine->stop_reason == DDVM_STOP_GUEST_EXIT);
    assert(machine->exit_status == 0u);
}

static void allocate_machine(ddvm_machine *machine,
                             uint8_t **ram, uint8_t **bin_ram,
                             capture *uart, capture *console,
                             ddvm_machine_config *config) {
    *ram = calloc(1u, 64u * 1024u);
    *bin_ram = calloc(1u, DDVM_MACHINE_BIN_RAM_SIZE);
    assert(*ram != NULL && *bin_ram != NULL);
    *config = (ddvm_machine_config){
        .ram = *ram,
        .ram_size = 64u * 1024u,
        .bin_ram = *bin_ram,
        .bin_ram_size = DDVM_MACHINE_BIN_RAM_SIZE,
        .bin_ram_base = DDVM_MACHINE_BIN_RAM_BASE,
        .ram_base = 0x1000u,
        .timer_base = 0x20000u,
        .irqc_base = 0x20100u,
        .uart_base = 0x20200u,
        .timer_irq = 4u,
        .uart_irq = 5u,
        .uart_tx_context = uart,
        .uart_tx = capture_uart,
        .guest_io_context = console,
        .guest_write = capture_guest
    };
    assert(ddvm_machine_init(machine, config, 0x1000u));
    ddvm_machine_stop(machine);
}

static void test_bin_to_elf(const uint8_t *elf, size_t elf_size) {
    uint8_t *ram = NULL, *bin_ram = NULL;
    capture uart = {{0}, 0u}, console = {{0}, 0u};
    ddvm_machine_config config;
    ddvm_machine machine;
    allocate_machine(&machine, &ram, &bin_ram, &uart, &console, &config);

    assert(ddvm_machine_load_elf32(&machine, elf, elf_size));
    const uint32_t elf_entry = machine.elf_entry;
    assert(elf_entry != 0u);

    /* BIN: preserve r4, enter ELF, then exit at the saved continuation. */
    uint8_t bin[12];
    put_le32(bin, 0xE3A04044u);       /* MOV r4, #0x44 */
    put_le32(bin + 4u, 0xEF00000Cu);  /* SVC #12: execute ELF */
    put_le32(bin + 8u, 0xEF000000u);  /* SVC #0: exit after return */
    assert(ddvm_machine_load_bin32(&machine, bin, sizeof(bin)));

    const ddvm_uart *shared_uart = &machine.uart;
    const ddvm_virtual_timer *shared_timer = &machine.timer;
    const ddvm_irq_controller *shared_irqc = &machine.irqc;
    assert(ddvm_machine_start(&machine)); /* The only start for this session. */
    assert(machine.cpu.r[15] == DDVM_BIN32_LOAD_ADDRESS);
    assert(ddvm_machine_step(&machine));
    assert(machine.cpu.r[4] == 0x44u);
    assert(ddvm_machine_step(&machine));
    assert(machine.caller_context_depth == 1u);
    assert(machine.cpu.r[15] == elf_entry);
    assert((machine.cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_USR);

    static const char return_command[] = "return\n";
    drive_until_return(&machine, return_command, sizeof(return_command) - 1u);
    assert(machine.cpu.r[15] == DDVM_BIN32_LOAD_ADDRESS + 8u);
    assert(machine.cpu.r[4] == 0x44u);
    assert((machine.cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_USR);
    assert(&machine.uart == shared_uart);
    assert(&machine.timer == shared_timer);
    assert(&machine.irqc == shared_irqc);

    /* The instruction immediately after the original SVC resumes and exits. */
    assert(ddvm_machine_step(&machine));
    assert(!machine.running && machine.stop_reason == DDVM_STOP_GUEST_EXIT);
    assert(machine.exit_status == 0u);
    assert(console.length != 0u);
    assert(console.length < sizeof(console.bytes));
    console.bytes[console.length] = '\0';
    assert(strstr(console.bytes, "DroidDiag DDVM console\n") != NULL);

    free(bin_ram);
    free(ram);
}

static void test_elf_to_bin(const uint8_t *elf, size_t elf_size) {
    uint8_t *ram = NULL, *bin_ram = NULL;
    capture uart = {{0}, 0u}, console = {{0}, 0u};
    ddvm_machine_config config;
    ddvm_machine machine;
    allocate_machine(&machine, &ram, &bin_ram, &uart, &console, &config);

    assert(ddvm_machine_load_elf32(&machine, elf, elf_size));
    const uint32_t elf_entry = machine.elf_entry;
    assert(elf_entry != 0u);

    /* BIN writes one byte to the shared PL011, clobbers r4, then returns. */
    const uint32_t bin_words[] = {
        0xE3001000u, /* MOVW r1, #0 */
        0xE3401900u, /* MOVT r1, #0x0900 => PL011 base 0x09000000 */
        0xE3A00042u, /* MOV r0, #'B' */
        0xE5810000u, /* STR r0, [r1] */
        0xE3A04066u, /* MOV r4, #0x66 (must not leak into caller) */
        0xEF00000Eu  /* SVC #14: return to the saved ELF continuation */
    };
    uint8_t bin[sizeof(bin_words)];
    for (size_t i = 0; i < sizeof(bin_words) / sizeof(bin_words[0]); ++i)
        put_le32(bin + i * 4u, bin_words[i]);
    assert(ddvm_machine_load_bin32(&machine, bin, sizeof(bin)));

    machine.reset_entry = elf_entry;
    const ddvm_uart *shared_uart = &machine.uart;
    const ddvm_virtual_timer *shared_timer = &machine.timer;
    const ddvm_irq_controller *shared_irqc = &machine.irqc;
    assert(ddvm_machine_start(&machine)); /* The only start for this session. */
    assert(machine.cpu.r[15] == elf_entry);

    static const char bin_command[] = "bin\n";
    drive_until_return(&machine, bin_command, sizeof(bin_command) - 1u);
    assert(machine.caller_context_depth == 0u);
    assert(machine.cpu.r[15] >= 0x1000u && machine.cpu.r[15] < 0x11000u);
    assert((machine.cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_USR);
    assert(uart.length == 1u && uart.bytes[0] == 'B');
    assert(&machine.uart == shared_uart);
    assert(&machine.timer == shared_timer);
    assert(&machine.irqc == shared_irqc);

    /* The ELF shell is still alive at its original continuation. */
    static const char exit_command[] = "exit\n";
    drive_until_exit(&machine, exit_command, sizeof(exit_command) - 1u);
    assert(console.length != 0u && console.length < sizeof(console.bytes));
    console.bytes[console.length] = '\0';
    const char *first_prompt = strstr(console.bytes, "dd> ");
    assert(first_prompt != NULL);
    assert(strstr(first_prompt + 4u, "dd> ") != NULL);

    free(bin_ram);
    free(ram);
}

static void drive_until_depth(ddvm_machine *machine, uint32_t depth,
                              const char *input, size_t input_length) {
    size_t offset = 0u;
    uint64_t steps = 0u;
    while (machine->running && machine->caller_context_depth != depth &&
           steps < 1000000u) {
        if (!machine->uart.rx_ready && offset < input_length) {
            assert(ddvm_machine_uart_receive(machine, (uint8_t)input[offset]));
            ++offset;
        }
        assert(ddvm_machine_step(machine));
        ++steps;
    }
    assert(machine->running);
    assert(machine->caller_context_depth == depth);
    assert(offset == input_length);
}

static void drive_until_uart_length(ddvm_machine *machine, capture *uart,
                                    size_t target, const char *input,
                                    size_t input_length) {
    size_t offset = 0u;
    uint64_t steps = 0u;
    while (machine->running && uart->length < target && steps < 1000000u) {
        if (!machine->uart.rx_ready && offset < input_length) {
            assert(ddvm_machine_uart_receive(machine, (uint8_t)input[offset]));
            ++offset;
        }
        assert(ddvm_machine_step(machine));
        ++steps;
    }
    assert(machine->running);
    assert(uart->length >= target);
    assert(offset == input_length);
}

static void test_real_bin_to_elf(const uint8_t *elf, size_t elf_size,
                                 const uint8_t *bin, size_t bin_size) {
    uint8_t *ram = NULL, *bin_ram = NULL;
    capture uart = {{0}, 0u}, console = {{0}, 0u};
    ddvm_machine_config config;
    ddvm_machine machine;
    allocate_machine(&machine, &ram, &bin_ram, &uart, &console, &config);

    assert(ddvm_machine_load_elf32(&machine, elf, elf_size));
    const uint32_t elf_entry = machine.elf_entry;
    assert(elf_entry != 0u);
    assert(ddvm_machine_load_bin32(&machine, bin, bin_size));

    const ddvm_uart *shared_uart = &machine.uart;
    const ddvm_virtual_timer *shared_timer = &machine.timer;
    const ddvm_irq_controller *shared_irqc = &machine.irqc;
    assert(ddvm_machine_start(&machine)); /* Exactly one VM start. */

    static const char initial[] =
        "DroidDiag ARM32 raw payload\r\n"
        "BIN: Hello World!\r\n"
        "Type elf to launch the ELF guest.\r\n"
        "BIN UART> ";
    drive_until_uart_length(&machine, &uart, sizeof(initial) - 1u, NULL, 0u);
    assert(memcmp(uart.bytes, initial, sizeof(initial) - 1u) == 0);

    static const char launch[] = "elf\n";
    drive_until_depth(&machine, 1u, launch, sizeof(launch) - 1u);
    assert(machine.cpu.r[15] == elf_entry);
    assert((machine.cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_USR);

    static const char return_command[] = "return\n";
    drive_until_depth(&machine, 0u, return_command,
                      sizeof(return_command) - 1u);
    assert(machine.cpu.r[15] >= DDVM_BIN32_LOAD_ADDRESS);
    assert(machine.cpu.r[15] < DDVM_BIN32_LOAD_ADDRESS + bin_size);
    assert((machine.cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_USR);
    assert(&machine.uart == shared_uart);
    assert(&machine.timer == shared_timer);
    assert(&machine.irqc == shared_irqc);

    static const char returned[] = "ELF guest returned to BIN.\r\nBIN UART> ";
    const size_t returned_target = uart.length + sizeof(returned) - 1u;
    drive_until_uart_length(&machine, &uart, returned_target, NULL, 0u);
    assert(uart.length < sizeof(uart.bytes));
    uart.bytes[uart.length] = '\0';
    assert(strstr(uart.bytes, "Starting ELF guest...\r\n") != NULL);
    assert(strstr(uart.bytes, returned) != NULL);

    static const char hello[] = "hello\n";
    static const char resumed[] = "BIN UART received: hello\r\nBIN UART> ";
    const size_t resumed_target = uart.length + sizeof(resumed) - 1u;
    drive_until_uart_length(&machine, &uart, resumed_target,
                            hello, sizeof(hello) - 1u);
    assert(uart.length < sizeof(uart.bytes));
    uart.bytes[uart.length] = '\0';
    assert(strstr(uart.bytes, resumed) != NULL);

    assert(console.length != 0u && console.length < sizeof(console.bytes));
    console.bytes[console.length] = '\0';
    assert(strstr(console.bytes, "DroidDiag DDVM console\n") != NULL);
    assert(machine.initialized && machine.running);
    assert(machine.caller_context_depth == 0u);

    free(bin_ram);
    free(ram);
}

int main(int argc, char **argv) {
    assert(argc == 3);
    size_t elf_size = 0u, bin_size = 0u;
    uint8_t *elf = read_file(argv[1], &elf_size);
    uint8_t *bin = read_file(argv[2], &bin_size);
    assert(elf != NULL && bin != NULL);

    test_bin_to_elf(elf, elf_size);
    test_elf_to_bin(elf, elf_size);
    test_real_bin_to_elf(elf, elf_size, bin, bin_size);

    puts("DDVM single-initialization BIN UART -> ELF guest -> BIN return: PASS");
    free(bin);
    free(elf);
    return 0;
}
