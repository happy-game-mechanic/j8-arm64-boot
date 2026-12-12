#include "runtime.h"

static const char banner[] = "DroidDiag DDVM console\n";
static const char prompt[] = "dd> ";
static const char help[] = "Commands: help, version, exit\n";
static const char version[] = "DroidDiag guest 0.1 (ARM32)\n";
static const char unknown[] = "Unknown command. Type help.\n";

static int equal(const char *left, const char *right) {
    while (*left && *right) {
        if (*left != *right) return 0;
        ++left;
        ++right;
    }
    return *left == *right;
}

static void print(const char *text) {
    uint32_t length = 0u;
    while (text[length] != '\0') ++length;
    (void)ddvm_write(1u, text, length);
}

void _start(void) {
    char command[24];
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
        if (equal(command, "help")) print(help);
        else if (equal(command, "version")) print(version);
        else if (equal(command, "exit")) ddvm_exit(0u);
        else if (used != 0u) print(unknown);
    }
}
