#include "runtime.h"

static const char banner[] = "DroidDiag DDVM console\n";
static const char prompt[] = "dd> ";
static const char help[] = "Commands: help, version, ls [path], stat [path], disk, file, verify, exit\n";
static const char version[] = "DroidDiag guest 0.1 (ARM32)\n";
static const char unknown[] = "Unknown command. Type help.\n";
static const char disk_pass[] = "Disk read/write: PASS\n";
static const char disk_fail[] = "Disk read/write: FAIL\n";
static const char verify_pass[] = "Disk persistence: PASS\n";
static const char verify_fail[] = "Disk persistence: FAIL\n";
static const char file_fail[] = "Filesystem read: FAIL\n";
static const char list_fail[] = "Directory list: FAIL\n";
static const char stat_pass[] = "File metadata: PASS\n";
static const char stat_fail[] = "File metadata: FAIL\n";

static int equal(const char *left, const char *right) {
    while (*left && *right) {
        if (*left != *right) return 0;
        ++left;
        ++right;
    }
    return *left == *right;
}

static void make_disk_pattern(unsigned char *sector) {
    for (uint32_t i = 0u; i < 512u; ++i)
        sector[i] = (unsigned char)(i ^ 0xa5u);
}
static int disk_pattern_matches(const unsigned char *sector) {
    for (uint32_t i = 0u; i < 512u; ++i)
        if (sector[i] != (unsigned char)(i ^ 0xa5u)) return 0;
    return 1;
}
static void print(const char *text) {
    uint32_t length = 0u;
    while (text[length] != '\0') ++length;
    (void)ddvm_write(1u, text, length);
}

void _start(void) {
    char command[280];
    print(banner);
    for (;;) {
        uint32_t used = 0u;
        print(prompt);
        while (used + 1u < sizeof(command)) {
            char input = 0;
            if (ddvm_read(&input, 1u) == 0) continue;
            if (input == '\r') continue;
            if (input == '\n') {
                print("\n");
                break;
            }
            if (input == '\b' || input == 0x7f) {
                if (used != 0u) --used;
                continue;
            }
            command[used++] = input;
        }
        command[used] = '\0';

        char *argument = command;
        while (*argument && *argument != ' ') ++argument;
        if (*argument == ' ') {
            *argument++ = '\0';
            while (*argument == ' ') ++argument;
        } else {
            argument = (char *)0;
        }

        if (equal(command, "help")) print(help);
        else if (equal(command, "version")) print(version);
        else if (equal(command, "ls")) {
            const char *path = argument ? argument : "/";
            char listing[256];
            const int32_t count = ddvm_dir_list(path, listing, sizeof(listing));
            if (count >= 0) (void)ddvm_write(1u, listing, (uint32_t)count);
            else print(list_fail);
        } else if (equal(command, "stat")) {
            const char *path = argument ? argument : "/docs/hello.txt";
            uint32_t metadata[5] = {0u,0u,0u,0u,0u};
            const int32_t count = ddvm_file_stat(path, metadata);
            const uint32_t type = metadata[1] & 0170000u;
            const int ok = count == 20 &&
                           (type == 0100000u || type == 0040000u);
            print(ok ? stat_pass : stat_fail);
        } else if (equal(command, "disk")) {
            unsigned char sector[512];
            make_disk_pattern(sector);
            int ok = ddvm_disk_write(1u, sector, 1u) == 512;
            for (uint32_t i = 0u; i < 512u; ++i) sector[i] = 0u;
            ok = ok && ddvm_disk_read(1u, sector, 1u) == 512 &&
                 disk_pattern_matches(sector);
            ok = ok && ddvm_disk_read(0xffffffffu, sector, 1u) < 0;
            ok = ok && ddvm_disk_read(0u, sector, 9u) < 0;
            ok = ok && ddvm_disk_read(0u, (void *)(uintptr_t)0xfffffff0u, 1u) < 0;
            print(ok ? disk_pass : disk_fail);
        } else if (equal(command, "file")) {
            static const char path[] = "/docs/hello.txt";
            char contents[64];
            const int32_t count = ddvm_file_read(path, contents, 0u, sizeof(contents));
            if (count > 0) (void)ddvm_write(1u, contents, (uint32_t)count);
            else print(file_fail);
        } else if (equal(command, "verify")) {
            unsigned char sector[512];
            const int ok = ddvm_disk_read(1u, sector, 1u) == 512 &&
                           disk_pattern_matches(sector);
            print(ok ? verify_pass : verify_fail);
        } else if (equal(command, "exit")) ddvm_exit(0u);
        else if (used != 0u) print(unknown);
    }
}
