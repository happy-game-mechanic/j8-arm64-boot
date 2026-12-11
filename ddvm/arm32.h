#ifndef DDVM_ARM32_H
#define DDVM_ARM32_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t r[16];
    uint32_t cpsr;
    uint32_t spsr[6];
    uint32_t banked[6][7];
    uint8_t *memory;
    size_t memory_size;
    bool halted;
    uint64_t instructions;
} ddvm_arm32;

#define DDVM_ARM32_N UINT32_C(0x80000000)
#define DDVM_ARM32_Z UINT32_C(0x40000000)
#define DDVM_ARM32_C UINT32_C(0x20000000)
#define DDVM_ARM32_V UINT32_C(0x10000000)
#define DDVM_ARM32_MODE_MASK UINT32_C(0x1f)
#define DDVM_ARM32_MODE_USR UINT32_C(0x10)
#define DDVM_ARM32_MODE_FIQ UINT32_C(0x11)
#define DDVM_ARM32_MODE_IRQ UINT32_C(0x12)
#define DDVM_ARM32_MODE_SVC UINT32_C(0x13)
#define DDVM_ARM32_MODE_ABT UINT32_C(0x17)
#define DDVM_ARM32_MODE_UND UINT32_C(0x1b)
#define DDVM_ARM32_MODE_SYS UINT32_C(0x1f)

bool ddvm_arm32_init(ddvm_arm32 *cpu, void *memory, size_t memory_size);
bool ddvm_arm32_step(ddvm_arm32 *cpu);
void ddvm_arm32_reset(ddvm_arm32 *cpu, uint32_t entry);

/* Exception injection uses architectural ARM-state return offsets. */
bool ddvm_arm32_raise_undefined(ddvm_arm32 *cpu, uint32_t instruction_address);
bool ddvm_arm32_raise_irq(ddvm_arm32 *cpu);
bool ddvm_arm32_raise_prefetch_abort(ddvm_arm32 *cpu, uint32_t faulting_address);
bool ddvm_arm32_raise_data_abort(ddvm_arm32 *cpu, uint32_t faulting_address);

#endif
