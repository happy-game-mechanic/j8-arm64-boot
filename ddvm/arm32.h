#ifndef DDVM_ARM32_H
#define DDVM_ARM32_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t r[16];
    uint32_t cpsr;
    uint8_t *memory;
    size_t memory_size;
    bool halted;
    uint64_t instructions;
} ddvm_arm32;

enum {
    DDVM_ARM32_N = 1u << 31,
    DDVM_ARM32_Z = 1u << 30,
    DDVM_ARM32_C = 1u << 29,
    DDVM_ARM32_V = 1u << 28
};

bool ddvm_arm32_init(ddvm_arm32 *cpu, void *memory, size_t memory_size);
bool ddvm_arm32_step(ddvm_arm32 *cpu);
void ddvm_arm32_reset(ddvm_arm32 *cpu, uint32_t entry);

#endif
