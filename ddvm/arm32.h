#ifndef DDVM_ARM32_H
#define DDVM_ARM32_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DDVM_BUS_MAX_REGIONS 16u
#define DDVM_MEM_READ  UINT8_C(0x01)
#define DDVM_MEM_WRITE UINT8_C(0x02)
#define DDVM_MEM_EXEC  UINT8_C(0x04)

typedef enum {
    DDVM_ACCESS_FETCH = 0,
    DDVM_ACCESS_READ,
    DDVM_ACCESS_WRITE
} ddvm_access;

typedef enum {
    DDVM_FAULT_NONE = 0,
    DDVM_FAULT_UNMAPPED,
    DDVM_FAULT_PERMISSION,
    DDVM_FAULT_ALIGNMENT,
    DDVM_FAULT_DEVICE
} ddvm_fault_kind;

typedef struct {
    ddvm_fault_kind kind;
    ddvm_access access;
    uint32_t address;
    size_t size;
} ddvm_bus_fault;

typedef bool (*ddvm_mmio_read_fn)(void *context, uint32_t offset,
                                  unsigned width, uint32_t *value);
typedef bool (*ddvm_mmio_write_fn)(void *context, uint32_t offset,
                                   unsigned width, uint32_t value);

typedef struct {
    uint32_t base;
    uint32_t size;
    uint8_t permissions;
    uint8_t *ram;
    void *device_context;
    ddvm_mmio_read_fn device_read;
    ddvm_mmio_write_fn device_write;
} ddvm_memory_region;

typedef struct {
    ddvm_memory_region regions[DDVM_BUS_MAX_REGIONS];
    size_t region_count;
    ddvm_bus_fault fault;
    bool exclusive_valid;
    uint32_t exclusive_address;
    unsigned exclusive_width;
} ddvm_memory_bus;

bool ddvm_bus_init(ddvm_memory_bus *bus);
bool ddvm_bus_map_ram(ddvm_memory_bus *bus, uint32_t base, void *memory,
                      uint32_t size, uint8_t permissions);
bool ddvm_bus_map_mmio(ddvm_memory_bus *bus, uint32_t base, uint32_t size,
                       uint8_t permissions, void *context,
                       ddvm_mmio_read_fn read_fn,
                       ddvm_mmio_write_fn write_fn);
bool ddvm_bus_read(ddvm_memory_bus *bus, uint32_t address, unsigned width,
                   ddvm_access access, uint32_t *value);
bool ddvm_bus_write(ddvm_memory_bus *bus, uint32_t address, unsigned width,
                    uint32_t value);
/* Unaligned little-endian accesses are restricted to one contiguous RAM region. */
bool ddvm_bus_read_unaligned_ram(ddvm_memory_bus *bus, uint32_t address,
                                 unsigned width, uint32_t *value);
bool ddvm_bus_write_unaligned_ram(ddvm_memory_bus *bus, uint32_t address,
                                  unsigned width, uint32_t value);
bool ddvm_bus_load_exclusive(ddvm_memory_bus *bus, uint32_t address,
                             unsigned width, uint64_t *value);
bool ddvm_bus_store_exclusive(ddvm_memory_bus *bus, uint32_t address,
                              unsigned width, uint64_t value, bool *stored);

typedef struct {
    uint32_t r[16];
    uint32_t cpsr;
    uint32_t svc_immediate; /* Immediate decoded from the most recent SVC. */
    uint32_t spsr[6];
    uint32_t banked[6][7];
    ddvm_memory_bus bus;
    struct { uint32_t kind; uint32_t access; uint32_t virtual_address; uint32_t fsr; } mmu_fault;
    uint32_t mmu_dfsr, mmu_ifsr, mmu_dfar, mmu_ifar;
    bool mmu_enabled; /* Compatibility override for SCTLR.M. */
    uint32_t mmu_sctlr;
    uint32_t mmu_ttbr0;
    uint32_t mmu_ttbr1;
    uint32_t mmu_ttbcr;
    uint32_t mmu_dacr;
    /* ARM Generic Timer, deterministic 1 MHz VB1 counter. Virtual time is
       physical count minus CNTVOFF (fixed at zero in this profile). */
    uint64_t generic_timer_counter;
    uint64_t generic_timer_compare;
    uint64_t generic_timer_virtual_compare;
    uint32_t generic_timer_frequency;
    uint32_t generic_timer_control;
    uint32_t generic_timer_virtual_control;
    uint32_t generic_timer_kctl;
    bool halted;
    bool irq_pending;
    bool fiq_pending;
    uint32_t exception_vector_base;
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
#define DDVM_ARM32_T UINT32_C(0x00000020)
#define DDVM_ARM32_F UINT32_C(0x00000040)
#define DDVM_ARM32_I UINT32_C(0x00000080)

#define DDVM_ARM32_SCTLR_M UINT32_C(0x00000001)
#define DDVM_ARM32_SCTLR_A UINT32_C(0x00000002)
#define DDVM_ARM32_SCTLR_U UINT32_C(0x00400000)

bool ddvm_arm32_init(ddvm_arm32 *cpu, void *memory, size_t memory_size);
bool ddvm_arm32_step(ddvm_arm32 *cpu);
bool ddvm_arm32_exception_return(ddvm_arm32 *cpu, uint32_t target);
void ddvm_arm32_set_irq_line(ddvm_arm32 *cpu, bool asserted);
void ddvm_arm32_generic_timer_tick(ddvm_arm32 *cpu, uint32_t ticks);
bool ddvm_arm32_generic_timer_irq_asserted(const ddvm_arm32 *cpu);
bool ddvm_arm32_generic_timer_virtual_irq_asserted(const ddvm_arm32 *cpu);
void ddvm_arm32_set_fiq_line(ddvm_arm32 *cpu, bool asserted);
bool ddvm_arm32_set_vector_base(ddvm_arm32 *cpu, uint32_t base);
void ddvm_arm32_reset(ddvm_arm32 *cpu, uint32_t entry);
void ddvm_arm32_reset_vb1(ddvm_arm32 *cpu);

/* Exception injection uses architectural ARM-state return offsets. */
bool ddvm_arm32_raise_undefined(ddvm_arm32 *cpu, uint32_t instruction_address);
bool ddvm_arm32_raise_irq(ddvm_arm32 *cpu);
bool ddvm_arm32_raise_fiq(ddvm_arm32 *cpu);
bool ddvm_arm32_raise_prefetch_abort(ddvm_arm32 *cpu, uint32_t faulting_address);
bool ddvm_arm32_raise_data_abort(ddvm_arm32 *cpu, uint32_t faulting_address);

#endif
