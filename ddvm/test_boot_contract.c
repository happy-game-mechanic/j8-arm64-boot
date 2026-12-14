#include "boot_contract.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    ddvm_arm32 cpu;
    ddvm_arm32_context saved;
    memset(&cpu, 0, sizeof(cpu));
    cpu.bus.region_count = 3u;
    ddvm_arm32_reset(&cpu, 0x1000u);

    const ddvm_arm32_handoff handoff = {
        .entry_point = 0x2000u,
        .stack_pointer = 0x8000u,
        .r0 = DDVM_EXEC_ABI_VERSION,
        .r1 = 0x3000u,
        .r2 = 0x4000u,
        .cpsr = DDVM_EXEC_INITIAL_CPSR
    };
    assert(ddvm_arm32_handoff_valid(&handoff));
    assert(ddvm_arm32_apply_handoff(&cpu, &handoff));
    assert(cpu.r[0] == DDVM_EXEC_ABI_VERSION);
    assert(cpu.r[1] == 0x3000u && cpu.r[2] == 0x4000u);
    assert(cpu.r[13] == 0x8000u && cpu.r[15] == 0x2000u);
    assert(cpu.cpsr == DDVM_EXEC_INITIAL_CPSR);
    assert(!cpu.halted && !cpu.irq_pending && cpu.instructions == 0u);

    cpu.r[4] = 0x44444444u;
    cpu.spsr[2] = 0x60000013u;
    cpu.banked[3][5] = 0x55555555u;
    cpu.mmu_sctlr = 0x1005u;
    cpu.mmu_ttbr0 = 0x12345000u;
    cpu.mmu_enabled = true;
    cpu.instructions = UINT64_C(987654);
    cpu.irq_pending = true;
    assert(ddvm_arm32_context_save(&cpu, &saved));

    cpu.r[4] = 0u;
    cpu.spsr[2] = 0u;
    cpu.banked[3][5] = 0u;
    cpu.mmu_sctlr = 0u;
    cpu.mmu_ttbr0 = 0u;
    cpu.mmu_enabled = false;
    cpu.instructions = 0u;
    cpu.irq_pending = false;
    assert(ddvm_arm32_context_restore(&cpu, &saved));
    assert(cpu.r[4] == 0x44444444u);
    assert(cpu.spsr[2] == 0x60000013u);
    assert(cpu.banked[3][5] == 0x55555555u);
    assert(cpu.mmu_sctlr == 0x1005u && cpu.mmu_ttbr0 == 0x12345000u);
    assert(cpu.mmu_enabled && cpu.irq_pending);
    assert(cpu.instructions == UINT64_C(987654));
    assert(cpu.bus.region_count == 3u); /* Bus and devices are not copied. */

    ddvm_arm32_handoff invalid = handoff;
    invalid.entry_point |= 2u;
    assert(!ddvm_arm32_handoff_valid(&invalid));
    invalid = handoff;
    invalid.stack_pointer |= 4u;
    assert(!ddvm_arm32_handoff_valid(&invalid));
    invalid = handoff;
    invalid.cpsr = DDVM_ARM32_MODE_SVC;
    assert(!ddvm_arm32_handoff_valid(&invalid));
    invalid = handoff;
    invalid.cpsr |= UINT32_C(1) << 5;
    assert(!ddvm_arm32_handoff_valid(&invalid));

    saved.r[15] |= 2u;
    assert(!ddvm_arm32_context_restore(&cpu, &saved));
    puts("DDVM ARM32 shared execution contract and CPU context save/restore: PASS");
    return 0;
}
