#include "arm32.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static void put32(uint8_t *m, unsigned a, uint32_t v) {
    m[a] = (uint8_t)v;
    m[a + 1] = (uint8_t)(v >> 8);
    m[a + 2] = (uint8_t)(v >> 16);
    m[a + 3] = (uint8_t)(v >> 24);
}

int main(void) {
    uint8_t memory[4096];
    memset(memory, 0, sizeof(memory));

    /* MOV r0,#7; ADD r1,r0,#5; SUBS r2,r1,#2; STR/LDR; CMP; SWI. */
    const uint32_t program[] = {
        0xe3a00007u, 0xe2801005u, 0xe2512002u,
        0xe5832000u, 0xe5934000u, 0xe354000au,
        0x1a000000u, 0xef000000u
    };
    for (unsigned i = 0; i < sizeof(program) / sizeof(program[0]); ++i)
        put32(memory, i * 4u, program[i]);

    ddvm_arm32 cpu;
    assert(ddvm_arm32_init(&cpu, memory, sizeof(memory)));
    ddvm_arm32_reset(&cpu, 0);
    cpu.r[3] = 1024;

    while (!cpu.halted) assert(ddvm_arm32_step(&cpu));

    assert(cpu.r[0] == 7);
    assert(cpu.r[1] == 12);
    assert(cpu.r[2] == 10);
    assert(cpu.r[4] == 10);
    assert(cpu.r[15] == 32);
    assert(cpu.instructions == 8);
    assert((cpu.cpsr & DDVM_ARM32_Z) != 0);
    assert(memory[1024] == 10 && memory[1025] == 0);
    puts("DDVM ARM32 core tests: PASS");
    return 0;
}
