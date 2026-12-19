#include "arm32.h"
#include "mmu.h"
#include "devices.h"
#include "machine.h"
#include "network.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void put32(uint8_t *m, unsigned a, uint32_t v) {
    m[a] = (uint8_t)v;
    m[a + 1] = (uint8_t)(v >> 8);
    m[a + 2] = (uint8_t)(v >> 16);
    m[a + 3] = (uint8_t)(v >> 24);
}

static uint32_t get32(const uint8_t *m, unsigned a) {
    return (uint32_t)m[a] | ((uint32_t)m[a + 1] << 8) |
           ((uint32_t)m[a + 2] << 16) | ((uint32_t)m[a + 3] << 24);
}

static void test_long_multiply_instructions(void) {
    uint8_t memory[128] = {0};
    ddvm_arm32 cpu;
    assert(ddvm_arm32_init(&cpu, memory, sizeof(memory)));

    /* UMULL r2,r3,r4,r0: 0xcccccccd * 1234. */
    ddvm_arm32_reset(&cpu, 0u);
    put32(memory, 0u, 0xe0832490u);
    cpu.r[4] = 0xcccccccdu;
    cpu.r[0] = 1234u;
    assert(ddvm_arm32_step(&cpu));
    {
        const uint64_t expected = UINT64_C(0xcccccccd) * 1234u;
        assert(cpu.r[2] == (uint32_t)expected);
        assert(cpu.r[3] == (uint32_t)(expected >> 32));
    }

    /* UMLAL r2,r3,r4,r0 accumulates into the destination pair. */
    ddvm_arm32_reset(&cpu, 0u);
    put32(memory, 0u, 0xe0a32490u);
    cpu.r[4] = 7u; cpu.r[0] = 9u;
    cpu.r[2] = 5u; cpu.r[3] = 1u;
    assert(ddvm_arm32_step(&cpu));
    assert((((uint64_t)cpu.r[3] << 32) | cpu.r[2]) ==
           (UINT64_C(1) << 32) + 68u);

    /* SMULL r2,r3,r4,r0 handles signed operands. */
    ddvm_arm32_reset(&cpu, 0u);
    put32(memory, 0u, 0xe0c32490u);
    cpu.r[4] = (uint32_t)-7;
    cpu.r[0] = 9u;
    assert(ddvm_arm32_step(&cpu));
    assert((((uint64_t)cpu.r[3] << 32) | cpu.r[2]) ==
           (uint64_t)(int64_t)-63);

    /* SMLAL updates N/Z from the complete 64-bit result. */
    ddvm_arm32_reset(&cpu, 0u);
    put32(memory, 0u, 0xe0f32490u);
    cpu.r[4] = 0u; cpu.r[0] = 0u;
    cpu.r[2] = 0u; cpu.r[3] = 0u;
    cpu.cpsr |= DDVM_ARM32_C | DDVM_ARM32_V;
    assert(ddvm_arm32_step(&cpu));
    assert((cpu.cpsr & DDVM_ARM32_Z) != 0u);
    assert((cpu.cpsr & (DDVM_ARM32_N | DDVM_ARM32_C | DDVM_ARM32_V)) ==
           (DDVM_ARM32_C | DDVM_ARM32_V));
}

static void test_block_addressing(void) {
    static const struct {
        unsigned pre;
        unsigned up;
        uint32_t start;
        uint32_t final_base;
    } modes[] = {
        {0, 1, 1024, 1032}, /* IA */
        {1, 1, 1028, 1032}, /* IB */
        {0, 0, 1020, 1016}, /* DA */
        {1, 0, 1016, 1016}  /* DB */
    };

    for (unsigned i = 0; i < sizeof(modes) / sizeof(modes[0]); ++i) {
        uint8_t memory[2048] = {0};
        ddvm_arm32 cpu;
        assert(ddvm_arm32_init(&cpu, memory, sizeof(memory)));
        ddvm_arm32_reset(&cpu, 0);
        cpu.r[4] = 1024;
        cpu.r[0] = 0x11223344u;
        cpu.r[1] = 0xaabbccddu;

        const uint32_t stm = 0xe8000000u |
            (modes[i].pre << 24) | (modes[i].up << 23) |
            (1u << 21) | (4u << 16) | 3u;
        put32(memory, 0, stm);
        assert(ddvm_arm32_step(&cpu));
        assert(get32(memory, modes[i].start) == 0x11223344u);
        assert(get32(memory, modes[i].start + 4u) == 0xaabbccddu);
        assert(cpu.r[4] == modes[i].final_base);

        cpu.r[4] = 1024;
        cpu.r[0] = 0;
        cpu.r[1] = 0;
        put32(memory, 4, stm | (1u << 20)); /* LDM */
        cpu.r[15] = 4;
        assert(ddvm_arm32_step(&cpu));
        assert(cpu.r[0] == 0x11223344u);
        assert(cpu.r[1] == 0xaabbccddu);
        assert(cpu.r[4] == modes[i].final_base);
    }
}

static void test_rejects_wrapped_block_range(void) {
    uint8_t memory[64] = {0};
    ddvm_arm32 cpu;
    assert(ddvm_arm32_init(&cpu, memory, sizeof(memory)));
    ddvm_arm32_reset(&cpu, 0);
    cpu.r[4] = 0;
    put32(memory, 0, 0xe9240003u); /* STMDB r4!,{r0,r1}: underflow */
    assert(!ddvm_arm32_step(&cpu));
}


static void test_mode_banking_and_mrs_msr(void) {
    uint8_t memory[64] = {0};
    ddvm_arm32 cpu;
    assert(ddvm_arm32_init(&cpu, memory, sizeof(memory)));
    ddvm_arm32_reset(&cpu, 0);
    cpu.cpsr = DDVM_ARM32_MODE_SVC;
    cpu.r[13] = 0x1300u;
    cpu.r[14] = 0x13e0u;
    cpu.r[8] = 0x8888u;
    put32(memory, 0, 0xe321f011u); /* MSR CPSR_c,#FIQ */
    put32(memory, 4, 0xe321f013u); /* MSR CPSR_c,#SVC */
    put32(memory, 8, 0xe10f0000u); /* MRS r0,CPSR */
    assert(ddvm_arm32_step(&cpu));
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_FIQ);
    assert(cpu.r[8] == 0u);
    cpu.r[8] = 0xaaaa;
    cpu.r[13] = 0xf1300u;
    cpu.r[14] = 0xf13e0u;
    cpu.r[15] = 4;
    assert(ddvm_arm32_step(&cpu));
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_SVC);
    assert(cpu.r[13] == 0x1300u && cpu.r[14] == 0x13e0u);
    assert(cpu.r[8] == 0x8888u);
    cpu.r[15] = 8;
    assert(ddvm_arm32_step(&cpu));
    assert((cpu.r[0] & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_SVC);
}


static void test_exception_vectors_and_irq_masking(void) {
    uint8_t memory[256] = {0};
    ddvm_arm32 cpu;
    assert(ddvm_arm32_init(&cpu, memory, sizeof(memory)));
    ddvm_arm32_reset(&cpu, 0x40u);

    /* Unimplemented coprocessor encoding takes Undefined vector. */
    put32(memory, 0x40u, 0xee000010u);
    cpu.cpsr = DDVM_ARM32_MODE_USR | DDVM_ARM32_C;
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[15] == 0x04u);
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_UND);
    assert(cpu.r[14] == 0x44u);
    assert(cpu.spsr[5] == (DDVM_ARM32_MODE_USR | DDVM_ARM32_C));
    assert((cpu.cpsr & 0x80u) != 0);
    assert((cpu.cpsr & 0x40u) == 0);

    ddvm_arm32_reset(&cpu, 0x80u);
    cpu.cpsr = DDVM_ARM32_MODE_SYS | 0x80u | DDVM_ARM32_V;
    assert(!ddvm_arm32_raise_irq(&cpu));
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_SYS);
    cpu.cpsr &= ~0x80u;
    cpu.r[15] = 0x84u;
    assert(ddvm_arm32_raise_irq(&cpu));
    assert(cpu.r[15] == 0x18u);
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_IRQ);
    assert(cpu.r[14] == 0x88u);
    assert(cpu.spsr[2] == (DDVM_ARM32_MODE_SYS | DDVM_ARM32_V));
    assert((cpu.cpsr & 0x80u) != 0 && (cpu.cpsr & 0x40u) == 0);

    ddvm_arm32_reset(&cpu, 0);
    cpu.cpsr = DDVM_ARM32_MODE_USR | DDVM_ARM32_Z;
    assert(ddvm_arm32_raise_prefetch_abort(&cpu, 0x100u));
    assert(cpu.r[15] == 0x0cu && cpu.r[14] == 0x104u);
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_ABT);
    assert(cpu.spsr[4] == (DDVM_ARM32_MODE_USR | DDVM_ARM32_Z));

    ddvm_arm32_reset(&cpu, 0);
    cpu.cpsr = DDVM_ARM32_MODE_SYS | DDVM_ARM32_N;
    assert(ddvm_arm32_raise_data_abort(&cpu, 0x200u));
    assert(cpu.r[15] == 0x10u && cpu.r[14] == 0x208u);
    assert(cpu.spsr[4] == (DDVM_ARM32_MODE_SYS | DDVM_ARM32_N));
}


typedef struct { uint32_t value; unsigned reads; unsigned writes; } test_mmio;
static bool test_mmio_read(void *context, uint32_t offset, unsigned width,
                           uint32_t *value) {
    test_mmio *device = (test_mmio *)context;
    (void)offset;
    (void)width;
    device->reads++;
    *value = device->value;
    return true;
}
static bool test_mmio_write(void *context, uint32_t offset, unsigned width,
                            uint32_t value) {
    test_mmio *device = (test_mmio *)context;
    (void)offset;
    (void)width;
    device->writes++;
    device->value = value;
    return true;
}

static void test_memory_bus_regions_and_faults(void) {
    uint8_t ram[256] = {0};
    test_mmio device = {0};
    ddvm_memory_bus bus;
    uint32_t value = 0;
    assert(ddvm_bus_init(&bus));
    assert(ddvm_bus_map_ram(&bus, 0x1000u, ram, sizeof(ram),
                            DDVM_MEM_READ | DDVM_MEM_WRITE));
    assert(ddvm_bus_map_mmio(&bus, 0x2000u, 0x100u,
                             DDVM_MEM_READ | DDVM_MEM_WRITE,
                             &device, test_mmio_read, test_mmio_write));
    assert(!ddvm_bus_map_ram(&bus, 0x1080u, ram, 16u, DDVM_MEM_READ));
    assert(ddvm_bus_write(&bus, 0x1004u, 4u, 0x12345678u));
    assert(ddvm_bus_read(&bus, 0x1004u, 4u, DDVM_ACCESS_READ, &value));
    assert(value == 0x12345678u);
    assert(!ddvm_bus_read(&bus, 0x1004u, 4u, DDVM_ACCESS_FETCH, &value));
    assert(bus.fault.kind == DDVM_FAULT_PERMISSION);
    assert(ddvm_bus_write(&bus, 0x2000u, 4u, 0xaabbccddu));
    assert(ddvm_bus_read(&bus, 0x2000u, 4u, DDVM_ACCESS_READ, &value));
    assert(value == 0xaabbccddu && device.reads == 1u && device.writes == 1u);
    assert(!ddvm_bus_read(&bus, 0x3000u, 4u, DDVM_ACCESS_READ, &value));
    assert(bus.fault.kind == DDVM_FAULT_UNMAPPED);
    assert(!ddvm_bus_write(&bus, 0x1001u, 4u, 0u));
    assert(bus.fault.kind == DDVM_FAULT_ALIGNMENT);
    assert(ddvm_bus_write(&bus, 0x2000u, 4u, 1u));
}

static void test_cpu_bus_faults_enter_abort(void) {
    uint8_t ram[64] = {0};
    ddvm_arm32 cpu;
    assert(ddvm_arm32_init(&cpu, ram, sizeof(ram)));
    ddvm_arm32_reset(&cpu, 0u);
    put32(ram, 0u, 0xe5901000u); /* LDR r1,[r0] */
    cpu.r[0] = 0x1000u;
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[15] == 0x10u);
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_ABT);
    assert(cpu.r[14] == 8u);
    assert(cpu.bus.fault.kind == DDVM_FAULT_UNMAPPED);
    assert(cpu.bus.fault.access == DDVM_ACCESS_READ);

    ddvm_arm32_reset(&cpu, 0x1000u);
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[15] == 0x0cu);
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_ABT);
    assert(cpu.bus.fault.access == DDVM_ACCESS_FETCH);
}


static void test_unaligned_ram_bus_access(void) {
    uint8_t memory[16] = {0};
    ddvm_memory_bus bus;
    uint32_t value = 0;
    assert(ddvm_bus_init(&bus));
    assert(ddvm_bus_map_ram(&bus, 0x1000u, memory, sizeof(memory),
                            DDVM_MEM_READ | DDVM_MEM_WRITE));
    assert(ddvm_bus_write_unaligned_ram(&bus, 0x1001u, 4u, 0x78563412u));
    assert(memory[1] == 0x12u && memory[2] == 0x34u &&
           memory[3] == 0x56u && memory[4] == 0x78u);
    assert(ddvm_bus_read_unaligned_ram(&bus, 0x1001u, 4u, &value));
    assert(value == 0x78563412u);
    assert(!ddvm_bus_read_unaligned_ram(&bus, 0x100fu, 4u, &value));
}

static void test_exclusive_byte_half_double_accesses(void) {
    uint8_t memory[128] = {0};
    ddvm_arm32 cpu;
    assert(ddvm_arm32_init(&cpu, memory, sizeof(memory)));

    /* LDREXB r1,[r0]; STREXB r2,r3,[r0]. */
    put32(memory, 0u, 0xe1d01f9fu);
    put32(memory, 4u, 0xe1c02f93u);
    ddvm_arm32_reset(&cpu, 0u);
    cpu.r[0] = 64u; cpu.r[3] = 0x123456abu;
    memory[64] = 0x5au;
    assert(ddvm_arm32_step(&cpu) && cpu.r[1] == 0x5au);
    assert(ddvm_arm32_step(&cpu) && cpu.r[2] == 0u);
    assert(memory[64] == 0xabu);

    /* LDREXH r1,[r0]; STREXH r2,r3,[r0]. */
    put32(memory, 0u, 0xe1f01f9fu);
    put32(memory, 4u, 0xe1e02f93u);
    ddvm_arm32_reset(&cpu, 0u);
    cpu.r[0] = 64u; cpu.r[3] = 0x12345678u;
    memory[64] = 0x34u; memory[65] = 0x12u;
    assert(ddvm_arm32_step(&cpu) && cpu.r[1] == 0x1234u);
    assert(ddvm_arm32_step(&cpu) && cpu.r[2] == 0u);
    assert(memory[64] == 0x78u && memory[65] == 0x56u);

    /* LDREXD r4,r5,[r0]; STREXD r2,r4,r5,[r0]. */
    put32(memory, 0u, 0xe1b04f9fu);
    put32(memory, 4u, 0xe1a02f94u);
    ddvm_arm32_reset(&cpu, 0u);
    cpu.r[0] = 64u;
    cpu.r[4] = 0u; cpu.r[5] = 0u;
    memory[64] = 0x88u; memory[65] = 0x77u;
    memory[66] = 0x66u; memory[67] = 0x55u;
    memory[68] = 0x44u; memory[69] = 0x33u;
    memory[70] = 0x22u; memory[71] = 0x11u;
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[4] == 0x55667788u && cpu.r[5] == 0x11223344u);
    cpu.r[4] = 0xaabbccddu; cpu.r[5] = 0x01234567u;
    assert(ddvm_arm32_step(&cpu) && cpu.r[2] == 0u);
    assert(memory[64] == 0xddu && memory[67] == 0xaau);
    assert(memory[68] == 0x67u && memory[71] == 0x01u);

    /* A byte write inside a doubleword reservation invalidates it. */
    put32(memory, 0u, 0xe1b04f9fu);
    put32(memory, 4u, 0xe1a02f94u);
    ddvm_arm32_reset(&cpu, 0u);
    cpu.r[0] = 64u; cpu.r[4] = 1u; cpu.r[5] = 2u;
    assert(ddvm_arm32_step(&cpu));
    assert(ddvm_bus_write(&cpu.bus, 71u, 1u, 0xffu));
    assert(ddvm_arm32_step(&cpu) && cpu.r[2] == 1u);
}

static void test_exclusive_word_accesses(void) {
    uint8_t memory[128] = {0};
    ddvm_arm32 cpu;
    assert(ddvm_arm32_init(&cpu, memory, sizeof(memory)));

    /* LDREX r1,[r0]; STREX r2,r3,[r0]. */
    put32(memory, 0u, 0xe1901f9fu);
    put32(memory, 4u, 0xe1802f93u);
    ddvm_arm32_reset(&cpu, 0u);
    cpu.r[0] = 64u;
    cpu.r[3] = 0x12345678u;
    memory[64] = 0xabu; memory[65] = 0x89u;
    memory[66] = 0x67u; memory[67] = 0x45u;
    assert(ddvm_arm32_step(&cpu) && cpu.r[1] == 0x456789abu);
    assert(cpu.bus.exclusive_valid && cpu.bus.exclusive_address == 64u);
    assert(ddvm_arm32_step(&cpu) && cpu.r[2] == 0u);
    assert(!cpu.bus.exclusive_valid);
    assert(memory[64] == 0x78u && memory[65] == 0x56u &&
           memory[66] == 0x34u && memory[67] == 0x12u);

    /* A store without a fresh reservation fails without modifying RAM. */
    cpu.r[15] = 4u; cpu.r[3] = 0xfeedfaceu;
    assert(ddvm_arm32_step(&cpu) && cpu.r[2] == 1u);
    assert(memory[64] == 0x78u && memory[67] == 0x12u);

    /* Any overlapping ordinary bus write invalidates the reservation. */
    cpu.r[15] = 0u;
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.bus.exclusive_valid);
    assert(ddvm_bus_write(&cpu.bus, 66u, 1u, 0u));
    cpu.r[15] = 4u;
    assert(ddvm_arm32_step(&cpu) && cpu.r[2] == 1u);

    /* Exclusive accesses reject unaligned addresses and MMIO. */
    cpu.r[15] = 0u; cpu.r[0] = 65u;
    assert(ddvm_arm32_step(&cpu));
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_ABT);
    assert(cpu.mmu_dfar == 65u);
}

static void test_sctlr_alignment_faults(void) {
    uint8_t ram[128] = {0};
    ddvm_arm32 cpu;
    assert(ddvm_arm32_init(&cpu, ram, sizeof(ram)));

    put32(ram, 0u, 0xe5901000u); /* LDR r1,[r0] */
    ddvm_arm32_reset(&cpu, 0u);
    cpu.r[0] = 0x1001u;
    cpu.mmu_sctlr = DDVM_ARM32_SCTLR_A;
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[15] == 0x10u);
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_ABT);
    assert(cpu.r[14] == 8u);
    assert(cpu.mmu_fault.kind == DDVM_MMU_FAULT_ALIGNMENT);
    assert(cpu.mmu_fault.virtual_address == 0x1001u);
    assert(cpu.mmu_fault.fsr == 0x1u);
    assert(cpu.bus.fault.kind == DDVM_FAULT_ALIGNMENT);
    assert(cpu.bus.fault.address == 0x1001u);

    /* SCTLR.A=0 retains the existing bus-alignment abort path. */
    ddvm_arm32_reset(&cpu, 0u);
    cpu.r[0] = 0x1001u;
    cpu.mmu_sctlr = 0u;
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[15] == 0x10u);
    assert(cpu.bus.fault.kind == DDVM_FAULT_ALIGNMENT);
    assert(cpu.mmu_fault.kind == DDVM_MMU_FAULT_NONE);

    /* A block transfer faults before changing any destination register. */
    put32(ram, 0u, 0xe8920003u); /* LDMIA r2,{r0,r1} */
    ddvm_arm32_reset(&cpu, 0u);
    cpu.r[2] = 0x1001u;
    cpu.mmu_sctlr = DDVM_ARM32_SCTLR_A;
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[15] == 0x10u);
    assert(cpu.mmu_fault.kind == DDVM_MMU_FAULT_ALIGNMENT);
    assert(cpu.mmu_fault.virtual_address == 0x1001u);
    assert(cpu.mmu_fault.fsr == 0x1u);

    /* Store alignment faults set DFSR.WnR (bit 11). */
    put32(ram, 0u, 0xe5801000u); /* STR r1,[r0] */
    ddvm_arm32_reset(&cpu, 0u);
    cpu.r[0] = 0x1001u;
    cpu.mmu_sctlr = DDVM_ARM32_SCTLR_A;
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.mmu_fault.kind == DDVM_MMU_FAULT_ALIGNMENT);
    assert(cpu.mmu_fault.fsr == (0x1u | (1u << 11)));
}
static void test_sctlr_m_enables_mmu_for_block_transfers(void) {
    static uint8_t mem[0x500000];
    ddvm_arm32 cpu;
    const uint32_t table=0x4000u, va_code=0x00100000u, pa_code=0x00200000u;
    const uint32_t va_data=0x00700000u, pa_data=0x00400000u;
    memset(mem,0,sizeof(mem));
    assert(ddvm_arm32_init(&cpu,mem,sizeof(mem)));
    put32(mem,table+((va_code>>20)*4u),(pa_code&0xfff00000u)|2u|(3u<<10));
    put32(mem,table+((va_data>>20)*4u),(pa_data&0xfff00000u)|2u|(3u<<10));
    put32(mem,pa_code,0xe8920003u); /* LDMIA r2,{r0,r1} */
    put32(mem,pa_data,0x11223344u);
    put32(mem,pa_data+4u,0x55667788u);
    cpu.mmu_sctlr=DDVM_ARM32_SCTLR_M;
    cpu.mmu_ttbr0=table;
    cpu.mmu_dacr=1u;
    ddvm_arm32_reset(&cpu,va_code);
    cpu.r[2]=va_data;
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[0]==0x11223344u && cpu.r[1]==0x55667788u);
    assert(cpu.r[15]==va_code+4u);
    assert((cpu.cpsr&DDVM_ARM32_MODE_MASK)==DDVM_ARM32_MODE_USR);
}
static void test_mmu_ttbr_selection_and_n_alignment(void) {
    static uint8_t mem[0x20000];
    ddvm_memory_bus bus; ddvm_mmu m={0}; ddvm_mmu_fault fault; uint32_t pa=0;
    const uint32_t va0=0x3ff12345u, va1=0x40012345u;
    const uint32_t ttbr0=0x5000u, ttbr1=0x8000u;
    const uint32_t l10=ttbr0+0x3ffu*4u, l11=ttbr1+0x400u*4u;
    memset(mem,0,sizeof(mem)); assert(ddvm_bus_init(&bus));
    assert(ddvm_bus_map_ram(&bus,0,mem,sizeof(mem),DDVM_MEM_READ|DDVM_MEM_WRITE));
    m.enabled=true; m.ttbcr=2u; m.ttbr0=ttbr0|0xfffu; m.ttbr1=ttbr1|0x3fffu; m.dacr=1u;
    put32(mem,l10,0x00a00000u|2u|(3u<<10));
    put32(mem,l11,0x00b00000u|2u|(3u<<10));
    assert(ddvm_mmu_translate(&m,&bus,va0,DDVM_MMU_READ,true,&pa,&fault));
    assert(pa==(0x00a00000u|(va0&0xfffffu)));
    assert(ddvm_mmu_translate(&m,&bus,va1,DDVM_MMU_READ,true,&pa,&fault));
    assert(pa==(0x00b00000u|(va1&0xfffffu)));
    /* N=1: 8KB TTBR0 table, with VA[30:20] as its index. */
    m.ttbcr=1u; m.ttbr0=0x6000u|0x1fffu;
    put32(mem,0x6000u+0x7ffu*4u,0x00c00000u|2u|(3u<<10));
    assert(ddvm_mmu_translate(&m,&bus,0x7ff00000u,DDVM_MMU_READ,true,&pa,&fault));
    assert(pa==0x00c00000u);
    /* N=0: TTBR1 is disabled and TTBR0 returns to 16KB alignment. */
    m.ttbcr=0u; m.ttbr0=0x4000u; m.ttbr1=0x8000u;
    put32(mem,0x4000u+0x400u*4u,0x00d00000u|2u|(3u<<10));
    assert(ddvm_mmu_translate(&m,&bus,va1,DDVM_MMU_READ,true,&pa,&fault));
    assert(pa==(0x00d00000u|(va1&0xfffffu)));
}
static void test_mmu_ap_permission_matrix(void) {
    static uint8_t mem[0x20000];
    static const struct { unsigned ap; bool pr, pw, ur, uw; } cases[] = {
        {0u, false, false, false, false},
        {1u, true,  true,  false, false},
        {2u, true,  true,  true,  false},
        {3u, true,  true,  true,  true },
        {4u, false, false, false, false},
        {5u, true,  false, false, false},
        {6u, true,  false, true,  false},
        {7u, true,  false, true,  false}
    };
    const uint32_t va = 0x00123456u, ttbr0 = 0x4000u, l2base = 0x9000u;
    const uint32_t l1a = ttbr0 + ((va >> 20) * 4u);
    const uint32_t l2a = l2base + (((va >> 12) & 0xffu) * 4u);
    ddvm_memory_bus bus;
    ddvm_mmu m = {0};
    ddvm_mmu_fault fault;
    uint32_t pa = 0;
    memset(mem, 0, sizeof(mem));
    assert(ddvm_bus_init(&bus));
    assert(ddvm_bus_map_ram(&bus, 0u, mem, sizeof(mem),
                            DDVM_MEM_READ | DDVM_MEM_WRITE));
    m.enabled = true; m.ttbr0 = ttbr0; m.dacr = 1u;

    for (unsigned kind = 0; kind < 2u; ++kind) {
        if (kind == 1u)
            put32(mem, l1a, (l2base & 0xfffffc00u) | 1u);
        for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
            const unsigned ap = cases[i].ap;
            const uint32_t ap_bits = kind == 0u
                ? ((ap & 3u) << 10) | ((ap & 4u) << 13)
                : ((ap & 3u) << 4) | ((ap & 4u) << 7);
            const uint32_t desc = kind == 0u
                ? (0x00a00000u | 2u | ap_bits)
                : (0x0000a000u | 2u | ap_bits);
            put32(mem, kind == 0u ? l1a : l2a, desc);
            assert(ddvm_mmu_translate(&m, &bus, va, DDVM_MMU_READ,
                                      true, &pa, &fault) == cases[i].pr);
            assert(ddvm_mmu_translate(&m, &bus, va, DDVM_MMU_WRITE,
                                      true, &pa, &fault) == cases[i].pw);
            assert(ddvm_mmu_translate(&m, &bus, va, DDVM_MMU_READ,
                                      false, &pa, &fault) == cases[i].ur);
            assert(ddvm_mmu_translate(&m, &bus, va, DDVM_MMU_WRITE,
                                      false, &pa, &fault) == cases[i].uw);
            if (!cases[i].pw || !cases[i].uw)
                assert(fault.kind == DDVM_MMU_FAULT_PERMISSION);
        }
    }
}

static void test_mmu_ttbcr_all_n_boundaries(void) {
    static uint8_t mem[0x20000];
    ddvm_memory_bus bus;
    ddvm_mmu m = {0};
    ddvm_mmu_fault fault;
    uint32_t pa = 0;
    memset(mem, 0, sizeof(mem));
    assert(ddvm_bus_init(&bus));
    assert(ddvm_bus_map_ram(&bus, 0u, mem, sizeof(mem),
                            DDVM_MEM_READ | DDVM_MEM_WRITE));
    m.enabled = true; m.dacr = 1u; m.ttbr1 = 0x8000u | 0x3fffu;

    for (unsigned n = 0; n <= 7u; ++n) {
        const uint32_t boundary = n == 0u ? 0x80000000u
                                          : (UINT32_C(1) << (32u - n));
        const uint32_t low_va = boundary - 0x00100000u;
        const uint32_t high_va = boundary;
        const uint32_t ttbr0_base = 0x4000u;
        const uint32_t align_mask = (UINT32_C(1) << (14u - n)) - 1u;
        const uint32_t ttbr0_index = (low_va >> 20) & (0xfffu >> n);
        const uint32_t low_l1 = ttbr0_base + ttbr0_index * 4u;
        const uint32_t low_pa = 0x00a00000u + n * 0x00100000u;
        put32(mem, low_l1, (low_pa & 0xfff00000u) | 2u | (3u << 10));
        m.ttbcr = n;
        m.ttbr0 = ttbr0_base | align_mask;
        assert(ddvm_mmu_translate(&m, &bus, low_va, DDVM_MMU_READ,
                                  true, &pa, &fault));
        assert(pa == (low_pa | (low_va & 0xfffffu)));

        if (n == 0u) {
            const uint32_t index = (high_va >> 20) & 0xfffu;
            const uint32_t high_pa = 0x00b00000u;
            put32(mem, ttbr0_base + index * 4u,
                  (high_pa & 0xfff00000u) | 2u | (3u << 10));
            assert(ddvm_mmu_translate(&m, &bus, high_va, DDVM_MMU_READ,
                                      true, &pa, &fault));
            assert(pa == high_pa);
        } else {
            const uint32_t index = (high_va >> 20) & 0xfffu;
            const uint32_t high_pa = 0x00b00000u + n * 0x00100000u;
            put32(mem, 0x8000u + index * 4u,
                  (high_pa & 0xfff00000u) | 2u | (3u << 10));
            assert(ddvm_mmu_translate(&m, &bus, high_va, DDVM_MMU_READ,
                                      true, &pa, &fault));
            assert(pa == high_pa);
        }
    }
}

static void test_mmu_sections(void) {
 static uint8_t mem[0x20000]; ddvm_memory_bus bus; ddvm_mmu m={0}; ddvm_mmu_fault f; uint32_t pa=0;
 const uint32_t va=0x12345678u,table=0x4000u,domain=3u,l1=table+((va>>20)*4u);
 memset(mem,0,sizeof(mem)); assert(ddvm_bus_init(&bus));
 assert(ddvm_bus_map_ram(&bus,0,mem,sizeof(mem),DDVM_MEM_READ|DDVM_MEM_WRITE));
 m.enabled=true;m.ttbr0=table;m.dacr=1u<<(domain*2u);
 put32(mem,l1,0x80000000u|2u|(domain<<5)|(1u<<10));
 assert(ddvm_mmu_translate(&m,&bus,va,DDVM_MMU_READ,true,&pa,&f));
 assert(pa==(0x80000000u|(va&0xfffffu)));
 assert(ddvm_mmu_translate(&m,&bus,va,DDVM_MMU_WRITE,true,&pa,&f));
 assert(!ddvm_mmu_translate(&m,&bus,va,DDVM_MMU_READ,false,&pa,&f));
 assert(f.kind==DDVM_MMU_FAULT_PERMISSION&&f.fsr==0xdu);
 put32(mem,l1,0x81000000u|2u|(domain<<5)|(2u<<10));
 assert(ddvm_mmu_translate(&m,&bus,va,DDVM_MMU_READ,false,&pa,&f));
 assert(!ddvm_mmu_translate(&m,&bus,va,DDVM_MMU_WRITE,false,&pa,&f));
 put32(mem,l1,0x82000000u|2u|(1u<<4)|(domain<<5)|(3u<<10));
 m.dacr=3u<<(domain*2u);
 assert(!ddvm_mmu_translate(&m,&bus,va,DDVM_MMU_FETCH,true,&pa,&f));
 assert(f.kind==DDVM_MMU_FAULT_PERMISSION);
 m.dacr=0;
 assert(!ddvm_mmu_translate(&m,&bus,va,DDVM_MMU_READ,true,&pa,&f));
 assert(f.kind==DDVM_MMU_FAULT_DOMAIN&&f.fsr==0x9u);
 put32(mem,l1,0);m.dacr=1u<<(domain*2u);
 assert(!ddvm_mmu_translate(&m,&bus,va,DDVM_MMU_READ,true,&pa,&f));
 assert(f.kind==DDVM_MMU_FAULT_TRANSLATION&&f.fsr==0x5u);
 m.enabled=false;
 assert(ddvm_mmu_translate(&m,&bus,va,DDVM_MMU_WRITE,false,&pa,&f));
 assert(pa==va&&f.kind==DDVM_MMU_FAULT_NONE);
}

static void test_mmu_small_pages(void) {
    static uint8_t mem[0x20000];
    ddvm_memory_bus bus; ddvm_mmu m={0}; ddvm_mmu_fault fault; uint32_t pa=0;
    const uint32_t va=0x12345abcu, table=0x4000u, l2table=0x9000u, phys=0xa000u;
    const uint32_t l1=table+((va>>20)&0xfffu)*4u;
    const uint32_t l2=l2table+((va>>12)&0xffu)*4u;
    memset(mem,0,sizeof(mem)); assert(ddvm_bus_init(&bus));
    assert(ddvm_bus_map_ram(&bus,0,mem,sizeof(mem),DDVM_MEM_READ|DDVM_MEM_WRITE));
    m.enabled=true;m.ttbr0=table;m.dacr=1u;
    put32(mem,l1,(l2table&0xfffffc00u)|1u); /* coarse table, domain 0 */
    put32(mem,l2,(phys&0xfffff000u)|(3u<<4)|2u); /* small page, AP=011 */
    assert(ddvm_mmu_translate(&m,&bus,va,DDVM_MMU_READ,true,&pa,&fault));
    assert(pa==(phys|(va&0xfffu)));
    assert(ddvm_mmu_translate(&m,&bus,va,DDVM_MMU_WRITE,false,&pa,&fault));
    /* AP=010: user read-only, privileged read/write. */
    put32(mem,l2,(phys&0xfffff000u)|(2u<<4)|2u);
    assert(ddvm_mmu_translate(&m,&bus,va,DDVM_MMU_READ,false,&pa,&fault));
    assert(!ddvm_mmu_translate(&m,&bus,va,DDVM_MMU_WRITE,false,&pa,&fault));
    assert(fault.kind==DDVM_MMU_FAULT_PERMISSION&&fault.fsr==0xfu);
    assert(ddvm_mmu_translate(&m,&bus,va,DDVM_MMU_WRITE,true,&pa,&fault));
    /* XN small page descriptor. */
    put32(mem,l2,(phys&0xfffff000u)|(3u<<4)|3u);
    assert(!ddvm_mmu_translate(&m,&bus,va,DDVM_MMU_FETCH,true,&pa,&fault));
    assert(fault.kind==DDVM_MMU_FAULT_PERMISSION&&fault.fsr==0xfu);
    assert(ddvm_mmu_translate(&m,&bus,va,DDVM_MMU_READ,true,&pa,&fault));
    /* Domain denial is a page-domain fault. */
    m.dacr=0;
    assert(!ddvm_mmu_translate(&m,&bus,va,DDVM_MMU_READ,true,&pa,&fault));
    assert(fault.kind==DDVM_MMU_FAULT_DOMAIN&&fault.fsr==0xbu);
    /* Missing L2 descriptor is a page-translation fault. */
    m.dacr=1u;put32(mem,l2,0);
    assert(!ddvm_mmu_translate(&m,&bus,va,DDVM_MMU_READ,true,&pa,&fault));
    assert(fault.kind==DDVM_MMU_FAULT_TRANSLATION&&fault.fsr==0x7u);
    /* A coarse descriptor with an inaccessible L2 table reports external walk fault. */
    put32(mem,l1,0x30000u|1u);
    assert(!ddvm_mmu_translate(&m,&bus,va,DDVM_MMU_READ,true,&pa,&fault));
    assert(fault.kind==DDVM_MMU_FAULT_EXTERNAL&&fault.fsr==0xeu);
}

static void test_cpu_mmu_pipeline(void) {
    static uint8_t mem[0x500000];
    ddvm_arm32 cpu;
    const uint32_t table = 0x4000u;
    const uint32_t va_code = 0x00100000u;
    const uint32_t pa_code = 0x00200000u;
    const uint32_t va_data = 0x00300000u;
    const uint32_t pa_data = 0x00400000u;
    memset(mem, 0, sizeof(mem));
    assert(ddvm_arm32_init(&cpu, mem, sizeof(mem)));
    /* Map code and data sections, privileged RWX / user RW, using domain 0. */
    put32(mem, table + ((va_code >> 20) * 4u),
          (pa_code & 0xfff00000u) | 2u | (3u << 10));
    put32(mem, table + ((va_data >> 20) * 4u),
          (pa_data & 0xfff00000u) | 2u | (3u << 10));
    put32(mem, pa_code, 0xe5901000u); /* LDR r1,[r0] */
    put32(mem, pa_code + 4u, 0xe5802004u); /* STR r2,[r0,#4] */
    put32(mem, pa_data, 0x1234abcdu);
    cpu.mmu_enabled = true;
    cpu.mmu_ttbr0 = table;
    cpu.mmu_dacr = 1u; /* domain 0 client */
    ddvm_arm32_reset(&cpu, va_code);
    cpu.mmu_enabled = true;
    cpu.mmu_ttbr0 = table;
    cpu.mmu_dacr = 1u;
    cpu.r[0] = va_data;
    cpu.r[2] = 0xfeedbeefu;
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[1] == 0x1234abcdu);
    assert(cpu.r[15] == va_code + 4u);
    assert(ddvm_arm32_step(&cpu));
    assert(get32(mem, pa_data + 4u) == 0xfeedbeefu);
    assert(cpu.mmu_fault.kind == DDVM_MMU_FAULT_NONE);
    /* An unmapped virtual fetch must enter Prefetch Abort and retain FAR/FSR. */
    ddvm_arm32_reset(&cpu, 0x00500000u);
    cpu.mmu_enabled = true;
    cpu.mmu_ttbr0 = table;
    cpu.mmu_dacr = 1u;
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[15] == 0x0cu);
    assert(cpu.mmu_fault.virtual_address == 0x00500000u);
    assert(cpu.mmu_fault.fsr == 0x5u);
}

static void test_mmu_abort_routing(void) {
 static uint8_t mem[0x20000];ddvm_arm32 cpu;ddvm_mmu m={0};uint32_t pa=0;
 const uint32_t va=0x00400000u,table=0x4000u,l1=table+((va>>20)*4u);
 memset(mem,0,sizeof(mem));assert(ddvm_arm32_init(&cpu,mem,sizeof(mem)));
 ddvm_arm32_reset(&cpu,0x100u);m.enabled=true;m.ttbr0=table;m.dacr=1u;put32(mem,l1,0);
 assert(!ddvm_mmu_access_cpu(&cpu,&m,&cpu.bus,va,DDVM_MMU_FETCH,true,0x100u,&pa));
 assert(cpu.r[15]==0x0cu&&cpu.r[14]==va+4u&&cpu.mmu_fault.fsr==0x5u);
 ddvm_arm32_reset(&cpu,0x200u);
 assert(!ddvm_mmu_access_cpu(&cpu,&m,&cpu.bus,va,DDVM_MMU_READ,true,0x200u,&pa));
 assert(cpu.r[15]==0x10u&&cpu.r[14]==0x208u&&cpu.mmu_fault.fsr==0x5u);
}


static void test_cp15_system_control(void) {
    uint8_t mem[0x5000]={0}; ddvm_arm32 cpu;
    assert(ddvm_arm32_init(&cpu,mem,sizeof(mem)));
    ddvm_arm32_reset(&cpu,0u); cpu.cpsr=DDVM_ARM32_MODE_SVC;
    put32(mem,0u,0xee025f10u); /* MCR r5 -> TTBR0 */
    put32(mem,4u,0xee026f30u); /* MCR r6 -> TTBR1 */
    put32(mem,8u,0xee027f50u); /* MCR r7 -> TTBCR */
    put32(mem,12u,0xee038f10u); /* MCR r8 -> DACR */
    put32(mem,16u,0xee010f10u); /* MCR SCTLR; enables MMU */
    put32(mem,20u,0xee111f10u); /* MRC SCTLR -> r1 */
    put32(mem,24u,0xee152f10u); /* MRC DFSR -> r2 */
    put32(mem,0x4000u,2u|(3u<<10)); /* identity section keeps following fetches mapped */
    cpu.r[0]=DDVM_ARM32_SCTLR_M|DDVM_ARM32_SCTLR_A|0x100u;
    cpu.r[5]=0x4000u; cpu.r[6]=0x8000u; cpu.r[7]=1u; cpu.r[8]=0x55u; cpu.mmu_dfsr=0xdu;
    for(unsigned i=0;i<7u;i++)assert(ddvm_arm32_step(&cpu));
    assert(cpu.mmu_sctlr==(DDVM_ARM32_SCTLR_M|DDVM_ARM32_SCTLR_A));
    assert(!cpu.mmu_enabled && cpu.mmu_ttbr0==0x4000u && cpu.mmu_ttbr1==0x8000u);
    assert(cpu.mmu_ttbcr==1u && cpu.mmu_dacr==0x55u);
    assert(cpu.r[1]==(DDVM_ARM32_SCTLR_M|DDVM_ARM32_SCTLR_A));
    assert(cpu.r[2]==0xdu);
    ddvm_arm32_reset(&cpu,0u); put32(mem,0u,0xee111f10u);
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[15]==4u && (cpu.cpsr&DDVM_ARM32_MODE_MASK)==DDVM_ARM32_MODE_UND);
    ddvm_arm32_reset(&cpu,0u); cpu.cpsr=DDVM_ARM32_MODE_SVC;
    put32(mem,0u,0xee111f30u); /* unsupported c1,c1,1 */
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[15]==4u && (cpu.cpsr&DDVM_ARM32_MODE_MASK)==DDVM_ARM32_MODE_UND);
}



static uint32_t cp15_instruction(bool read, unsigned crn, unsigned rt,
                                 unsigned crm, unsigned opc2) {
    return UINT32_C(0xee000010) | (read ? (1u << 20) : 0u) |
           ((uint32_t)crn << 16) | ((uint32_t)rt << 12) |
           (15u << 8) | ((uint32_t)opc2 << 5) | (uint32_t)crm;
}

static void test_vb1_cp15_profile(void) {
    uint8_t mem[256] = {0};
    ddvm_arm32 cpu;
    assert(ddvm_arm32_init(&cpu, mem, sizeof(mem)));
    ddvm_arm32_reset_vb1(&cpu);

    /* VBAR write masks RES0 low bits; read returns the effective base. */
    const uint32_t program[] = {
        cp15_instruction(false, 12u, 0u, 0u, 0u),
        cp15_instruction(true, 12u, 1u, 0u, 0u),
        /* I-cache, branch predictor, unified TLB maintenance. */
        cp15_instruction(false, 7u, 0u, 5u, 0u),
        cp15_instruction(false, 7u, 0u, 5u, 6u),
        cp15_instruction(false, 8u, 0u, 7u, 0u),
        /* CP15 DSB, ISB and DMB aliases; memory is synchronous. */
        cp15_instruction(false, 7u, 0u, 10u, 4u),
        cp15_instruction(false, 7u, 0u, 5u, 4u),
        cp15_instruction(false, 7u, 0u, 10u, 5u)
    };
    for (unsigned i = 0; i < sizeof(program) / sizeof(program[0]); ++i)
        put32(mem, i * 4u, program[i]);
    cpu.r[0] = 0x223u;
    for (unsigned i = 0; i < sizeof(program) / sizeof(program[0]); ++i)
        assert(ddvm_arm32_step(&cpu));
    assert(cpu.exception_vector_base == 0x220u);
    assert(cpu.r[1] == 0x220u);
    assert(cpu.r[15] == sizeof(program));

    /* Exceptions use the CP15-programmed VBAR. */
    cpu.cpsr &= ~DDVM_ARM32_I;
    cpu.r[15] = 0x80u;
    assert(ddvm_arm32_raise_irq(&cpu));
    assert(cpu.r[15] == 0x238u);

    /* No cache/TLB state exists: accepted maintenance calls are safe NOPs.
       Unadvertised CPU identity registers remain unsupported and trap. */
    ddvm_arm32_reset_vb1(&cpu);
    put32(mem, 0u, cp15_instruction(true, 0u, 1u, 0u, 0u)); /* MIDR */
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[15] == 4u);
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_UND);
}

static void test_cp15_fault_register_integration(void) {
    uint8_t mem[128]={0}; ddvm_arm32 cpu;
    assert(ddvm_arm32_init(&cpu,mem,sizeof(mem)));

    /* Unmapped data read: Data Abort and external-abort DFSR/DFAR. */
    ddvm_arm32_reset(&cpu,0u);
    put32(mem,0u,0xe5901000u); /* LDR r1,[r0] */
    cpu.r[0]=0x1000u;
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[15]==0x10u);
    assert(cpu.mmu_dfsr==0x8u && cpu.mmu_dfar==0x1000u);
    assert(cpu.mmu_fault.kind==DDVM_MMU_FAULT_EXTERNAL);
    assert(cpu.mmu_fault.access==DDVM_MMU_READ);
    put32(mem,0x10u,0xee152f10u); /* MRC DFSR -> r2 */
    put32(mem,0x14u,0xee163f10u); /* MRC DFAR -> r3 */
    assert(ddvm_arm32_step(&cpu) && ddvm_arm32_step(&cpu));
    assert(cpu.r[2]==0x8u && cpu.r[3]==0x1000u);

    /* Unmapped data write sets DFSR.WnR. */
    ddvm_arm32_reset(&cpu,0u);
    put32(mem,0u,0xe5801000u); /* STR r1,[r0] */
    cpu.r[0]=0x1000u; cpu.r[1]=0x1234u;
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.mmu_dfsr==0x808u && cpu.mmu_dfar==0x1000u);

    /* An unmapped instruction fetch records IFSR/IFAR. */
    ddvm_arm32_reset(&cpu,0x1000u);
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[15]==0x0cu);
    assert(cpu.mmu_ifsr==0x8u && cpu.mmu_ifar==0x1000u);
    assert(cpu.mmu_fault.kind==DDVM_MMU_FAULT_EXTERNAL);

    /* SCTLR.A alignment abort updates the CP15 data-fault pair. */
    ddvm_arm32_reset(&cpu,0u);
    put32(mem,0u,0xe5901000u); /* LDR r1,[r0] */
    cpu.mmu_sctlr=DDVM_ARM32_SCTLR_A;
    cpu.r[0]=0x101u;
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[15]==0x10u);
    assert(cpu.mmu_dfsr==0x1u && cpu.mmu_dfar==0x101u);

}


static uint32_t cp15_mrrc_counter(unsigned opc1, unsigned rt, unsigned rt2) {
    return UINT32_C(0xec500f0e) | ((uint32_t)rt2 << 16) |
           ((uint32_t)rt << 12) | ((uint32_t)opc1 << 4);
}

static void test_generic_timer_counter_and_virtual_channel(void) {
    uint8_t mem[128] = {0};
    ddvm_arm32 cpu;
    assert(ddvm_arm32_init(&cpu, mem, sizeof(mem)));
    ddvm_arm32_reset_vb1(&cpu);
    cpu.generic_timer_counter = UINT64_C(0x123456789abcdef0);
    cpu.r[0] = UINT32_C(0x00000303);
    cpu.r[6] = 3u;
    cpu.r[7] = 1u;
    const uint32_t program[] = {
        cp15_instruction(false, 14u, 0u, 1u, 0u), /* CNTKCTL */
        cp15_mrrc_counter(0u, 2u, 3u),            /* CNTPCT */
        cp15_mrrc_counter(1u, 4u, 5u),            /* CNTVCT */
        cp15_instruction(false, 14u, 6u, 3u, 0u), /* CNTV_TVAL */
        cp15_instruction(false, 14u, 7u, 3u, 1u), /* CNTV_CTL */
        cp15_instruction(true, 14u, 8u, 3u, 0u),  /* CNTV_TVAL */
        cp15_instruction(true, 14u, 9u, 3u, 1u)   /* CNTV_CTL */
    };
    for (unsigned i=0u; i<sizeof(program)/sizeof(program[0]); ++i)
        put32(mem, i*4u, program[i]);
    for (unsigned i=0u; i<sizeof(program)/sizeof(program[0]); ++i)
        assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[2] == UINT32_C(0x9abcdef0));
    assert(cpu.r[3] == UINT32_C(0x12345678));
    assert(cpu.r[4] == cpu.r[2] && cpu.r[5] == cpu.r[3]);
    assert((int32_t)cpu.r[8] == 3);
    assert((cpu.r[9] & 3u) == 1u);
    assert(!ddvm_arm32_generic_timer_virtual_irq_asserted(&cpu));
    ddvm_arm32_generic_timer_tick(&cpu, 3u);
    assert(ddvm_arm32_generic_timer_virtual_irq_asserted(&cpu));
    assert(!ddvm_arm32_generic_timer_irq_asserted(&cpu));

    /* CNTPCT starts at zero and exposes both 32-bit halves. */
    ddvm_arm32_reset_vb1(&cpu);
    cpu.generic_timer_counter = 0u;
    put32(mem, 0u, cp15_mrrc_counter(0u, 2u, 3u));
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[2] == 0u && cpu.r[3] == 0u);

    /* The low word rolls over naturally into the high word. */
    ddvm_arm32_reset_vb1(&cpu);
    cpu.generic_timer_counter = UINT64_C(0x00000000fffffffe);
    ddvm_arm32_generic_timer_tick(&cpu, 3u);
    put32(mem, 0u, cp15_mrrc_counter(0u, 2u, 3u));
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.generic_timer_counter == UINT64_C(0x0000000100000001));
    assert(cpu.r[2] == 1u && cpu.r[3] == 1u);

    /* Unsupported MRRC selectors and operand combinations are Undefined. */
    ddvm_arm32_reset_vb1(&cpu);
    put32(mem, 0u, cp15_mrrc_counter(0u, 2u, 3u) | 1u); /* wrong CRm */
    assert(ddvm_arm32_step(&cpu));
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_UND);

    ddvm_arm32_reset_vb1(&cpu);
    put32(mem, 0u, cp15_mrrc_counter(2u, 2u, 3u)); /* unsupported opc1 */
    assert(ddvm_arm32_step(&cpu));
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_UND);

    ddvm_arm32_reset_vb1(&cpu);
    put32(mem, 0u, cp15_mrrc_counter(0u, 2u, 2u)); /* duplicate registers */
    assert(ddvm_arm32_step(&cpu));
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_UND);

    ddvm_arm32_reset_vb1(&cpu);
    put32(mem, 0u, cp15_mrrc_counter(0u, 2u, 3u) & ~(1u << 20)); /* MCRR */
    assert(ddvm_arm32_step(&cpu));
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_UND);

    cpu.generic_timer_kctl = UINT32_C(0x303);
    /* PL0 counter reads use independent physical and virtual permissions. */
    cpu.cpsr = DDVM_ARM32_MODE_USR;
    cpu.r[15] = 28u;
    put32(mem, 28u, cp15_mrrc_counter(0u, 2u, 3u));
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[2] == (uint32_t)cpu.generic_timer_counter);
    cpu.r[15] = 32u;
    put32(mem, 32u, cp15_mrrc_counter(1u, 4u, 5u));
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[4] == (uint32_t)cpu.generic_timer_counter);
    cpu.r[15] = 36u;
    put32(mem, 36u, cp15_instruction(true, 14u, 8u, 3u, 0u));
    assert(ddvm_arm32_step(&cpu));
    assert((int32_t)cpu.r[8] == 0);

    cpu.generic_timer_kctl &= ~UINT32_C(2);
    cpu.r[15] = 40u;
    put32(mem, 40u, cp15_mrrc_counter(1u, 4u, 5u));
    assert(ddvm_arm32_step(&cpu));
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_UND);

    /* Timer register reads have a separate PL0VTEN permission. */
    cpu.cpsr = DDVM_ARM32_MODE_USR;
    cpu.generic_timer_kctl &= ~UINT32_C(0x100);
    cpu.r[15] = 44u;
    put32(mem, 44u, cp15_instruction(true, 14u, 8u, 3u, 0u));
    assert(ddvm_arm32_step(&cpu));
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_UND);

    /* Physical counter permission is independent of virtual access. */
    cpu.cpsr = DDVM_ARM32_MODE_USR;
    cpu.generic_timer_kctl &= ~UINT32_C(1);
    cpu.r[15] = 48u;
    put32(mem, 48u, cp15_mrrc_counter(0u, 2u, 3u));
    assert(ddvm_arm32_step(&cpu));
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_UND);

    /* Timer reset clears both channels and their control state. */
    ddvm_arm32_reset_vb1(&cpu);
    assert(cpu.generic_timer_counter == 0u);
    assert(cpu.generic_timer_compare == 0u);
    assert(cpu.generic_timer_virtual_compare == 0u);
    assert(cpu.generic_timer_control == 0u);
    assert(cpu.generic_timer_virtual_control == 0u);
}

static void test_timer_irq_controller_and_cpu_delivery(void) {
 uint8_t memory[256]={0};ddvm_arm32 cpu;ddvm_irq_controller ic;ddvm_virtual_timer timer;
 assert(ddvm_arm32_init(&cpu,memory,sizeof(memory)));ddvm_irqc_init(&ic);
 ddvm_timer_init(&timer,&ic,3u);assert(ddvm_devices_map(&cpu.bus,&timer,&ic,0x1000u,0x2000u));
 assert(ddvm_bus_write(&cpu.bus,0x1004u,4u,5u));
 assert(ddvm_bus_write(&cpu.bus,0x1008u,4u,DDVM_TIMER_ENABLE|DDVM_TIMER_IRQ_ENABLE));
 assert(ddvm_irqc_set_enabled(&ic,3u,true));
 ddvm_timer_tick(&timer,4u);assert(!ddvm_irqc_irq_asserted(&ic));
 ddvm_timer_tick(&timer,1u);assert(timer.status&DDVM_TIMER_STATUS_IRQ);assert(ddvm_irqc_irq_asserted(&ic));
 ddvm_arm32_reset(&cpu,0u);cpu.cpsr=DDVM_ARM32_MODE_SVC;
 ddvm_arm32_set_irq_line(&cpu,ddvm_irqc_irq_asserted(&ic));put32(memory,0u,0xe1a00000u);
 assert(ddvm_arm32_step(&cpu));assert(cpu.r[15]==0x18u);
 assert((cpu.cpsr&DDVM_ARM32_MODE_MASK)==DDVM_ARM32_MODE_IRQ);
 assert(cpu.r[14]==4u);assert(cpu.spsr[2]==DDVM_ARM32_MODE_SVC);
 assert(ddvm_bus_write(&cpu.bus,0x2008u,4u,UINT32_C(1)<<3));
 assert(!ddvm_irqc_irq_asserted(&ic));ddvm_arm32_set_irq_line(&cpu,false);
 put32(memory,0x18u,0xe25ef004u); /* SUBS pc,lr,#4: architectural IRQ return */
 assert(ddvm_arm32_step(&cpu));
 assert(cpu.r[15]==0u);assert((cpu.cpsr&DDVM_ARM32_MODE_MASK)==DDVM_ARM32_MODE_SVC);
}



typedef struct { uint8_t bytes[16]; size_t count; } uart_capture;
static bool capture_uart_tx(void *context, uint8_t value) {
    uart_capture *capture = context;
    if (!capture || capture->count >= sizeof(capture->bytes)) return false;
    capture->bytes[capture->count++] = value;
    return true;
}
static void test_machine_realtime_generic_timer_clock(void) {
    uint8_t ram[4096] = {0};
    const ddvm_machine_config config = {
        .ram = ram, .ram_size = sizeof(ram), .ram_base = 0x1000u,
        .timer_base = 0x4000u, .irqc_base = 0x4100u, .uart_base = 0x4200u,
        .timer_irq = 4u, .uart_irq = 5u
    };
    ddvm_machine machine;
    assert(ddvm_machine_init(&machine, &config, 0x1000u));

    machine.cpu.generic_timer_compare = 1u;
    machine.cpu.generic_timer_control = 1u;
    ddvm_machine_advance_time_ns(&machine, 999u);
    assert(machine.cpu.generic_timer_counter == 0u);
    assert((machine.gicv2.pending & (UINT64_C(1) << 30)) == 0u);

    /* Fractional sub-tick time is retained across calls. */
    ddvm_machine_advance_time_ns(&machine, 1u);
    assert(machine.cpu.generic_timer_counter == 1u);
    assert((machine.gicv2.pending & (UINT64_C(1) << 30)) != 0u);

    /* Physical and virtual channels expire independently on their GIC PPIs. */
    machine.cpu.generic_timer_control = 1u;
    machine.cpu.generic_timer_virtual_control = 1u;
    machine.cpu.generic_timer_compare = machine.cpu.generic_timer_counter + 1u;
    machine.cpu.generic_timer_virtual_compare = machine.cpu.generic_timer_counter + 2u;
    /* Direct test-register setup must be followed by the machine IRQ resync. */
    ddvm_machine_tick(&machine, 0u);
    assert((machine.gicv2.pending & (UINT64_C(1) << 30)) == 0u);
    assert((machine.gicv2.pending & (UINT64_C(1) << 27)) == 0u);
    ddvm_machine_advance_time_ns(&machine, UINT64_C(999));
    assert(machine.cpu.generic_timer_counter == 1u);
    assert((machine.gicv2.pending & (UINT64_C(1) << 30)) == 0u);
    assert((machine.gicv2.pending & (UINT64_C(1) << 27)) == 0u);
    ddvm_machine_advance_time_ns(&machine, UINT64_C(1));
    assert(machine.cpu.generic_timer_counter == 2u);
    assert((machine.gicv2.pending & (UINT64_C(1) << 30)) != 0u);
    assert((machine.gicv2.pending & (UINT64_C(1) << 27)) == 0u);
    ddvm_machine_advance_time_ns(&machine, UINT64_C(1000));
    assert(machine.cpu.generic_timer_counter == 3u);
    assert((machine.gicv2.pending & (UINT64_C(1) << 30)) != 0u);
    assert((machine.gicv2.pending & (UINT64_C(1) << 27)) != 0u);

    /* A stopped VM ignores elapsed time and cannot carry a partial tick over restart. */
    ddvm_machine_advance_time_ns(&machine, UINT64_C(999));
    assert(machine.generic_timer_fractional_numerator == UINT64_C(999000000));
    ddvm_machine_stop(&machine);
    ddvm_machine_advance_time_ns(&machine, UINT64_C(1000000));
    assert(machine.cpu.generic_timer_counter == 3u);
    assert(machine.generic_timer_fractional_numerator == UINT64_C(999000000));

    /* Repeated starts reset counter, channels, GIC pending state and fractional phase. */
    for (unsigned cycle = 0u; cycle < 3u; ++cycle) {
        assert(ddvm_machine_start(&machine));
        assert(machine.cpu.generic_timer_counter == 0u);
        assert(machine.generic_timer_fractional_numerator == 0u);
        assert(machine.cpu.generic_timer_control == 0u);
        assert(machine.cpu.generic_timer_virtual_control == 0u);
        assert((machine.gicv2.pending &
                ((UINT64_C(1) << 30) | (UINT64_C(1) << 27))) == 0u);

        ddvm_machine_advance_time_ns(&machine, UINT64_C(999));
        assert(machine.cpu.generic_timer_counter == 0u);
        assert(machine.generic_timer_fractional_numerator == UINT64_C(999000000));
        ddvm_machine_stop(&machine);
        ddvm_machine_advance_time_ns(&machine, UINT64_C(1));
        assert(machine.cpu.generic_timer_counter == 0u);
        assert(machine.generic_timer_fractional_numerator == UINT64_C(999000000));
    }
}

static void test_uart_mmio_console_and_irq(void) {
    uint8_t memory[256] = {0};
    ddvm_arm32 cpu;
    ddvm_irq_controller irqc;
    ddvm_uart uart;
    uart_capture capture = {{0}, 0};
    assert(ddvm_arm32_init(&cpu, memory, sizeof(memory)));
    ddvm_irqc_init(&irqc);
    ddvm_uart_init(&uart, &irqc, 5u, &capture, capture_uart_tx);
    assert(ddvm_uart_map(&cpu.bus, &uart, 0x3000u));
    assert(ddvm_bus_write(&cpu.bus, 0x3000u, 1u, 'D'));
    assert(ddvm_bus_write(&cpu.bus, 0x3000u, 1u, 'D'));
    assert(capture.count == 2u && capture.bytes[0] == 'D' && capture.bytes[1] == 'D');
    assert(ddvm_bus_write(&cpu.bus, 0x3008u, 1u, DDVM_UART_CONTROL_RX_IRQ));
    assert(ddvm_irqc_set_enabled(&irqc, 5u, true));
    assert(ddvm_uart_receive(&uart, 'X') && !ddvm_uart_receive(&uart, 'Y'));
    assert(ddvm_irqc_irq_asserted(&irqc));
    uint32_t value = 0;
    assert(ddvm_bus_read(&cpu.bus, 0x3004u, 1u, DDVM_ACCESS_READ, &value));
    assert(value == (DDVM_UART_STATUS_RX_READY | DDVM_UART_STATUS_TX_READY));
    assert(ddvm_bus_read(&cpu.bus, 0x3000u, 1u, DDVM_ACCESS_READ, &value));
    assert(value == 'X' && !uart.rx_ready && !ddvm_irqc_irq_asserted(&irqc));
    assert(ddvm_bus_read(&cpu.bus, 0x3000u, 1u, DDVM_ACCESS_READ, &value) && value == 0u);
    assert(!ddvm_bus_read(&cpu.bus, 0x3004u, 4u, DDVM_ACCESS_READ, &value));
    assert(cpu.bus.fault.kind == DDVM_FAULT_DEVICE);
}

static void test_machine_network_controller(void) {
    uint8_t ram[4096] = {0};
    const ddvm_machine_config config = {
        .ram = ram, .ram_size = sizeof(ram), .ram_base = 0x1000u,
        .timer_base = 0x4000u, .irqc_base = 0x4100u, .uart_base = 0x4200u,
        .timer_irq = 4u, .uart_irq = 5u,
        .network_base = 0x5000u, .network_irq = 6u
    };
    ddvm_machine machine;
    uint32_t value = 0u;
    uint8_t packet[64] = {0x02u, 0x00u, 0x00u, 0x00u, 0x00u, 0x01u};
    uint8_t received[64] = {0};
    size_t length = 0u;

    assert(ddvm_machine_init(&machine, &config, 0x1000u));
    assert(ddvm_bus_read(&machine.cpu.bus, config.network_base +
                         DDVM_NET_REG_VERSION, 4u, DDVM_ACCESS_READ, &value));
    assert(value == DDVM_NET_VERSION);
    assert(ddvm_irqc_set_enabled(&machine.irqc, config.network_irq, true));

    /* Each interface has independent RX and TX queues behind the machine API. */
    for (unsigned id = 0u; id < DDVM_NET_INTERFACE_COUNT; ++id) {
        assert(ddvm_bus_write(&machine.cpu.bus, config.network_base +
                              DDVM_NET_REG_SELECT, 4u, id));
        assert(ddvm_bus_write(&machine.cpu.bus, config.network_base +
                              DDVM_NET_REG_CONTROL, 4u,
                              DDVM_NET_CONTROL_ENABLE | DDVM_NET_CONTROL_RX_IRQ));
        assert(ddvm_machine_network_set_link(&machine, id, true));
        assert(machine.network.interfaces[id].link_up);
        assert(!ddvm_machine_network_set_link(&machine, DDVM_NET_INTERFACE_COUNT, true));
        packet[5] = (uint8_t)(id + 1u);
        assert(ddvm_machine_network_receive(&machine, id, packet,
                                             sizeof(packet)));
        assert(ddvm_bus_write(&machine.cpu.bus, config.network_base +
                              DDVM_NET_REG_TX_LENGTH, 4u, sizeof(packet)));
        for (size_t i = 0u; i < sizeof(packet); ++i)
            assert(ddvm_bus_write(&machine.cpu.bus, config.network_base +
                                  DDVM_NET_REG_TX_DATA + (uint32_t)i,
                                  1u, packet[i]));
        assert(ddvm_bus_write(&machine.cpu.bus, config.network_base +
                              DDVM_NET_REG_TX_SUBMIT, 4u, 1u));
        memset(received, 0, sizeof(received));
        length = 0u;
        assert(!ddvm_machine_network_dequeue_tx(&machine, id, received,
                                                 1u, &length));
        assert(ddvm_machine_network_dequeue_tx(&machine, id, received,
                                                 sizeof(received), &length));
        assert(length == sizeof(packet));
        assert(memcmp(packet, received, sizeof(packet)) == 0);
        assert(!ddvm_machine_network_dequeue_tx(&machine, id, received,
                                                 sizeof(received), &length));
    }

    assert(machine.network.irq_status ==
           ((UINT32_C(1) << DDVM_NET_INTERFACE_COUNT) - 1u));
    assert(ddvm_irqc_irq_asserted(&machine.irqc));
    assert(machine.cpu.irq_pending);

    /* Queue-full and invalid interface/packet requests fail without mutation. */
    packet[5] = 1u;
    for (unsigned queued = 1u; queued < DDVM_NET_QUEUE_DEPTH; ++queued)
        assert(ddvm_machine_network_receive(&machine, 0u, packet,
                                             sizeof(packet)));
    assert(!ddvm_machine_network_receive(&machine, 0u, packet, sizeof(packet)));
    assert(!ddvm_machine_network_receive(&machine, DDVM_NET_INTERFACE_COUNT,
                                          packet, sizeof(packet)));
    assert(!ddvm_machine_network_receive(&machine, 0u, NULL, sizeof(packet)));
    assert(!ddvm_machine_network_receive(&machine, 0u, packet,
                                          DDVM_NET_MIN_PACKET_SIZE - 1u));
    assert(machine.network.interfaces[0].rx_count == DDVM_NET_QUEUE_DEPTH);

    /* Guest pops clear only the corresponding interface's level interrupt. */
    for (unsigned id = 0u; id < DDVM_NET_INTERFACE_COUNT; ++id) {
        assert(ddvm_bus_write(&machine.cpu.bus, config.network_base +
                              DDVM_NET_REG_SELECT, 4u, id));
        while (machine.network.interfaces[id].rx_count != 0u)
            assert(ddvm_bus_write(&machine.cpu.bus, config.network_base +
                                  DDVM_NET_REG_RX_POP, 4u, 1u));
        assert((machine.network.irq_status & (UINT32_C(1) << id)) == 0u);
    }
    assert(machine.network.irq_status == 0u);
    assert(!ddvm_irqc_irq_asserted(&machine.irqc));

    /* Machine stepping synchronizes the cleared device IRQ to the CPU line. */
    assert(ddvm_machine_step(&machine));
    assert(!machine.cpu.irq_pending);

    /* A newly received frame reaches the CPU's architectural IRQ exception. */
    assert(ddvm_bus_write(&machine.cpu.bus, config.network_base +
                          DDVM_NET_REG_SELECT, 4u, 2u));
    assert(ddvm_machine_network_receive(&machine, 2u, packet, sizeof(packet)));
    machine.cpu.cpsr &= ~UINT32_C(0x80);
    assert(ddvm_machine_step(&machine));
    assert(machine.last_exception == DDVM_MACHINE_EXCEPTION_IRQ);
    assert((machine.cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_IRQ);

    ddvm_machine_reset(&machine);
    assert(machine.network.selected_interface == 0u);
    assert(!machine.network.interfaces[2].link_up);
    assert(machine.network.interfaces[2].control == 0u);
    assert(machine.network.irq_status == 0u);
    assert(!ddvm_irqc_irq_asserted(&machine.irqc));

    ddvm_machine_config invalid = config;
    invalid.network_base = config.ram_base;
    assert(!ddvm_machine_init(&machine, &invalid, 0x1000u));
    invalid = config;
    invalid.network_irq = config.uart_irq;
    assert(!ddvm_machine_init(&machine, &invalid, 0x1000u));
}

typedef struct { uint8_t bytes[8]; size_t count; } machine_tx_capture;
static bool machine_capture_tx(void *context, uint8_t value) {
    machine_tx_capture *capture = context;
    if (!capture || capture->count >= sizeof(capture->bytes)) return false;
    capture->bytes[capture->count++] = value;
    return true;
}
static void test_machine_integration(void) {
    uint8_t ram[4096];
    memset(ram, 0, sizeof(ram));
    machine_tx_capture capture = {{0}, 0};
    const ddvm_machine_config config = {
        .ram = ram, .ram_size = sizeof(ram), .ram_base = 0x1000u,
        .timer_base = 0x4000u, .irqc_base = 0x4100u, .uart_base = 0x4200u,
        .timer_irq = 4u, .uart_irq = 5u,
        .uart_tx_context = &capture, .uart_tx = machine_capture_tx
    };
    put32(ram, 0u, 0xe3a00048u);
    put32(ram, 4u, 0xe5c10000u);
    ddvm_machine machine;
    assert(ddvm_machine_init(&machine, &config, 0x1000u));
    machine.cpu.r[1] = config.uart_base;
    assert(ddvm_machine_step(&machine) && ddvm_machine_step(&machine));
    assert(capture.count == 1u && capture.bytes[0] == 'H');
    assert(ddvm_irqc_set_enabled(&machine.irqc, config.timer_irq, true));
    machine.timer.compare = 3u;
    machine.timer.control = DDVM_TIMER_ENABLE | DDVM_TIMER_IRQ_ENABLE;
    ddvm_machine_tick(&machine, 3u);
    assert(machine.cpu.irq_pending);
    machine.cpu.cpsr &= ~UINT32_C(0x80);
    assert(ddvm_machine_step(&machine));
    assert(machine.cpu.r[15] == 0x18u);
    assert((machine.cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_IRQ);
    assert(machine.last_exception == DDVM_MACHINE_EXCEPTION_IRQ);

    /* Both architectural timer PPIs are level-pending at their GIC IDs. */
    machine.cpu.generic_timer_compare = machine.cpu.generic_timer_counter + 2u;
    machine.cpu.generic_timer_control = 1u;
    machine.cpu.generic_timer_virtual_compare = machine.cpu.generic_timer_counter + 2u;
    machine.cpu.generic_timer_virtual_control = 1u;
    ddvm_machine_tick(&machine, 2u);
    assert((machine.gicv2.pending & (UINT64_C(1) << 30)) != 0u);
    assert((machine.gicv2.pending & (UINT64_C(1) << 27)) != 0u);
    ddvm_machine_reset(&machine);
    assert(machine.cpu.r[15] == 0x1000u && machine.timer.count == 0u);
    assert(machine.irqc.pending == 0u && !machine.uart.rx_ready && ram[0] == 0x48u);
    ddvm_machine_config invalid = config;
    invalid.uart_base = invalid.timer_base + 8u;
    assert(!ddvm_machine_init(&machine, &invalid, 0x1000u));
    assert(!ddvm_machine_init(&machine, &config, 0x5000u));
}


static void put16(uint8_t *m, unsigned a, uint16_t v) {
    m[a] = (uint8_t)v;
    m[a + 1u] = (uint8_t)(v >> 8);
}


typedef struct { uint8_t bytes[64]; size_t length; uint32_t fd; } guest_output;
static bool guest_capture_write(void *context, uint32_t fd, const uint8_t *data, size_t length) {
    guest_output *out = (guest_output *)context;
    if (!out || length > sizeof(out->bytes) - out->length) return false;
    memcpy(out->bytes + out->length, data, length);
    out->length += length; out->fd = fd; return true;
}

static void test_machine_guest_runtime_abi(void) {
    uint8_t ram[4096] = {0};
    guest_output output = {{0}, 0u, 0u};
    const ddvm_machine_config config = {
        .ram = ram, .ram_size = sizeof(ram), .ram_base = 0x1000u,
        .timer_base = 0x4000u, .irqc_base = 0x4100u, .uart_base = 0x4200u,
        .timer_irq = 4u, .uart_irq = 5u,
        .guest_io_context = &output, .guest_write = guest_capture_write
    };
    ddvm_machine machine;
    const uint32_t program[] = {
        0xe3a00001u, 0xe3a01c12u, 0xe3a02005u, 0xef000001u,
        0xe3a00007u, 0xef000000u
    };
    assert(ddvm_machine_init(&machine, &config, 0x1000u));
    for (unsigned i = 0; i < sizeof(program)/sizeof(program[0]); ++i) put32(ram, i*4u, program[i]);
    memcpy(&ram[0x200], "hello", 5u);
    assert(ddvm_machine_run(&machine, 20u) == DDVM_STOP_GUEST_EXIT);
    assert(!machine.running && machine.cpu.halted && machine.exit_status == 7u);
    assert(output.fd == 1u && output.length == 5u && memcmp(output.bytes, "hello", 5u) == 0);
    assert(machine.last_exception == DDVM_MACHINE_EXCEPTION_SVC);

    assert(ddvm_machine_start(&machine));
    put32(ram, 0u, 0xeafffffeu);
    assert(ddvm_machine_run(&machine, 3u) == DDVM_STOP_INSTRUCTION_LIMIT);
    assert(!machine.running && machine.cpu.instructions == 3u);

    assert(ddvm_machine_start(&machine));
    put32(ram, 0u, 0xee000e10u); /* Unsupported CP14 instruction enters Undefined. */
    assert(ddvm_machine_run(&machine, 4u) == DDVM_STOP_GUEST_FAULT);
    assert(machine.last_exception == DDVM_MACHINE_EXCEPTION_UNDEFINED);

    assert(ddvm_machine_start(&machine));
    put32(ram, 0u, 0xef000063u);
    assert(ddvm_machine_run(&machine, 4u) == DDVM_STOP_BAD_SYSCALL);
}

static void test_machine_elf32_loader(void) {
    uint8_t ram[4096];
    uint8_t elf[0xa0] = {0};
    machine_tx_capture capture = {{0}, 0};
    const ddvm_machine_config config = {
        .ram = ram, .ram_size = sizeof(ram), .ram_base = 0x1000u,
        .timer_base = 0x4000u, .irqc_base = 0x4100u, .uart_base = 0x4200u,
        .timer_irq = 4u, .uart_irq = 5u,
        .uart_tx_context = &capture, .uart_tx = machine_capture_tx
    };
    ddvm_machine machine;
    memset(ram, 0xa5, sizeof(ram));
    elf[0] = 0x7fu; elf[1] = 'E'; elf[2] = 'L'; elf[3] = 'F';
    elf[4] = 1u; elf[5] = 1u; elf[6] = 1u;
    put16(elf, 16u, 2u);
    put16(elf, 18u, 40u);
    put32(elf, 20u, 1u);
    put32(elf, 24u, 0x1100u);
    put32(elf, 28u, 52u);
    put16(elf, 40u, 52u);
    put16(elf, 42u, 32u);
    put16(elf, 44u, 2u);

    put32(elf, 52u, 1u);
    put32(elf, 56u, 0x80u);
    put32(elf, 60u, 0x1100u);
    put32(elf, 64u, 0x1100u);
    put32(elf, 68u, 8u);
    put32(elf, 72u, 12u);
    put32(elf, 76u, 5u);
    put32(elf, 80u, 4u);
    put32(elf, 0x80u, 0xe3a00048u);
    put32(elf, 0x84u, 0xe5c10000u);

    put32(elf, 84u, 1u);
    put32(elf, 88u, 0x90u);
    put32(elf, 92u, 0x1200u);
    put32(elf, 96u, 0x1200u);
    put32(elf, 100u, 4u);
    put32(elf, 104u, 8u);
    put32(elf, 108u, 6u);
    put32(elf, 112u, 4u);
    put32(elf, 0x90u, 0x12345678u);

    assert(ddvm_machine_init(&machine, &config, 0x1000u));
    ddvm_machine_stop(&machine);
    assert(ddvm_machine_load_elf32(&machine, elf, sizeof(elf)));
    assert(machine.reset_entry == 0x1100u);
    assert(machine.image_load_address == 0x1100u);
    assert(machine.image_size == 0x108u);
    assert(get32(ram, 0x100u) == 0xe3a00048u);
    assert(get32(ram, 0x104u) == 0xe5c10000u);
    assert(get32(ram, 0x108u) == 0u);
    assert(get32(ram, 0x200u) == 0x12345678u);
    assert(get32(ram, 0x204u) == 0u);

    assert(ddvm_machine_start(&machine));
    machine.cpu.r[1] = config.uart_base;
    assert(ddvm_machine_step(&machine));
    assert(ddvm_machine_step(&machine));
    assert(capture.count == 1u && capture.bytes[0] == 'H');

    ddvm_machine_stop(&machine);
    const uint32_t old_entry = machine.reset_entry;
    const uint8_t old_byte = ram[0x100u];
    assert(!ddvm_machine_load_elf32(&machine, elf, 40u));
    assert(machine.reset_entry == old_entry && ram[0x100u] == old_byte);

    uint8_t invalid[sizeof(elf)];
    memcpy(invalid, elf, sizeof(elf));
    put32(invalid, 24u, 0x1108u); /* Entry points into executable BSS. */
    assert(!ddvm_machine_load_elf32(&machine, invalid, sizeof(invalid)));
    assert(machine.reset_entry == old_entry && ram[0x100u] == old_byte);

    memcpy(invalid, elf, sizeof(elf));
    put16(invalid, 18u, 183u);
    assert(!ddvm_machine_load_elf32(&machine, invalid, sizeof(invalid)));
    assert(machine.reset_entry == old_entry && ram[0x100u] == old_byte);

    memcpy(invalid, elf, sizeof(elf));
    put32(invalid, 64u, 0x5000u);
    assert(!ddvm_machine_load_elf32(&machine, invalid, sizeof(invalid)));
    assert(machine.reset_entry == old_entry && ram[0x100u] == old_byte);

    memcpy(invalid, elf, sizeof(elf));
    put32(invalid, 60u, 0x1ffcu);
    put32(invalid, 64u, 0x1ffcu);
    assert(!ddvm_machine_load_elf32(&machine, invalid, sizeof(invalid)));
    assert(machine.reset_entry == old_entry && ram[0x100u] == old_byte);
}

static void test_machine_flat_image_loader(void) {
    uint8_t ram[4096];
    memset(ram, 0, sizeof(ram));
    machine_tx_capture capture = {{0}, 0};
    const ddvm_machine_config config = {
        .ram = ram, .ram_size = sizeof(ram), .ram_base = 0x1000u,
        .timer_base = 0x4000u, .irqc_base = 0x4100u, .uart_base = 0x4200u,
        .timer_irq = 4u, .uart_irq = 5u,
        .uart_tx_context = &capture, .uart_tx = machine_capture_tx
    };
    const uint8_t image[] = {
        0x48u, 0x00u, 0xa0u, 0xe3u, /* MOV r0,#'H' */
        0x00u, 0x00u, 0xc1u, 0xe5u  /* STRB r0,[r1] */
    };
    ddvm_machine machine;
    assert(ddvm_machine_init(&machine, &config, 0x1000u));
    ddvm_machine_stop(&machine);
    assert(ddvm_machine_load_flat_image(&machine, image, sizeof(image),
                                         0x1100u, 0u));
    assert(machine.image_load_address == 0x1100u);
    assert(machine.image_size == sizeof(image));
    assert(machine.reset_entry == 0x1100u);
    assert(memcmp(&ram[0x100], image, sizeof(image)) == 0);

    const uint8_t sentinel = ram[0xffcu];
    assert(!ddvm_machine_load_flat_image(&machine, image, sizeof(image),
                                         0x1ffcu, 0u));
    assert(ram[0xffcu] == sentinel);
    assert(!ddvm_machine_load_flat_image(&machine, image, sizeof(image),
                                         0x1100u, 2u));
    assert(!ddvm_machine_load_flat_image(&machine, image, sizeof(image),
                                         0x5000u, 0u));
    assert(!ddvm_machine_load_flat_image(&machine, NULL, sizeof(image),
                                         0x1100u, 0u));

    assert(ddvm_machine_start(&machine));
    assert(machine.running && machine.cpu.r[15] == 0x1100u);
    machine.cpu.r[1] = config.uart_base;
    assert(ddvm_machine_step(&machine));
    assert(ddvm_machine_step(&machine));
    assert(capture.count == 1u && capture.bytes[0] == 'H');

    ddvm_machine_stop(&machine);
    assert(!machine.running && !ddvm_machine_step(&machine));
    assert(ddvm_machine_start(&machine));
    assert(machine.running && !machine.cpu.halted && machine.cpu.r[15] == 0x1100u);
    ddvm_machine_stop(&machine);

    const uint8_t bad_instruction[] = {0x10u, 0x0eu, 0x00u, 0xeeu}; /* Unsupported CP14 instruction */
    assert(ddvm_machine_load_flat_image(&machine, bad_instruction,
                                         sizeof(bad_instruction), 0x1200u, 0u));
    assert(ddvm_machine_start(&machine));
    assert(ddvm_machine_step(&machine));
    assert(machine.last_exception == DDVM_MACHINE_EXCEPTION_UNDEFINED);
    assert(machine.last_exception_address == 0x1200u);

    ddvm_machine_stop(&machine);
    const uint8_t svc_instruction[] = {0x00u, 0x00u, 0x00u, 0xefu};
    assert(ddvm_machine_load_flat_image(&machine, svc_instruction,
                                         sizeof(svc_instruction), 0x1300u, 0u));
    assert(ddvm_machine_start(&machine) && ddvm_machine_step(&machine));
    assert(machine.last_exception == DDVM_MACHINE_EXCEPTION_SVC);
    assert(machine.last_exception_address == 0x1300u);

    ddvm_machine_stop(&machine);
    const uint8_t data_abort_instruction[] = {0x00u, 0x00u, 0x91u, 0xe5u};
    assert(ddvm_machine_load_flat_image(&machine, data_abort_instruction,
                                         sizeof(data_abort_instruction), 0x1400u, 0u));
    assert(ddvm_machine_start(&machine));
    machine.cpu.r[1] = 0x5000u;
    assert(ddvm_machine_step(&machine));
    assert(machine.last_exception == DDVM_MACHINE_EXCEPTION_DATA_ABORT);
    assert(machine.last_exception_address == 0x5000u);
}


static void test_pc_relative_literal_load(void) {
    uint8_t memory[32] = {0};
    ddvm_arm32 cpu;
    put32(memory, 0u, 0xe59f1004u); /* LDR r1,[pc,#4] */
    put32(memory, 8u, 0xdeadbeefu);
    put32(memory, 12u, 0x12345678u);
    assert(ddvm_arm32_init(&cpu, memory, sizeof(memory)));
    ddvm_arm32_reset(&cpu, 0u);
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[1] == 0x12345678u);
}

static void test_block_device_storage(void) {
    uint8_t backing[4u * DDVM_BLOCK_SECTOR_SIZE];
    uint8_t written[2u * DDVM_BLOCK_SECTOR_SIZE], readback[2u * DDVM_BLOCK_SECTOR_SIZE];
    memset(backing, 0, sizeof(backing));
    for (size_t i = 0; i < sizeof(written); ++i) written[i] = (uint8_t)(i * 17u + 3u);
    ddvm_block_device device = {0};
    assert(ddvm_block_device_init(&device, backing, sizeof(backing)));
    assert(device.sector_count == 4u);
    assert(ddvm_block_write(&device, 1u, 2u, written));
    memset(readback, 0, sizeof(readback));
    assert(ddvm_block_read(&device, 1u, 2u, readback));
    assert(memcmp(readback, written, sizeof(written)) == 0);
    uint8_t before[sizeof(backing)]; memcpy(before, backing, sizeof(backing));
    assert(!ddvm_block_read(&device, 3u, 2u, readback));
    assert(!ddvm_block_write(&device, UINT32_MAX, 2u, written));
    assert(!ddvm_block_read(&device, 0u, 0u, readback));
    assert(memcmp(before, backing, sizeof(backing)) == 0);
    assert(!ddvm_block_device_init(&device, backing, sizeof(backing) - 1u));
    assert(!ddvm_block_device_init(&device, backing, 0u));
    uint8_t ram[4096] = {0};
    const ddvm_machine_config config = {
        .ram = ram, .ram_size = sizeof(ram), .ram_base = 0x1000u,
        .block_storage = backing, .block_storage_size = sizeof(backing),
        .timer_base = 0x4000u, .irqc_base = 0x4100u, .uart_base = 0x4200u,
        .timer_irq = 4u, .uart_irq = 5u
    };
    ddvm_machine machine;
    assert(ddvm_machine_init(&machine, &config, 0x1000u));
    assert(machine.block_device.initialized && machine.block_device.sector_count == 4u);
    memset(readback, 0, sizeof(readback));
    assert(ddvm_block_read(&machine.block_device, 1u, 2u, readback));
    assert(memcmp(readback, written, sizeof(written)) == 0);
    ddvm_machine_reset(&machine);
    memset(readback, 0, sizeof(readback));
    assert(ddvm_block_read(&machine.block_device, 1u, 2u, readback));
    assert(memcmp(readback, written, sizeof(written)) == 0);
    ddvm_machine_config invalid = config;
    invalid.block_storage_size = sizeof(backing) - 1u;
    assert(!ddvm_machine_init(&machine, &invalid, 0x1000u));
    invalid = config; invalid.block_storage = NULL;
    assert(!ddvm_machine_init(&machine, &invalid, 0x1000u));
}

static void test_branch_exchange(void) {
    uint8_t memory[64] = {0};
    ddvm_arm32 cpu;
    assert(ddvm_arm32_init(&cpu, memory, sizeof(memory)));

    ddvm_arm32_reset(&cpu, 0u);
    put32(memory, 0u, 0xe12fff1eu); /* BX lr */
    cpu.r[14] = 0x20u;
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[15] == 0x20u);
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_USR);

    ddvm_arm32_reset(&cpu, 0u);
    put32(memory, 0u, 0xe12fff10u); /* BX r0 to unsupported Thumb state */
    cpu.r[0] = 0x21u;
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[15] == 0x04u);
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_UND);
    assert(cpu.r[14] == 0x04u);

    ddvm_arm32_reset(&cpu, 0u);
    put32(memory, 0u, 0xe12fff36u); /* BLX r6 */
    cpu.r[6] = 0x30u;
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[15] == 0x30u);
    assert(cpu.r[14] == 0x04u);
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_USR);

    ddvm_arm32_reset(&cpu, 0u);
    put32(memory, 0u, 0xe12fff30u); /* BLX r0 to unsupported Thumb state */
    cpu.r[0] = 0x31u;
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[15] == 0x04u);
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_UND);
    assert(cpu.r[14] == 0x04u);
}

static void test_count_leading_zeros(void) {
    uint8_t memory[64] = {0};
    ddvm_arm32 cpu;
    assert(ddvm_arm32_init(&cpu, memory, sizeof(memory)));
    ddvm_arm32_reset(&cpu, 0u);

    cpu.r[0] = 0u;
    for (unsigned address = 0u; address < 24u; address += 4u)
        put32(memory, address, 0xe16f1f10u); /* CLZ r1,r0 */

    cpu.r[0] = 0u;
    assert(ddvm_arm32_step(&cpu) && cpu.r[1] == 32u);

    cpu.r[0] = 1u;
    assert(ddvm_arm32_step(&cpu) && cpu.r[1] == 31u);

    cpu.r[0] = 0x00f00000u;
    assert(ddvm_arm32_step(&cpu) && cpu.r[1] == 8u);

    cpu.r[0] = 0x80000000u;
    assert(ddvm_arm32_step(&cpu) && cpu.r[1] == 0u);

    cpu.r[0] = 0x00000010u;
    cpu.r[1] = 0xfeedfaceu;
    cpu.cpsr |= DDVM_ARM32_Z;
    cpu.r[15] = 16u;
    put32(memory, 16u, 0x016f1f10u); /* CLZ r1,r0, EQ */
    assert(ddvm_arm32_step(&cpu) && cpu.r[1] == 27u);

    cpu.cpsr &= ~DDVM_ARM32_Z;
    cpu.r[1] = 0xfeedfaceu;
    cpu.r[15] = 20u;
    put32(memory, 20u, 0x016f1f10u); /* CLZ r1,r0, EQ */
    assert(ddvm_arm32_step(&cpu) && cpu.r[1] == 0xfeedfaceu);
}

static void test_reverse_subtract(void) {
    uint8_t memory[64] = {0};
    ddvm_arm32 cpu;
    assert(ddvm_arm32_init(&cpu, memory, sizeof(memory)));
    ddvm_arm32_reset(&cpu, 0u);
    cpu.r[1] = 5u;
    put32(memory, 0u, 0xe2612001u); /* RSB r2,r1,#1 */
    put32(memory, 4u, 0xe2713001u); /* RSBS r3,r1,#1 */
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[2] == UINT32_C(0xfffffffc));
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[3] == UINT32_C(0xfffffffc));
    assert((cpu.cpsr & DDVM_ARM32_N) != 0u);
    assert((cpu.cpsr & (DDVM_ARM32_Z | DDVM_ARM32_C | DDVM_ARM32_V)) == 0u);

    cpu.r[1] = UINT32_C(0x80000000);
    cpu.r[15] = 8u;
    put32(memory, 8u, 0xe2714000u); /* RSBS r4,r1,#0: signed overflow */
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[4] == UINT32_C(0x80000000));
    assert((cpu.cpsr & (DDVM_ARM32_N | DDVM_ARM32_C | DDVM_ARM32_V)) ==
           (DDVM_ARM32_N | DDVM_ARM32_V));
}

static void test_compare_negative(void) {
    uint8_t memory[64] = {0};
    ddvm_arm32 cpu;
    assert(ddvm_arm32_init(&cpu, memory, sizeof(memory)));
    ddvm_arm32_reset(&cpu, 0u);
    cpu.r[0] = UINT32_C(0x13579bdf);
    cpu.r[1] = 5u;
    put32(memory, 0u, 0xe3710003u); /* CMN r1,#3 */
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[0] == UINT32_C(0x13579bdf)); /* CMN never writes Rd. */
    assert((cpu.cpsr & (DDVM_ARM32_N | DDVM_ARM32_Z |
                        DDVM_ARM32_C | DDVM_ARM32_V)) == 0u);

    cpu.r[1] = UINT32_MAX;
    cpu.r[15] = 4u;
    put32(memory, 4u, 0xe3710001u); /* CMN r1,#1: carry and zero */
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[0] == UINT32_C(0x13579bdf));
    assert((cpu.cpsr & (DDVM_ARM32_N | DDVM_ARM32_Z |
                        DDVM_ARM32_C | DDVM_ARM32_V)) ==
           (DDVM_ARM32_Z | DDVM_ARM32_C));

    cpu.r[1] = UINT32_C(0x7fffffff);
    cpu.r[15] = 8u;
    put32(memory, 8u, 0xe3710001u); /* CMN r1,#1: signed overflow */
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[0] == UINT32_C(0x13579bdf));
    assert((cpu.cpsr & (DDVM_ARM32_N | DDVM_ARM32_Z |
                        DDVM_ARM32_C | DDVM_ARM32_V)) ==
           (DDVM_ARM32_N | DDVM_ARM32_V));
}

static void test_halfword_and_signed_load_store(void) {
    uint8_t memory[512] = {0};
    ddvm_arm32 cpu;
    assert(ddvm_arm32_init(&cpu, memory, sizeof(memory)));
    ddvm_arm32_reset(&cpu, 0u);
    cpu.r[0] = 128u;
    cpu.r[1] = 0x0000abcdu;
    put32(memory, 0u, 0xe1c010b2u); /* STRH r1,[r0,#2] */
    put32(memory, 4u, 0xe1d020b2u); /* LDRH r2,[r0,#2] */
    put32(memory, 8u, 0xe1d030d2u); /* LDRSB r3,[r0,#2] */
    put32(memory, 12u, 0xe1d040f2u); /* LDRSH r4,[r0,#2] */
    assert(ddvm_arm32_step(&cpu));
    assert(memory[130] == 0xcdu && memory[131] == 0xabu);
    assert(ddvm_arm32_step(&cpu) && cpu.r[2] == 0xabcdu);
    assert(ddvm_arm32_step(&cpu) && cpu.r[3] == 0xffffffcdu);
    assert(ddvm_arm32_step(&cpu) && cpu.r[4] == 0xffffabcdu);

    /* Post-indexed halfword store updates the base after the transfer. */
    cpu.r[0] = 160u;
    cpu.r[1] = 0x1234u;
    put32(memory, 16u, 0xe0c010b2u); /* STRH r1,[r0],#2 */
    cpu.r[15] = 16u;
    assert(ddvm_arm32_step(&cpu));
    assert(memory[160] == 0x34u && memory[161] == 0x12u);
    assert(cpu.r[0] == 162u);
}


static void run_register_shift(unsigned type, unsigned amount, uint32_t source,
                               bool initial_carry, uint32_t expected,
                               bool expected_carry) {
    uint8_t memory[64] = {0};
    ddvm_arm32 cpu;
    assert(type < 4u);
    assert(ddvm_arm32_init(&cpu, memory, sizeof(memory)));
    ddvm_arm32_reset(&cpu, 0u);
    cpu.r[1] = source;
    cpu.r[2] = amount;
    if (initial_carry) cpu.cpsr |= DDVM_ARM32_C;
    /* MOVS r0,r1,<shift> r2 */
    put32(memory, 0u, 0xe1b00211u | (type << 5));
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[0] == expected);
    assert(((cpu.cpsr & DDVM_ARM32_C) != 0u) == expected_carry);
}

static void test_register_controlled_shifts(void) {
    const uint32_t value = UINT32_C(0x81234567);
    for (unsigned type = 0u; type < 4u; ++type)
        run_register_shift(type, 0u, value, true, value, true);

    run_register_shift(0u, 1u, value, false, UINT32_C(0x02468ace), true);
    run_register_shift(0u, 31u, 1u, false, UINT32_C(0x80000000), false);
    run_register_shift(0u, 32u, 1u, false, 0u, true);
    run_register_shift(0u, 33u, 1u, true, 0u, false);
    run_register_shift(1u, 1u, value, false, UINT32_C(0x4091a2b3), true);
    run_register_shift(1u, 32u, value, false, 0u, true);
    run_register_shift(1u, 33u, value, true, 0u, false);
    run_register_shift(2u, 1u, value, false, UINT32_C(0xc091a2b3), true);
    run_register_shift(2u, 32u, value, false, UINT32_MAX, true);
    run_register_shift(2u, 255u, UINT32_C(0x01234567), false, 0u, false);
    run_register_shift(3u, 1u, value, false, UINT32_C(0xc091a2b3), true);
    run_register_shift(3u, 32u, value, false, value, true);
    run_register_shift(3u, 33u, value, false, UINT32_C(0xc091a2b3), true);
    run_register_shift(3u, 255u, value, false, UINT32_C(0x02468acf), false);

    /* Reserved bit[7] and PC as Rs/Rm take Undefined Instruction. */
    {
        uint8_t memory[64] = {0};
        ddvm_arm32 cpu;
        assert(ddvm_arm32_init(&cpu, memory, sizeof(memory)));
        ddvm_arm32_reset(&cpu, 0u);
        put32(memory, 0u, 0xe1b00291u);
        assert(ddvm_arm32_step(&cpu));
        assert(cpu.r[15] == 4u);
        assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_UND);
    }
    {
        uint8_t memory[64] = {0};
        ddvm_arm32 cpu;
        assert(ddvm_arm32_init(&cpu, memory, sizeof(memory)));
        ddvm_arm32_reset(&cpu, 0u);
        put32(memory, 0u, 0xe1b00f11u);
        assert(ddvm_arm32_step(&cpu));
        assert(cpu.r[15] == 4u);
        assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_UND);
    }
}


static void test_mmu_helper_updates_cp15_fault_registers(void) {
    static uint8_t mem[0x10000];
    ddvm_arm32 cpu;
    ddvm_mmu mmu = {0};
    uint32_t pa = 0u;
    const uint32_t table = 0x4000u;
    const uint32_t va = 0x00512340u;
    const uint32_t l1 = table + ((va >> 20) * 4u);

    memset(mem, 0, sizeof(mem));
    assert(ddvm_arm32_init(&cpu, mem, sizeof(mem)));
    ddvm_arm32_reset(&cpu, 0x100u);
    mmu.enabled = true;
    mmu.ttbr0 = table;
    mmu.dacr = 1u;

    /* A missing section on instruction fetch updates IFSR/IFAR. */
    assert(!ddvm_mmu_access_cpu(&cpu, &mmu, &cpu.bus, va,
                                DDVM_MMU_FETCH, true, 0x100u, &pa));
    assert(cpu.r[15] == 0x0cu);
    assert(cpu.r[14] == va + 4u);
    assert(cpu.mmu_ifsr == 0x5u && cpu.mmu_ifar == va);
    assert(cpu.mmu_fault.kind == DDVM_MMU_FAULT_TRANSLATION);

    /* A data translation fault updates DFSR/DFAR without WnR. */
    ddvm_arm32_reset(&cpu, 0x200u);
    assert(!ddvm_mmu_access_cpu(&cpu, &mmu, &cpu.bus, va,
                                DDVM_MMU_READ, true, 0x200u, &pa));
    assert(cpu.r[15] == 0x10u && cpu.r[14] == 0x208u);
    assert(cpu.mmu_dfsr == 0x5u && cpu.mmu_dfar == va);

    /* A write fault sets DFSR.WnR and preserves the virtual fault address. */
    ddvm_arm32_reset(&cpu, 0x300u);
    assert(!ddvm_mmu_access_cpu(&cpu, &mmu, &cpu.bus, va,
                                DDVM_MMU_WRITE, true, 0x300u, &pa));
    assert(cpu.mmu_dfsr == (0x5u | (1u << 11)));
    assert(cpu.mmu_dfar == va);

    /* Successful translation leaves CP15 fault registers untouched. */
    put32(mem, l1, 0x00800000u | 2u | (3u << 10));
    cpu.mmu_dfsr = 0x123u;
    cpu.mmu_dfar = 0x456u;
    assert(ddvm_mmu_access_cpu(&cpu, &mmu, &cpu.bus, va,
                               DDVM_MMU_READ, true, 0x300u, &pa));
    assert(pa == (0x00800000u | (va & 0xfffffu)));
    assert(cpu.mmu_dfsr == 0x123u && cpu.mmu_dfar == 0x456u);
}


static void test_vb1_reset_and_exception_profile(void) {
    uint8_t memory[512] = {0};
    ddvm_arm32 cpu;
    assert(ddvm_arm32_init(&cpu, memory, sizeof(memory)));

    /* VB1 reset is separate from the legacy payload reset. */
    cpu.mmu_enabled = true;
    cpu.mmu_sctlr = DDVM_ARM32_SCTLR_M | DDVM_ARM32_SCTLR_A;
    cpu.mmu_ttbr0 = 0x12345000u;
    cpu.mmu_ttbr1 = 0x23456000u;
    cpu.mmu_ttbcr = 3u;
    cpu.mmu_dacr = 0xffffffffu;
    ddvm_arm32_reset_vb1(&cpu);
    assert(cpu.r[15] == 0u);
    assert(cpu.cpsr == (DDVM_ARM32_MODE_SVC | DDVM_ARM32_I | DDVM_ARM32_F));
    assert((cpu.cpsr & DDVM_ARM32_T) == 0u);
    assert(!cpu.mmu_enabled && cpu.mmu_sctlr == 0u);
    assert(cpu.mmu_ttbr0 == 0u && cpu.mmu_ttbr1 == 0u);
    assert(cpu.mmu_ttbcr == 0u && cpu.mmu_dacr == 0u);
    assert(!cpu.irq_pending && !cpu.fiq_pending);
    assert(cpu.exception_vector_base == 0u);

    /* Vector base is 32-byte aligned and leaves room for all A32 vectors. */
    assert(ddvm_arm32_set_vector_base(&cpu, 0x100u));
    assert(!ddvm_arm32_set_vector_base(&cpu, 0x104u));
    assert(!ddvm_arm32_set_vector_base(&cpu, UINT32_MAX - 0x1bu));
    assert(cpu.exception_vector_base == 0x100u);

    /* Undefined exception uses VB1 vector base + architectural offset. */
    cpu.r[15] = 0x200u;
    assert(ddvm_arm32_raise_undefined(&cpu, 0x200u));
    assert(cpu.r[15] == 0x104u);
    assert(cpu.r[14] == 0x204u);
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_UND);
    assert(cpu.spsr[5] == (DDVM_ARM32_MODE_SVC | DDVM_ARM32_I | DDVM_ARM32_F));
    assert((cpu.cpsr & DDVM_ARM32_I) != 0u);
    assert((cpu.cpsr & DDVM_ARM32_T) == 0u);
    assert(ddvm_arm32_exception_return(&cpu, 0x300u));
    assert(cpu.r[15] == 0x300u);
    assert(cpu.cpsr == (DDVM_ARM32_MODE_SVC | DDVM_ARM32_I | DDVM_ARM32_F));

    /* VB1 reset masks both asynchronous interrupt classes. */
    ddvm_arm32_reset_vb1(&cpu);
    cpu.r[15] = 0x40u;
    assert(!ddvm_arm32_raise_irq(&cpu));
    assert(!ddvm_arm32_raise_fiq(&cpu));

    /* IRQ enters IRQ mode, sets I, and uses vector base + 0x18. */
    assert(ddvm_arm32_set_vector_base(&cpu, 0x100u));
    cpu.cpsr &= ~DDVM_ARM32_I;
    assert(ddvm_arm32_raise_irq(&cpu));
    assert(cpu.r[15] == 0x118u && cpu.r[14] == 0x44u);
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_IRQ);
    assert((cpu.cpsr & DDVM_ARM32_I) != 0u);
    assert((cpu.cpsr & DDVM_ARM32_F) != 0u);

    /* FIQ has its own bank/vector and masks both IRQ and FIQ on entry. */
    ddvm_arm32_reset_vb1(&cpu);
    assert(ddvm_arm32_set_vector_base(&cpu, 0x100u));
    cpu.r[15] = 0x80u;
    cpu.cpsr &= ~(DDVM_ARM32_I | DDVM_ARM32_F);
    assert(ddvm_arm32_raise_fiq(&cpu));
    assert(cpu.r[15] == 0x11cu && cpu.r[14] == 0x84u);
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_FIQ);
    assert((cpu.cpsr & (DDVM_ARM32_I | DDVM_ARM32_F)) ==
           (DDVM_ARM32_I | DDVM_ARM32_F));
    assert(ddvm_arm32_exception_return(&cpu, 0x90u));
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_SVC);
    assert((cpu.cpsr & (DDVM_ARM32_I | DDVM_ARM32_F)) == 0u);

    /* FIQ is prioritized over IRQ when both lines are pending and unmasked. */
    ddvm_arm32_reset_vb1(&cpu);
    assert(ddvm_arm32_set_vector_base(&cpu, 0x100u));
    put32(memory, 0u, 0xe1a00000u); /* NOP: MOV r0,r0 */
    cpu.cpsr &= ~(DDVM_ARM32_I | DDVM_ARM32_F);
    ddvm_arm32_set_irq_line(&cpu, true);
    ddvm_arm32_set_fiq_line(&cpu, true);
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[15] == 0x11cu);
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_FIQ);

    /* Exception return must not restore the unsupported Thumb state. */
    ddvm_arm32_reset_vb1(&cpu);
    cpu.spsr[3] = DDVM_ARM32_MODE_SVC | DDVM_ARM32_T;
    assert(!ddvm_arm32_exception_return(&cpu, 0x100u));

    /* Existing legacy reset semantics remain unchanged. */
    ddvm_arm32_reset(&cpu, 0x24u);
    assert(cpu.r[15] == 0x24u);
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_USR);
    assert(!cpu.fiq_pending && cpu.exception_vector_base == 0u);
}


static void test_adc_sbc_rsc_instructions(void) {
    uint8_t memory[64] = {0};
    ddvm_arm32 cpu;
    assert(ddvm_arm32_init(&cpu, memory, sizeof(memory)));

    /* ADCS r2,r0,r1: signed overflow at INT32_MAX + carry-in. */
    ddvm_arm32_reset(&cpu, 0u);
    put32(memory, 0u, 0xe0b02001u);
    cpu.r[0] = 0x7fffffffu; cpu.r[1] = 0u;
    cpu.cpsr |= DDVM_ARM32_C;
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[2] == 0x80000000u);
    assert((cpu.cpsr & (DDVM_ARM32_N | DDVM_ARM32_V | DDVM_ARM32_C)) ==
           (DDVM_ARM32_N | DDVM_ARM32_V));

    /* ADCS carry-out and zero result at 0xffffffff + 1. */
    ddvm_arm32_reset(&cpu, 0u);
    put32(memory, 0u, 0xe0b02001u);
    cpu.r[0] = UINT32_MAX; cpu.r[1] = 0u;
    cpu.cpsr |= DDVM_ARM32_C;
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[2] == 0u);
    assert((cpu.cpsr & (DDVM_ARM32_Z | DDVM_ARM32_C)) ==
           (DDVM_ARM32_Z | DDVM_ARM32_C));

    /* SBCS r2,r0,r1: 5 - 3 - 1 = 1, no borrow. */
    ddvm_arm32_reset(&cpu, 0u);
    put32(memory, 0u, 0xe0d02001u);
    cpu.r[0] = 5u; cpu.r[1] = 3u;
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[2] == 1u);
    assert((cpu.cpsr & DDVM_ARM32_C) != 0u);

    /* SBCS with C=1: 5 - 3 = 2. */
    ddvm_arm32_reset(&cpu, 0u);
    put32(memory, 0u, 0xe0d02001u);
    cpu.r[0] = 5u; cpu.r[1] = 3u;
    cpu.cpsr |= DDVM_ARM32_C;
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[2] == 2u);

    /* RSCS r2,r0,r1: 3 - 5 - 1 = -3, borrow set. */
    ddvm_arm32_reset(&cpu, 0u);
    put32(memory, 0u, 0xe0f02001u);
    cpu.r[0] = 5u; cpu.r[1] = 3u;
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[2] == UINT32_C(0xfffffffd));
    assert((cpu.cpsr & (DDVM_ARM32_N | DDVM_ARM32_C)) == DDVM_ARM32_N);

    /* RSC with carry-in: 3 - 5 = -2. */
    ddvm_arm32_reset(&cpu, 0u);
    put32(memory, 0u, 0xe0f02001u);
    cpu.r[0] = 5u; cpu.r[1] = 3u;
    cpu.cpsr |= DDVM_ARM32_C;
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[2] == UINT32_C(0xfffffffe));
    assert((cpu.cpsr & DDVM_ARM32_N) != 0u);
}

static void test_put16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
}
static void test_put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static void make_firmware_boot_ext2(uint8_t *fs) {
    memset(fs, 0, 64u * 1024u);
    uint8_t *sb = fs + 1024u, *gd = fs + 2048u;
    test_put32(sb, 16u); test_put32(sb + 4u, 64u);
    test_put32(sb + 12u, 56u); test_put32(sb + 16u, 6u);
    test_put32(sb + 20u, 1u); test_put32(sb + 32u, 63u);
    test_put32(sb + 36u, 63u); test_put32(sb + 40u, 16u);
    test_put16(sb + 56u, DDVM_EXT2_SUPER_MAGIC);
    test_put16(sb + 58u, 1u); test_put16(sb + 60u, 1u);
    test_put32(sb + 76u, 1u); test_put32(sb + 84u, 11u);
    test_put16(sb + 88u, 128u); test_put32(sb + 96u, 2u);
    test_put32(gd, 3u); test_put32(gd + 4u, 4u);
    test_put32(gd + 8u, 5u); test_put16(gd + 12u, 56u);
    test_put16(gd + 14u, 6u); test_put16(gd + 16u, 1u);
    for (uint32_t block = 1u; block <= 7u; ++block) {
        uint32_t bit = block - 1u;
        fs[3u * 1024u + bit / 8u] |= (uint8_t)(1u << (bit % 8u));
    }
    for (uint32_t bit = 63u; bit < 8192u; ++bit)
        fs[3u * 1024u + bit / 8u] |= (uint8_t)(1u << (bit % 8u));
    for (uint32_t bit = 0u; bit < 10u; ++bit)
        fs[4u * 1024u + bit / 8u] |= (uint8_t)(1u << (bit % 8u));
    for (uint32_t bit = 16u; bit < 8192u; ++bit)
        fs[4u * 1024u + bit / 8u] |= (uint8_t)(1u << (bit % 8u));
    uint8_t *root = fs + 5u * 1024u + 128u;
    test_put16(root, 0x41edu); test_put32(root + 4u, 1024u);
    test_put16(root + 26u, 2u); test_put32(root + 28u, 2u);
    test_put32(root + 40u, 7u);
    uint8_t *dir = fs + 7u * 1024u;
    test_put32(dir, 2u); test_put16(dir + 4u, 12u);
    dir[6] = 1u; dir[7] = 2u; dir[8] = '.';
    test_put32(dir + 12u, 2u); test_put16(dir + 16u, 1012u);
    dir[18] = 2u; dir[19] = 2u; dir[20] = '.'; dir[21] = '.';
}
static void test_firmware_boot_image_handoff(void) {
    enum { DISK_SECTORS = 256u, PARTITION_START = 16u,
           PARTITION_SECTORS = 128u, FS_BYTES = 64u * 1024u };
    uint8_t *disk = (uint8_t *)calloc(DISK_SECTORS, 512u);
    uint8_t *ram = (uint8_t *)calloc(1u, DDVM_MACHINE_VB1_RAM_SIZE);
    uint8_t *exec_ram = (uint8_t *)calloc(1u, DDVM_MACHINE_EXEC_RAM_SIZE);
    uint8_t fs[FS_BYTES];
    static const uint8_t firmware_code[12] = {
        0x42u, 0x40u, 0xa0u, 0xe3u, /* MOV r4, #0x42 */
        0x0cu, 0x00u, 0x00u, 0xefu, /* SVC #12: BIN UART elf command */
        0x55u, 0x50u, 0xa0u, 0xe3u  /* MOV r5, #0x55 after return */
    };
    uint8_t kernel_elf[88] = {0};
    assert(disk && ram && exec_ram);
    kernel_elf[0] = 0x7fu; kernel_elf[1] = 'E';
    kernel_elf[2] = 'L'; kernel_elf[3] = 'F';
    kernel_elf[4] = 1u; kernel_elf[5] = 1u; kernel_elf[6] = 1u;
    test_put16(kernel_elf + 16u, 2u);
    test_put16(kernel_elf + 18u, 40u);
    test_put32(kernel_elf + 20u, 1u);
    test_put32(kernel_elf + 24u, DDVM_MACHINE_EXEC_RAM_BASE);
    test_put32(kernel_elf + 28u, 52u);
    test_put16(kernel_elf + 40u, 52u);
    test_put16(kernel_elf + 42u, 32u);
    test_put16(kernel_elf + 44u, 1u);
    test_put32(kernel_elf + 52u, 1u);
    test_put32(kernel_elf + 56u, 84u);
    test_put32(kernel_elf + 60u, DDVM_MACHINE_EXEC_RAM_BASE);
    test_put32(kernel_elf + 64u, DDVM_MACHINE_EXEC_RAM_BASE);
    test_put32(kernel_elf + 68u, 4u);
    test_put32(kernel_elf + 72u, 4u);
    test_put32(kernel_elf + 76u, 5u);
    test_put32(kernel_elf + 80u, 4u);
    test_put32(kernel_elf + 84u, UINT32_C(0xef00000e)); /* SVC #14: return */
    make_firmware_boot_ext2(fs);
    ddvm_block_device device;
    assert(ddvm_block_device_init(&device, fs, sizeof(fs)));
    ddvm_ext2_fs ext2;
    assert(ddvm_ext2_mount(&ext2, &device));
    assert(ddvm_ext2_create_file(&ext2, "/", "DroidDiag.bin", 0755u,
                                 firmware_code, sizeof(firmware_code), NULL));
    assert(ddvm_ext2_create_file(&ext2, "/", "kernel.elf", 0644u,
                                 kernel_elf, sizeof(kernel_elf), NULL));
    memcpy(disk + (size_t)PARTITION_START * 512u, fs, sizeof(fs));
    disk[510] = 0x55u; disk[511] = 0xaau;
    disk[450] = 0x83u;
    test_put32(disk + 454u, PARTITION_START);
    test_put32(disk + 458u, PARTITION_SECTORS);

    ddvm_machine_config config;
    assert(ddvm_machine_config_init_vb1(&config, ram,
        DDVM_MACHINE_VB1_RAM_SIZE));
    config.block_storage = disk;
    config.block_storage_size = DISK_SECTORS * 512u;
    config.exec_ram = exec_ram;
    config.exec_ram_size = DDVM_MACHINE_EXEC_RAM_SIZE;
    config.exec_ram_base = DDVM_MACHINE_EXEC_RAM_BASE;
    ddvm_machine machine;
    assert(ddvm_machine_init(&machine, &config, DDVM_MACHINE_VB1_RESET_ENTRY));
    assert(ddvm_machine_step(&machine)); /* POST, discovery, full BIN load, ROM branch */
    assert(machine.firmware.boot_device_status == DDVM_FIRMWARE_BOOT_DEVICE_READY);
    assert(machine.firmware.boot_image_loaded);
    assert(machine.image_load_address == DDVM_MACHINE_VB1_BOOT_IMAGE_LOAD_ADDRESS);
    assert(machine.image_size == sizeof(firmware_code));
    assert(ram[0] == firmware_code[0] && ram[3] == firmware_code[3]);
    assert(ddvm_machine_step(&machine)); /* ROM establishes SP */
    assert(ddvm_machine_step(&machine)); /* ROM loads firmware entry */
    assert(ddvm_machine_step(&machine)); /* ROM branches to BIN entry */
    assert(machine.firmware.status == DDVM_FIRMWARE_HANDED_OFF);
    assert(machine.cpu.r[15] == DDVM_MACHINE_VB1_BOOT_IMAGE_LOAD_ADDRESS);
    assert((machine.cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_USR);
    assert(machine.cpu.r[13] == DDVM_MACHINE_VB1_FIRMWARE_STACK_TOP);
    assert(ddvm_machine_step(&machine)); /* BIN: MOV r4, #0x42 */
    assert(machine.cpu.r[4] == 0x42u);
    assert(ddvm_machine_step(&machine)); /* BIN SVC #12 loads /kernel.elf */
    assert(machine.exec_program_active);
    assert(machine.caller_context_depth == 1u);
    assert(machine.cpu.r[15] == DDVM_MACHINE_EXEC_RAM_BASE);
    assert((machine.cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_USR);
    assert(ddvm_machine_step(&machine)); /* ELF SVC #14 returns to saved BIN */
    assert(!machine.exec_program_active);
    assert(machine.caller_context_depth == 0u);
    assert(machine.cpu.r[15] == DDVM_MACHINE_VB1_BOOT_IMAGE_LOAD_ADDRESS + 8u);
    assert((machine.cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_USR);
    assert(ddvm_machine_step(&machine)); /* BIN resumes after elf command */
    assert(machine.cpu.r[5] == 0x55u);
    free(exec_ram);
    free(ram);
    free(disk);
}

static void test_firmware_boot_device_discovery(void) {
    uint8_t *ram = (uint8_t *)malloc(DDVM_MACHINE_VB1_RAM_SIZE);
    assert(ram != NULL);
    ddvm_machine_config config;
    assert(ddvm_machine_config_init_vb1(&config, ram,
        DDVM_MACHINE_VB1_RAM_SIZE));
    ddvm_machine machine;
    assert(ddvm_machine_init(&machine, &config,
        DDVM_MACHINE_VB1_RESET_ENTRY));
    ddvm_firmware_diagnostics diagnostics;
    assert(machine.firmware.boot_device_status ==
           DDVM_FIRMWARE_BOOT_DEVICE_NOT_SCANNED);
    assert(ddvm_machine_firmware_discover_boot_device(&machine));
    assert(machine.firmware.boot_device_status ==
           DDVM_FIRMWARE_BOOT_DEVICE_NONE);
    ram[0] = 0x5au;
    assert(!ddvm_machine_firmware_load_boot_image(&machine));
    assert(ram[0] == 0x5au);
    assert(machine.firmware.boot_target == DDVM_FIRMWARE_BOOT_TARGET_SETUP);
    assert(machine.firmware.boot_partition_scheme ==
           DDVM_FIRMWARE_BOOT_PARTITION_NONE);
    assert(ddvm_machine_firmware_get_diagnostics(&machine, &diagnostics));
    assert(diagnostics.boot_device_status ==
           DDVM_FIRMWARE_BOOT_DEVICE_NONE);
    assert(diagnostics.boot_target == DDVM_FIRMWARE_BOOT_TARGET_SETUP);
    ddvm_machine_reset(&machine);
    assert(machine.firmware.boot_device_status ==
           DDVM_FIRMWARE_BOOT_DEVICE_NOT_SCANNED);
    free(ram);

    uint8_t invalid_media[4u * DDVM_BLOCK_SECTOR_SIZE] = {0};
    invalid_media[510] = 0x55u;
    invalid_media[511] = 0xaau;
    ram = (uint8_t *)malloc(DDVM_MACHINE_VB1_RAM_SIZE);
    assert(ram != NULL);
    assert(ddvm_machine_config_init_vb1(&config, ram,
        DDVM_MACHINE_VB1_RAM_SIZE));
    config.block_storage = invalid_media;
    config.block_storage_size = sizeof(invalid_media);
    assert(ddvm_machine_init(&machine, &config,
        DDVM_MACHINE_VB1_RESET_ENTRY));
    assert(ddvm_machine_firmware_discover_boot_device(&machine));
    assert(machine.firmware.boot_device_status ==
           DDVM_FIRMWARE_BOOT_DEVICE_INVALID);
    assert(machine.firmware.boot_target == DDVM_FIRMWARE_BOOT_TARGET_SETUP);
    ram[0] = 0xa5u;
    assert(!ddvm_machine_firmware_load_boot_image(&machine));
    assert(ram[0] == 0xa5u);
    assert(machine.firmware.boot_partition_scheme ==
           DDVM_FIRMWARE_BOOT_PARTITION_NONE);
    assert(ddvm_machine_firmware_get_diagnostics(&machine, &diagnostics));
    assert(diagnostics.boot_device_status ==
           DDVM_FIRMWARE_BOOT_DEVICE_INVALID);
    free(ram);
}

static char post_log[4096];
static size_t post_log_length;

static bool test_firmware_post_uart_tx(void *context, uint8_t value) {
    size_t *length = (size_t *)context;
    if (!length || *length + 1u >= sizeof(post_log)) return false;
    post_log[(*length)++] = (char)value;
    post_log[*length] = '\0';
    return true;
}

static void test_vb1_canonical_board_profile(void) {
    uint8_t *ram = (uint8_t *)malloc(DDVM_MACHINE_VB1_RAM_SIZE);
    assert(ram != NULL);
    memset(ram, 0, 4u);
    ddvm_machine_config config;
    assert(!ddvm_machine_config_init_vb1(&config, ram,
        DDVM_MACHINE_VB1_RAM_SIZE - 1u));
    assert(ddvm_machine_config_init_vb1(&config, ram,
        DDVM_MACHINE_VB1_RAM_SIZE));
    post_log_length = 0u;
    post_log[0] = '\0';
    config.uart_tx_context = &post_log_length;
    config.uart_tx = test_firmware_post_uart_tx;
    assert(config.ram_base == UINT32_C(0x40000000));
    assert(config.ram_size == UINT32_C(0x10000000));
    assert(DDVM_MACHINE_VB1_BOOT_IMAGE_LOAD_ADDRESS ==
           DDVM_MACHINE_VB1_RAM_BASE);
    assert(DDVM_MACHINE_VB1_BOOT_IMAGE_ENTRY_OFFSET == 0u);
    assert(DDVM_MACHINE_VB1_BOOT_IMAGE_MAX_SIZE ==
           DDVM_MACHINE_VB1_RAM_SIZE - DDVM_MACHINE_EXEC_STACK_SIZE);
    assert((uint64_t)DDVM_MACHINE_VB1_BOOT_IMAGE_LOAD_ADDRESS +
           DDVM_MACHINE_VB1_BOOT_IMAGE_MAX_SIZE ==
           (uint64_t)DDVM_MACHINE_VB1_FIRMWARE_STACK_TOP -
           DDVM_MACHINE_EXEC_STACK_SIZE);
    assert(config.timer_base == UINT32_C(0x10000000));
    assert(config.irqc_base == UINT32_C(0x10000100));
    assert(config.uart_base == UINT32_C(0x10000200));

    ddvm_machine machine;
    assert(ddvm_machine_init(&machine, &config, DDVM_MACHINE_VB1_RESET_ENTRY));
    assert(machine.cpu.r[15] == DDVM_MACHINE_VB1_RESET_ENTRY);
    assert(machine.cpu.cpsr == (DDVM_ARM32_MODE_SVC | DDVM_ARM32_I | DDVM_ARM32_F));
    assert(machine.firmware.status == DDVM_FIRMWARE_RESET);
    assert(machine.firmware.failure == DDVM_FIRMWARE_FAILURE_NONE);
    assert(machine.firmware.boot_attempts == 1u);
    assert(machine.cpu.r[13] == 0u);
    ddvm_firmware_board_info board_info;
    ddvm_firmware_diagnostics diagnostics;
    assert(ddvm_machine_firmware_get_board_info(&machine, &board_info));
    assert(board_info.ram_base == DDVM_MACHINE_VB1_RAM_BASE);
    assert(board_info.ram_size == DDVM_MACHINE_VB1_RAM_SIZE);
    assert(board_info.reset_entry == DDVM_MACHINE_VB1_RESET_ENTRY);
    assert(board_info.uart_base == DDVM_MACHINE_VB1_PL011_BASE);
    assert(board_info.gicd_base == DDVM_MACHINE_VB1_GICD_BASE);
    assert(board_info.gicc_base == DDVM_MACHINE_VB1_GICC_BASE);
    bool ram_found = false, gicd_found = false, gicc_found = false;
    bool pl011_found = false, compat_timer_found = false;
    bool compat_irqc_found = false, compat_uart_found = false;
    for (size_t i = 0; i < machine.cpu.bus.region_count; ++i) {
        const ddvm_memory_region *region = &machine.cpu.bus.regions[i];
        if (region->base == DDVM_MACHINE_VB1_RAM_BASE &&
            region->size == DDVM_MACHINE_VB1_RAM_SIZE && region->ram)
            ram_found = true;
        if (region->base == DDVM_MACHINE_VB1_GICD_BASE && !region->ram)
            gicd_found = true;
        if (region->base == DDVM_MACHINE_VB1_GICC_BASE && !region->ram)
            gicc_found = true;
        if (region->base == DDVM_MACHINE_VB1_PL011_BASE && !region->ram)
            pl011_found = true;
        if (region->base == DDVM_MACHINE_VB1_COMPAT_TIMER_BASE && !region->ram)
            compat_timer_found = true;
        if (region->base == DDVM_MACHINE_VB1_COMPAT_IRQC_BASE && !region->ram)
            compat_irqc_found = true;
        if (region->base == DDVM_MACHINE_VB1_COMPAT_UART_BASE && !region->ram)
            compat_uart_found = true;
    }
    bool firmware_found = false;
    for (size_t i = 0; i < machine.cpu.bus.region_count; ++i) {
        const ddvm_memory_region *region = &machine.cpu.bus.regions[i];
        if (region->base == DDVM_MACHINE_VB1_FIRMWARE_BASE &&
            region->size == DDVM_MACHINE_VB1_FIRMWARE_SIZE && region->ram &&
            (region->permissions & DDVM_MEM_WRITE) == 0u &&
            (region->permissions & DDVM_MEM_EXEC) != 0u)
            firmware_found = true;
    }
    assert(ram_found && gicd_found && gicc_found && pl011_found && firmware_found);
    assert(compat_timer_found && compat_irqc_found && compat_uart_found);
    uint32_t rom_word = 0u;
    assert(ddvm_bus_read(&machine.cpu.bus, 0u, 4u, DDVM_ACCESS_READ, &rom_word));
    assert(rom_word == UINT32_C(0xea000006));
    assert(!ddvm_bus_write(&machine.cpu.bus, 0u, 4u, 0u));
    assert(ddvm_machine_step(&machine)); /* POST, then reset vector branch */
    assert(machine.firmware.post_status == DDVM_FIRMWARE_POST_PASSED);
    assert(machine.firmware.post_checks == DDVM_FIRMWARE_POST_ALL);
    assert(machine.firmware.post_failure == DDVM_FIRMWARE_POST_FAILURE_NONE);
    assert(ddvm_machine_firmware_get_diagnostics(&machine, &diagnostics));
    assert(diagnostics.post_status == DDVM_FIRMWARE_POST_PASSED);
    assert(diagnostics.post_failure == DDVM_FIRMWARE_POST_FAILURE_NONE);
    assert(diagnostics.post_checks == DDVM_FIRMWARE_POST_ALL);
    assert(diagnostics.boot_attempts == 1u);
    assert(strstr(post_log, "DDVM BIOS: POST START") != NULL);
    assert(strstr(post_log, "DDVM BIOS: RAM PASS") != NULL);
    assert(strstr(post_log, "DDVM BIOS: ROM PASS") != NULL);
    assert(strstr(post_log, "DDVM BIOS: UART PASS") != NULL);
    assert(strstr(post_log, "DDVM BIOS: GICv2 PASS") != NULL);
    assert(strstr(post_log, "DDVM BIOS: GENERIC TIMER PASS") != NULL);
    assert(strstr(post_log, "DDVM BIOS: POST PASS") != NULL);
    assert(machine.gicv2.distributor_enabled);
    assert(machine.gicv2.cpu_interface_enabled);
    assert(machine.firmware.status == DDVM_FIRMWARE_EXECUTING);
    assert(ddvm_machine_step(&machine)); /* establish stack */
    assert(ddvm_machine_step(&machine)); /* load RAM handoff */
    assert(ddvm_machine_step(&machine)); /* branch to RAM */
    assert(machine.cpu.r[13] == DDVM_MACHINE_VB1_FIRMWARE_STACK_TOP);
    assert(machine.cpu.r[15] == DDVM_MACHINE_VB1_FIRMWARE_RAM_ENTRY);
    assert(machine.firmware.status == DDVM_FIRMWARE_HANDED_OFF);
    assert(ddvm_machine_firmware_report_failure(
        &machine, DDVM_FIRMWARE_FAILURE_REPORTED) == false);
    ddvm_machine_reset(&machine);
    assert(machine.cpu.r[15] == DDVM_MACHINE_VB1_RESET_ENTRY);
    assert(machine.cpu.r[13] == 0u);
    assert(machine.firmware.status == DDVM_FIRMWARE_RESET);
    assert(machine.firmware.failure == DDVM_FIRMWARE_FAILURE_NONE);
    assert(machine.firmware.boot_attempts == 2u);
    assert(ddvm_machine_firmware_report_failure(
        &machine, DDVM_FIRMWARE_FAILURE_REPORTED));
    assert(machine.firmware.status == DDVM_FIRMWARE_FAILED);
    assert(machine.firmware.failure == DDVM_FIRMWARE_FAILURE_REPORTED);
    assert(!machine.running && machine.cpu.halted);
    assert(!ddvm_machine_firmware_report_failure(
        &machine, DDVM_FIRMWARE_FAILURE_REPORTED));
    ddvm_machine_reset(&machine);
    assert(machine.firmware.status == DDVM_FIRMWARE_RESET);
    assert(machine.firmware.boot_attempts == 3u);
    assert(ddvm_machine_step(&machine)); /* enter firmware execution */
    machine.cpu.r[15] = UINT32_C(0x00000004);
    assert(ddvm_machine_step(&machine)); /* unhandled exception vector */
    assert(machine.firmware.status == DDVM_FIRMWARE_FAILED);
    assert(machine.firmware.failure ==
           DDVM_FIRMWARE_FAILURE_UNHANDLED_EXCEPTION);
    assert(!machine.running);
    ddvm_machine_reset(&machine);
    assert(machine.firmware.boot_attempts == 4u);
    machine.cpu.r[15] = UINT32_C(0x00000040);
    assert(!ddvm_machine_step(&machine)); /* reject an invalid reset PC */
    assert(machine.firmware.status == DDVM_FIRMWARE_FAILED);
    assert(machine.firmware.failure == DDVM_FIRMWARE_FAILURE_INVALID_HANDOFF);
    ddvm_machine_reset(&machine);
    assert(machine.firmware.status == DDVM_FIRMWARE_RESET);
    assert(machine.firmware.boot_attempts == 5u);
    assert(!ddvm_machine_firmware_report_failure(
        &machine, (ddvm_firmware_failure)99));
    uint32_t value = 0u;
    assert(!ddvm_bus_read(&machine.cpu.bus, UINT32_C(0x0a000000),
                          4u, DDVM_ACCESS_READ, &value));

    /* A broken architectural timer profile must stop POST before handoff. */
    machine.cpu.generic_timer_frequency = 0u;
    assert(!ddvm_machine_step(&machine));
    assert(machine.firmware.post_status == DDVM_FIRMWARE_POST_FAILED);
    assert(machine.firmware.post_failure == DDVM_FIRMWARE_POST_FAILURE_TIMER);
    assert(ddvm_machine_firmware_get_diagnostics(&machine, &diagnostics));
    assert(diagnostics.post_status == DDVM_FIRMWARE_POST_FAILED);
    assert(diagnostics.post_failure == DDVM_FIRMWARE_POST_FAILURE_TIMER);
    assert(strstr(post_log, "DDVM BIOS: POST FAIL: GENERIC TIMER") != NULL);
    assert(machine.firmware.status == DDVM_FIRMWARE_FAILED);
    ddvm_machine_reset(&machine);
    assert(machine.firmware.post_status == DDVM_FIRMWARE_POST_NOT_RUN);
    assert(machine.firmware.post_checks == 0u);

    /* Generic machine configurations must reject RAM over reserved MMIO. */
    uint8_t overlap_ram[64] = {0};
    ddvm_machine_config overlap_config = {
        .ram = overlap_ram, .ram_size = sizeof(overlap_ram),
        .ram_base = DDVM_MACHINE_GICD_BASE,
        .timer_base = DDVM_MACHINE_VB1_COMPAT_TIMER_BASE,
        .irqc_base = DDVM_MACHINE_VB1_COMPAT_IRQC_BASE,
        .uart_base = DDVM_MACHINE_VB1_COMPAT_UART_BASE,
        .timer_irq = 4u, .uart_irq = 5u
    };
    assert(!ddvm_machine_init(&machine, &overlap_config,
                              overlap_config.ram_base));
    overlap_config.ram_base = DDVM_MACHINE_VB1_PL011_BASE;
    assert(!ddvm_machine_init(&machine, &overlap_config,
                              overlap_config.ram_base));
    free(ram);
}

int main(void) {
    uint8_t memory[4096];
    memset(memory, 0, sizeof(memory));

    /* Arithmetic, scalar memory, condition evaluation, MUL/MLA,
       STMIA writeback, LDMIA writeback, then SWI. */
    const uint32_t program[] = {
        0xe3a00007u, /* MOV r0,#7 */
        0xe2801005u, /* ADD r1,r0,#5 */
        0xe2512002u, /* SUBS r2,r1,#2 */
        0xe5832000u, /* STR r2,[r3] */
        0xe5934000u, /* LDR r4,[r3] */
        0xe354000au, /* CMP r4,#10 */
        0x1a000000u, /* BNE (not taken) */
        0xe3a00006u, /* MOV r0,#6 */
        0xe3a01007u, /* MOV r1,#7 */
        0xe0020190u, /* MUL r2,r0,r1 */
        0xe0232190u, /* MLA r3,r0,r1,r2 */
        0xe8a5000fu, /* STMIA r5!,{r0-r3} */
        0xe8b60f00u, /* LDMIA r6!,{r8-r11} */
        0xef000000u  /* SWI */
    };
    for (unsigned i = 0; i < sizeof(program) / sizeof(program[0]); ++i)
        put32(memory, i * 4u, program[i]);

    ddvm_arm32 cpu;
    assert(ddvm_arm32_init(&cpu, memory, sizeof(memory)));
    ddvm_arm32_reset(&cpu, 0);
    cpu.r[3] = 1024;
    cpu.r[5] = 1200;
    cpu.r[6] = 1200;

    for (unsigned i = 0; i < 14u; ++i) assert(ddvm_arm32_step(&cpu));

    assert(cpu.r[0] == 6 && cpu.r[1] == 7);
    assert(cpu.r[2] == 42 && cpu.r[3] == 84);
    assert(cpu.r[4] == 10);
    assert(cpu.r[8] == 6 && cpu.r[9] == 7);
    assert(cpu.r[10] == 42 && cpu.r[11] == 84);
    assert(cpu.r[5] == 1216 && cpu.r[6] == 1216);
    assert(cpu.r[15] == 8 && cpu.instructions == 14);
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_SVC);
    assert(cpu.r[14] == 56);
    assert((cpu.spsr[3] & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_USR);
    assert((cpu.spsr[3] & DDVM_ARM32_Z) != 0);
    put32(memory, 8, 0xe1b0f00eu); /* MOVS pc,lr */
    assert(ddvm_arm32_step(&cpu));
    assert(cpu.r[15] == 56);
    assert((cpu.cpsr & DDVM_ARM32_MODE_MASK) == DDVM_ARM32_MODE_USR);
    assert(get32(memory, 1024) == 10);
    assert(get32(memory, 1200) == 6 && get32(memory, 1204) == 7);
    assert(get32(memory, 1208) == 42 && get32(memory, 1212) == 84);

    test_long_multiply_instructions();
    test_adc_sbc_rsc_instructions();
    test_count_leading_zeros();
    test_halfword_and_signed_load_store();
    test_branch_exchange();
    test_reverse_subtract();
    test_compare_negative();
    test_register_controlled_shifts();
    test_block_device_storage();
    test_pc_relative_literal_load();
    test_mode_banking_and_mrs_msr();
    test_cp15_system_control();
    test_vb1_cp15_profile();
    test_cp15_fault_register_integration();
    test_generic_timer_counter_and_virtual_channel();
    test_timer_irq_controller_and_cpu_delivery();
    test_uart_mmio_console_and_irq();
    test_machine_network_controller();
    test_machine_integration();
    test_vb1_canonical_board_profile();
    test_firmware_boot_device_discovery();
    test_firmware_boot_image_handoff();
    test_machine_realtime_generic_timer_clock();
    test_machine_guest_runtime_abi();
    test_machine_elf32_loader();
    test_machine_flat_image_loader();
    test_block_addressing();
    test_rejects_wrapped_block_range();
    test_exception_vectors_and_irq_masking();
    test_vb1_reset_and_exception_profile();
    test_memory_bus_regions_and_faults();
    test_cpu_bus_faults_enter_abort();
    test_sctlr_alignment_faults();
    test_unaligned_ram_bus_access();
    test_exclusive_word_accesses();
    test_exclusive_byte_half_double_accesses();
    test_sctlr_m_enables_mmu_for_block_transfers();
    test_mmu_ttbr_selection_and_n_alignment();
    test_mmu_ap_permission_matrix();
    test_mmu_ttbcr_all_n_boundaries();
    test_mmu_sections();
    test_mmu_small_pages();
    test_cpu_mmu_pipeline();
    test_mmu_abort_routing();
    test_mmu_helper_updates_cp15_fault_registers();

    puts("DDVM ARM32 core tests: PASS");
    return 0;
}
