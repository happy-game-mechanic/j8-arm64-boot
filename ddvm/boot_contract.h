#ifndef DDVM_BOOT_CONTRACT_H
#define DDVM_BOOT_CONTRACT_H

#include "arm32.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

/*
 * Shared executable handoff ABI for DDVM's single ARM32 machine.
 *
 * The contract describes CPU state only. The caller must independently
 * validate that entry_point is executable RAM and stack_pointer is writable
 * RAM before applying a handoff. Device mappings and host callbacks remain
 * owned by the machine and are deliberately excluded from saved contexts.
 */
#define DDVM_EXEC_ABI_VERSION UINT32_C(1)
#define DDVM_EXEC_ABI_REG_VERSION 0u
#define DDVM_EXEC_ABI_REG_SERVICES 1u
#define DDVM_EXEC_ABI_REG_BOOT_INFO 2u
#define DDVM_EXEC_STACK_ALIGNMENT 8u
#define DDVM_EXEC_INITIAL_CPSR DDVM_ARM32_MODE_USR

/* Existing standalone DroidDiag raw payload link profile. */
#define DDVM_BIN32_LOAD_ADDRESS UINT32_C(0x80008000)
#define DDVM_BIN32_ENTRY_OFFSET UINT32_C(0)

typedef struct {
    uint32_t entry_point;
    uint32_t stack_pointer;
    uint32_t r0;
    uint32_t r1;
    uint32_t r2;
    uint32_t cpsr;
} ddvm_arm32_handoff;

typedef struct {
    uint32_t r[16];
    uint32_t cpsr;
    uint32_t spsr[6];
    uint32_t banked[6][7];
    uint32_t mmu_fault_kind;
    uint32_t mmu_fault_access;
    uint32_t mmu_fault_virtual_address;
    uint32_t mmu_fault_fsr;
    uint32_t mmu_dfsr;
    uint32_t mmu_ifsr;
    uint32_t mmu_dfar;
    uint32_t mmu_ifar;
    uint32_t mmu_sctlr;
    uint32_t mmu_ttbr0;
    uint32_t mmu_ttbr1;
    uint32_t mmu_ttbcr;
    uint32_t mmu_dacr;
    bool mmu_enabled;
    bool halted;
    bool irq_pending;
    uint64_t instructions;
} ddvm_arm32_context;

static inline bool ddvm_arm32_handoff_valid(const ddvm_arm32_handoff *handoff) {
    if (!handoff || (handoff->entry_point & 3u) != 0u ||
        (handoff->stack_pointer & (DDVM_EXEC_STACK_ALIGNMENT - 1u)) != 0u)
        return false;
    /* Initial interoperable ABI is ARM state, little-endian, User mode. */
    return (handoff->cpsr & DDVM_ARM32_MODE_MASK) == DDVM_EXEC_INITIAL_CPSR &&
           (handoff->cpsr & (UINT32_C(1) << 5)) == 0u &&
           (handoff->cpsr & (UINT32_C(1) << 9)) == 0u;
}

/* Caller must validate the entry and stack addresses against the memory map. */
static inline bool ddvm_arm32_apply_handoff(ddvm_arm32 *cpu,
                                            const ddvm_arm32_handoff *handoff) {
    if (!cpu || !ddvm_arm32_handoff_valid(handoff))
        return false;
    cpu->r[0] = handoff->r0;
    cpu->r[1] = handoff->r1;
    cpu->r[2] = handoff->r2;
    cpu->r[13] = handoff->stack_pointer;
    cpu->r[15] = handoff->entry_point;
    cpu->cpsr = handoff->cpsr;
    cpu->halted = false;
    cpu->irq_pending = false;
    cpu->instructions = 0u;
    return true;
}

/* Save architectural state without copying the machine's memory bus/devices. */
static inline bool ddvm_arm32_context_save(const ddvm_arm32 *cpu,
                                           ddvm_arm32_context *context) {
    if (!cpu || !context)
        return false;
    memcpy(context->r, cpu->r, sizeof(context->r));
    context->cpsr = cpu->cpsr;
    memcpy(context->spsr, cpu->spsr, sizeof(context->spsr));
    memcpy(context->banked, cpu->banked, sizeof(context->banked));
    context->mmu_fault_kind = cpu->mmu_fault.kind;
    context->mmu_fault_access = cpu->mmu_fault.access;
    context->mmu_fault_virtual_address = cpu->mmu_fault.virtual_address;
    context->mmu_fault_fsr = cpu->mmu_fault.fsr;
    context->mmu_dfsr = cpu->mmu_dfsr;
    context->mmu_ifsr = cpu->mmu_ifsr;
    context->mmu_dfar = cpu->mmu_dfar;
    context->mmu_ifar = cpu->mmu_ifar;
    context->mmu_sctlr = cpu->mmu_sctlr;
    context->mmu_ttbr0 = cpu->mmu_ttbr0;
    context->mmu_ttbr1 = cpu->mmu_ttbr1;
    context->mmu_ttbcr = cpu->mmu_ttbcr;
    context->mmu_dacr = cpu->mmu_dacr;
    context->mmu_enabled = cpu->mmu_enabled;
    context->halted = cpu->halted;
    context->irq_pending = cpu->irq_pending;
    context->instructions = cpu->instructions;
    return true;
}

static inline bool ddvm_arm32_context_restore(ddvm_arm32 *cpu,
                                              const ddvm_arm32_context *context) {
    if (!cpu || !context || (context->r[15] & 3u) != 0u)
        return false;
    const uint32_t mode = context->cpsr & DDVM_ARM32_MODE_MASK;
    if (mode != DDVM_ARM32_MODE_USR && mode != DDVM_ARM32_MODE_FIQ &&
        mode != DDVM_ARM32_MODE_IRQ && mode != DDVM_ARM32_MODE_SVC &&
        mode != DDVM_ARM32_MODE_ABT && mode != DDVM_ARM32_MODE_UND &&
        mode != DDVM_ARM32_MODE_SYS)
        return false;
    memcpy(cpu->r, context->r, sizeof(cpu->r));
    cpu->cpsr = context->cpsr;
    memcpy(cpu->spsr, context->spsr, sizeof(cpu->spsr));
    memcpy(cpu->banked, context->banked, sizeof(cpu->banked));
    cpu->mmu_fault.kind = context->mmu_fault_kind;
    cpu->mmu_fault.access = context->mmu_fault_access;
    cpu->mmu_fault.virtual_address = context->mmu_fault_virtual_address;
    cpu->mmu_fault.fsr = context->mmu_fault_fsr;
    cpu->mmu_dfsr = context->mmu_dfsr;
    cpu->mmu_ifsr = context->mmu_ifsr;
    cpu->mmu_dfar = context->mmu_dfar;
    cpu->mmu_ifar = context->mmu_ifar;
    cpu->mmu_sctlr = context->mmu_sctlr;
    cpu->mmu_ttbr0 = context->mmu_ttbr0;
    cpu->mmu_ttbr1 = context->mmu_ttbr1;
    cpu->mmu_ttbcr = context->mmu_ttbcr;
    cpu->mmu_dacr = context->mmu_dacr;
    cpu->mmu_enabled = context->mmu_enabled;
    cpu->halted = context->halted;
    cpu->irq_pending = context->irq_pending;
    cpu->instructions = context->instructions;
    return true;
}

#endif
