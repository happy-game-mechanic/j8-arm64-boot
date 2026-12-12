#include "machine.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct { char bytes[1024]; size_t length; uint32_t fd; } guest_capture;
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
static size_t run_guest_commands(ddvm_machine *machine, const char *input,
                                 uint64_t instruction_limit) {
    size_t offset = 0u;
    uint64_t steps = 0u;
    const size_t input_length = strlen(input);
    while (machine->running && steps < instruction_limit) {
        if (!machine->uart.rx_ready && offset < input_length) {
            assert(ddvm_machine_uart_receive(machine, (uint8_t)input[offset]));
            ++offset;
        }
        if (!ddvm_machine_step(machine)) {
            fprintf(stderr,
                    "DDVM guest step failed: pc=%08x cpsr=%08x stop=%u exception=%u exception_pc=%08x\n",
                    machine->cpu.r[15], machine->cpu.cpsr,
                    (unsigned)machine->stop_reason,
                    (unsigned)machine->last_exception,
                    machine->last_exception_address);
            return offset;
        }
        ++steps;
    }
    assert(!machine->running && machine->stop_reason == DDVM_STOP_GUEST_EXIT);
    return offset;
}
static void put16(uint8_t *p, uint16_t v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); }
static void put32(uint8_t *p, uint32_t v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); p[2]=(uint8_t)(v>>16); p[3]=(uint8_t)(v>>24); }
static void inode_set(uint8_t *disk, uint32_t number, uint16_t mode,
                      uint32_t size, uint32_t data_block, uint32_t block_size) {
    uint8_t *p = disk + 5u*block_size + (size_t)(number-1u)*128u;
    put16(p, mode); put32(p+4u, size); put16(p+26u, 1u);
    put32(p+28u, block_size/512u); put32(p+40u, data_block);
}
static void dir_entry(uint8_t *p, uint32_t ino, uint16_t rec,
                      uint8_t name_len, uint8_t type, const char *name) {
    put32(p,ino); put16(p+4u,rec); p[6]=name_len; p[7]=type;
    memcpy(p+8u,name,name_len);
}
static void make_ext2_fixture(uint8_t *disk) {
    const uint32_t bs=1024u;
    uint8_t *s=disk+1024u, *g=disk+2048u;
    const char file[]="DDVM ext2 file read: PASS\n";
    memset(disk,0,64u*512u);
    put32(s,16u); put32(s+4u,32u); put32(s+12u,20u); put32(s+16u,12u);
    put32(s+20u,1u); put32(s+24u,0u); put32(s+32u,31u);
    put32(s+40u,16u); put16(s+56u,0xef53u); put32(s+76u,1u);
    put32(s+84u,11u); put16(s+88u,128u);
    put32(g,3u); put32(g+4u,4u); put32(g+8u,5u);
    put16(g+12u,20u); put16(g+14u,12u); put16(g+16u,1u);
    inode_set(disk,2u,0040755u,bs,6u,bs);
    inode_set(disk,3u,0040755u,bs,7u,bs);
    inode_set(disk,4u,0100644u,(uint32_t)(sizeof(file)-1u),8u,bs);
    dir_entry(disk+6u*bs,2u,12u,1u,2u,".");
    dir_entry(disk+6u*bs+12u,2u,12u,2u,2u,"..");
    dir_entry(disk+6u*bs+24u,3u,(uint16_t)(bs-24u),4u,2u,"docs");
    dir_entry(disk+7u*bs,3u,12u,1u,2u,".");
    dir_entry(disk+7u*bs+12u,2u,12u,2u,2u,"..");
    dir_entry(disk+7u*bs+24u,4u,(uint16_t)(bs-24u),9u,1u,"hello.txt");
    memcpy(disk+8u*bs,file,sizeof(file)-1u);
}
int main(int argc, char **argv) {
    assert(argc == 2);
    size_t elf_size = 0u;
    uint8_t *elf = read_file(argv[1], &elf_size);
    assert(elf != NULL);
    uint8_t *ram = calloc(1u, 64u * 1024u);
    uint8_t *disk = calloc(64u, DDVM_BLOCK_SECTOR_SIZE);
    assert(ram != NULL && disk != NULL);
    make_ext2_fixture(disk);
    guest_capture output = {{0}, 0u, 0u};
    const ddvm_machine_config config = {
        .ram = ram, .ram_size = 64u * 1024u, .block_storage = disk,
        .block_storage_size = 64u * DDVM_BLOCK_SECTOR_SIZE, .ram_base = 0x1000u,
        .timer_base = 0x20000u, .irqc_base = 0x20100u, .uart_base = 0x20200u,
        .timer_irq = 4u, .uart_irq = 5u,
        .guest_io_context = &output, .guest_write = capture_guest_output
    };
    ddvm_machine machine;
    assert(ddvm_machine_init(&machine, &config, 0x1000u));
    ddvm_machine_stop(&machine);
    assert(ddvm_machine_load_elf32(&machine, elf, elf_size));
    assert(machine.reset_entry == 0x1038u);
    assert(ddvm_machine_start(&machine) && machine.cpu.r[13] == 0x11000u);
    const char first[] = "help\nversion\nls\nls /docs\nls /docs/hello.txt\nstat\nstat /docs\nstat /missing\ndisk\nfile\nexit\n";
    const size_t first_count = run_guest_commands(&machine, first, 500000u);
    assert(first_count == sizeof(first) - 1u);
    assert(memcmp(disk + DDVM_BLOCK_SECTOR_SIZE, "\xa5\xa4\xa7\xa6", 4u) == 0);
    assert(ddvm_machine_start(&machine));
    const char second[] = "verify\nexit\n";
    const size_t second_count = run_guest_commands(&machine, second, 200000u);
    assert(second_count == sizeof(second) - 1u);
    assert(output.fd == 1u && output.length < sizeof(output.bytes));
    output.bytes[output.length] = '\0';
    assert(strstr(output.bytes, "DroidDiag DDVM console\n") != NULL);
    assert(strstr(output.bytes, "Commands: help, version, ls [path], stat [path], disk, file, verify, exit\n") != NULL);
    assert(strstr(output.bytes, "docs\n") != NULL);
    assert(strstr(output.bytes, "hello.txt\n") != NULL);
    assert(strstr(output.bytes, "Directory list: FAIL\n") != NULL);
    assert(strstr(output.bytes, "File metadata: PASS\n") != NULL);
    assert(strstr(output.bytes, "File metadata: FAIL\n") != NULL);
    assert(strstr(output.bytes, "DroidDiag guest 0.1 (ARM32)\n") != NULL);
    assert(strstr(output.bytes, "Disk read/write: PASS\n") != NULL);
    assert(strstr(output.bytes, "DDVM ext2 file read: PASS\n") != NULL);
    assert(strstr(output.bytes, "Disk persistence: PASS\n") != NULL);
    assert(strstr(output.bytes, "Disk read/write: FAIL\n") == NULL);
    assert(strstr(output.bytes, "Disk persistence: FAIL\n") == NULL);
    printf("DDVM ARM32 guest filesystem path navigation and block persistence: PASS (%zu + %zu input bytes)\n",
           first_count, second_count);
    free(disk); free(ram); free(elf); return 0;
}
