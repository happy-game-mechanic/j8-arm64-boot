#include "machine.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { char bytes[256]; size_t length; } uart_capture;

static bool capture_uart(void *context, uint8_t value) {
    uart_capture *capture = (uart_capture *)context;
    if (!capture || capture->length >= sizeof(capture->bytes)) return false;
    capture->bytes[capture->length++] = (char)value;
    return true;
}

static void send_uart_input(ddvm_machine *machine, const char *input, size_t length) {
    for (size_t i = 0u; i < length; ++i) {
        uint64_t steps = 0u;
        while (machine->uart.rx_ready && machine->running && steps < 100000u) {
            assert(ddvm_machine_step(machine));
            ++steps;
        }
        assert(machine->running && !machine->uart.rx_ready);
        assert(ddvm_machine_uart_receive(machine, (uint8_t)input[i]));
        steps = 0u;
        while (machine->uart.rx_ready && machine->running && steps < 100000u) {
            assert(ddvm_machine_step(machine));
            ++steps;
        }
        assert(machine->running && !machine->uart.rx_ready);
    }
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
    assert(argc == 2);
    size_t image_size = 0u;
    uint8_t *image = read_file(argv[1], &image_size);
    assert(image != NULL);
    uint8_t *low_ram = calloc(1u, 64u * 1024u);
    uint8_t *bin_ram = calloc(1u, DDVM_MACHINE_BIN_RAM_SIZE);
    uint8_t *framebuffer = calloc(1u, DDVM_MACHINE_FRAMEBUFFER_SIZE);
    assert(low_ram != NULL && bin_ram != NULL && framebuffer != NULL);
    uart_capture output = {{0}, 0u};
    const ddvm_machine_config config = {
        .ram = low_ram, .ram_size = 64u * 1024u,
        .bin_ram = bin_ram, .bin_ram_size = DDVM_MACHINE_BIN_RAM_SIZE,
        .bin_ram_base = DDVM_MACHINE_BIN_RAM_BASE,
        .framebuffer = framebuffer,
        .framebuffer_size = DDVM_MACHINE_FRAMEBUFFER_SIZE,
        .framebuffer_base = DDVM_MACHINE_FRAMEBUFFER_BASE,
        .ram_base = 0x1000u, .timer_base = 0x20000u,
        .irqc_base = 0x20100u, .uart_base = 0x20200u,
        .timer_irq = 4u, .uart_irq = 5u,
        .uart_tx_context = &output, .uart_tx = capture_uart
    };
    ddvm_machine machine;
    assert(ddvm_machine_init(&machine, &config, 0x1000u));
    assert(machine.cpu.bus.region_count == 8u);
    ddvm_machine_stop(&machine);
    assert(ddvm_machine_load_bin32(&machine, image, image_size));
    assert(machine.image_load_address == DDVM_BIN32_LOAD_ADDRESS);
    assert(machine.reset_entry == DDVM_BIN32_LOAD_ADDRESS);
    assert(ddvm_machine_start(&machine));
    assert(machine.cpu.r[15] == DDVM_BIN32_LOAD_ADDRESS);

    const char initial[] =
        "DroidDiag ARM32 raw payload\r\n"
        "BIN: Hello World!\r\n"
        "Type elf to launch the ELF guest.\r\n"
        "BIN UART> ";
    const char expected[] =
        "DroidDiag ARM32 raw payload\r\n"
        "BIN: Hello World!\r\n"
        "Type elf to launch the ELF guest.\r\n"
        "BIN UART> "
        "BIN UART received: hello\r\n"
        "BIN UART> ";
    uint64_t steps = 0u;
    while (output.length < sizeof(initial) - 1u && machine.running &&
           steps < 10000000u) {
        if (!ddvm_machine_step(&machine)) {
            uint32_t instruction = 0u;
            const uint32_t failed_pc = machine.cpu.r[15] - 4u;
            (void)ddvm_bus_read(&machine.cpu.bus, failed_pc, 4u,
                                DDVM_ACCESS_READ, &instruction);
            fprintf(stderr, "BIN boot step failed: pc=%08x instruction=%08x exception=%u address=%08x output=%zu\n",
                    failed_pc, instruction, (unsigned)machine.last_exception,
                    machine.last_exception_address, output.length);
            return 2;
        }
        ++steps;
    }
    assert(output.length == sizeof(initial) - 1u);
    assert(memcmp(output.bytes, initial, sizeof(initial) - 1u) == 0);

    /* The primary BIN initializes the controller and paints the framebuffer. */
    assert(machine.display.status == DDVM_DISPLAY_STATUS_ACTIVE);
    assert(machine.display.width == 640u && machine.display.height == 480u);
    assert(machine.display.format == DDVM_DISPLAY_FORMAT_RGB565);
    assert(machine.display.framebuffer_address == DDVM_MACHINE_FRAMEBUFFER_BASE);
    assert(machine.framebuffer == framebuffer);
    const uint16_t *pixels = (const uint16_t *)framebuffer;
    assert(pixels[16u * 640u + 24u] == UINT16_C(0xffff)); /* D glyph. */
    assert(pixels[10u * 640u + 10u] == UINT16_C(0x0000)); /* Black framebuffer background. */
    assert(pixels[140u * 640u + 10u] == UINT16_C(0xf800)); /* Red bar. */
    assert(pixels[140u * 640u + 90u] == UINT16_C(0x07e0)); /* Green bar. */
    assert(pixels[140u * 640u + 170u] == UINT16_C(0x001f)); /* Blue bar. */
    assert(pixels[140u * 640u + 250u] == UINT16_C(0xffe0)); /* Yellow bar. */
    assert(pixels[140u * 640u + 330u] == UINT16_C(0x07ff)); /* Cyan bar. */
    assert(pixels[140u * 640u + 410u] == UINT16_C(0xf81f)); /* Magenta bar. */
    assert(pixels[140u * 640u + 490u] == UINT16_C(0xffff)); /* White bar. */
    assert(pixels[140u * 640u + 570u] == UINT16_C(0x8410)); /* Gray bar. */
    assert(pixels[330u * 640u + 600u] == UINT16_C(0x0000)); /* Zeroed framebuffer background. */
    send_uart_input(&machine, "hello\n", sizeof("hello\n") - 1u);
    steps = 0u;
    while (output.length < sizeof(expected) - 1u && machine.running &&
           steps < 1000000u) {
        assert(ddvm_machine_step(&machine));
        ++steps;
    }
    assert(output.length == sizeof(expected) - 1u);
    assert(memcmp(output.bytes, expected, sizeof(expected) - 1u) == 0);
    assert(machine.running);
    assert(machine.last_exception == DDVM_MACHINE_EXCEPTION_NONE);
    puts("DDVM primary BIN boot, virtual display initialization, guest graphics API, framebuffer and UART: PASS");
    free(framebuffer); free(image); free(bin_ram); free(low_ram);
    return 0;
}
