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

#define DDVM_ARM32_N UINT32_C(0x80000000)
#define DDVM_ARM32_Z UINT32_C(0x40000000)
#define DDVM_ARM32_C UINT32_C(0x20000000)
#define DDVM_ARM32_V UINT32_C(0x10000000)

bool ddvm_arm32_init(ddvm_arm32 *cpu, void *memory, size_t memory_size);
bool ddvm_arm32_step(ddvm_arm32 *cpu);
void ddvm_arm32_reset(ddvm_arm32 *cpu, uint32_t entry);

#endif
