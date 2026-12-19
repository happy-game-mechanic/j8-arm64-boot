#include "arm32.h"
#include "mmu.h"

#include <string.h>

static ddvm_memory_region *find_region(ddvm_memory_bus *bus,
                                       uint32_t address, unsigned width,
                                       ddvm_access access) {
    const uint8_t needed = access == DDVM_ACCESS_FETCH ? DDVM_MEM_EXEC :
                          access == DDVM_ACCESS_WRITE ? DDVM_MEM_WRITE :
                          DDVM_MEM_READ;
    for (size_t i = 0; i < bus->region_count; ++i) {
        ddvm_memory_region *region = &bus->regions[i];
        const uint64_t end = (uint64_t)address + width;
        const uint64_t region_end = (uint64_t)region->base + region->size;
        if (address >= region->base && end <= region_end) {
            if ((region->permissions & needed) != needed) {
                bus->fault = (ddvm_bus_fault){DDVM_FAULT_PERMISSION,
                    access, address, width};
                return NULL;
            }
            return region;
        }
    }
    bus->fault = (ddvm_bus_fault){DDVM_FAULT_UNMAPPED, access, address, width};
    return NULL;
}

bool ddvm_bus_init(ddvm_memory_bus *bus) {
    if (!bus) return false;
    memset(bus, 0, sizeof(*bus));
    return true;
}

static bool map_region(ddvm_memory_bus *bus, uint32_t base, uint32_t size,
                       uint8_t permissions, ddvm_memory_region region) {
    if (!bus || size == 0 || bus->region_count >= DDVM_BUS_MAX_REGIONS ||
        (uint64_t)base + size > UINT64_C(0x100000000) ||
        (permissions & ~(DDVM_MEM_READ | DDVM_MEM_WRITE | DDVM_MEM_EXEC)))
        return false;
    const uint64_t end = (uint64_t)base + size;
    for (size_t i = 0; i < bus->region_count; ++i) {
        const uint64_t other_start = bus->regions[i].base;
        const uint64_t other_end = other_start + bus->regions[i].size;
        if ((uint64_t)base < other_end && other_start < end) return false;
    }
    region.base = base;
    region.size = size;
    region.permissions = permissions;
    bus->regions[bus->region_count++] = region;
    return true;
}

bool ddvm_bus_map_ram(ddvm_memory_bus *bus, uint32_t base, void *memory,
                      uint32_t size, uint8_t permissions) {
    if (!memory) return false;
    ddvm_memory_region region = {0};
    region.ram = (uint8_t *)memory;
    return map_region(bus, base, size, permissions, region);
}

bool ddvm_bus_map_mmio(ddvm_memory_bus *bus, uint32_t base, uint32_t size,
                       uint8_t permissions, void *context,
                       ddvm_mmio_read_fn read_fn,
                       ddvm_mmio_write_fn write_fn) {
    if (!read_fn && !write_fn) return false;
    ddvm_memory_region region = {0};
    region.device_context = context;
    region.device_read = read_fn;
    region.device_write = write_fn;
    return map_region(bus, base, size, permissions, region);
}

bool ddvm_bus_read(ddvm_memory_bus *bus, uint32_t address, unsigned width,
                   ddvm_access access, uint32_t *value) {
    if (!bus || !value || (width != 1u && width != 2u && width != 4u))
        return false;
    if (width > 1u && (address & (width - 1u))) {
        bus->fault = (ddvm_bus_fault){DDVM_FAULT_ALIGNMENT, access,
                                      address, width};
        return false;
    }
    ddvm_memory_region *region = find_region(bus, address, width, access);
    if (!region) return false;
    const uint32_t offset = address - region->base;
    if (region->ram) {
        *value = region->ram[offset];
        if (width >= 2u) *value |= (uint32_t)region->ram[offset + 1u] << 8;
        if (width == 4u) {
            *value |= (uint32_t)region->ram[offset + 2u] << 16;
            *value |= (uint32_t)region->ram[offset + 3u] << 24;
        }
        return true;
    }
    if (!region->device_read ||
        !region->device_read(region->device_context, offset, width, value)) {
        bus->fault = (ddvm_bus_fault){DDVM_FAULT_DEVICE, access, address, width};
        return false;
    }
    return true;
}

static void invalidate_exclusive_on_write(ddvm_memory_bus *bus,
                                             uint32_t address,
                                             unsigned width) {
    if (!bus || !bus->exclusive_valid) return;
    const uint64_t write_end = (uint64_t)address + width;
    const uint64_t exclusive_end =
        (uint64_t)bus->exclusive_address + bus->exclusive_width;
    if ((uint64_t)address < exclusive_end &&
        (uint64_t)bus->exclusive_address < write_end)
        bus->exclusive_valid = false;
}

bool ddvm_bus_write(ddvm_memory_bus *bus, uint32_t address, unsigned width,
                    uint32_t value) {
    if (!bus || (width != 1u && width != 2u && width != 4u)) return false;
    if (width > 1u && (address & (width - 1u))) {
        bus->fault = (ddvm_bus_fault){DDVM_FAULT_ALIGNMENT, DDVM_ACCESS_WRITE,
                                      address, width};
        return false;
    }
    ddvm_memory_region *region = find_region(bus, address, width, DDVM_ACCESS_WRITE);
    if (!region) return false;
    const uint32_t offset = address - region->base;
    invalidate_exclusive_on_write(bus, address, width);
    if (region->ram) {
        region->ram[offset] = (uint8_t)value;
        if (width >= 2u) region->ram[offset + 1u] = (uint8_t)(value >> 8);
        if (width == 4u) {
            region->ram[offset + 2u] = (uint8_t)(value >> 16);
            region->ram[offset + 3u] = (uint8_t)(value >> 24);
        }
        return true;
    }
    if (!region->device_write ||
        !region->device_write(region->device_context, offset, width, value)) {
        bus->fault = (ddvm_bus_fault){DDVM_FAULT_DEVICE, DDVM_ACCESS_WRITE,
                                      address, width};
        return false;
    }
    return true;
}

bool ddvm_bus_read_unaligned_ram(ddvm_memory_bus *bus, uint32_t address,
                                 unsigned width, uint32_t *value) {
    if (!bus || !value || (width != 2u && width != 4u)) return false;
    ddvm_memory_region *region = find_region(bus, address, width, DDVM_ACCESS_READ);
    if (!region || !region->ram) {
        if (region) bus->fault = (ddvm_bus_fault){DDVM_FAULT_DEVICE,
            DDVM_ACCESS_READ, address, width};
        return false;
    }
    const uint32_t offset = address - region->base;
    *value = 0u;
    for (unsigned i = 0; i < width; ++i)
        *value |= (uint32_t)region->ram[offset + i] << (8u * i);
    return true;
}

bool ddvm_bus_load_exclusive(ddvm_memory_bus *bus, uint32_t address,
                             unsigned width, uint64_t *value) {
    if (!bus || !value ||
        (width != 1u && width != 2u && width != 4u && width != 8u))
        return false;
    bus->exclusive_valid = false;
    if ((address & (width - 1u)) != 0u) {
        bus->fault = (ddvm_bus_fault){DDVM_FAULT_ALIGNMENT, DDVM_ACCESS_READ,
                                      address, width};
        return false;
    }
    ddvm_memory_region *region = find_region(bus, address, width, DDVM_ACCESS_READ);
    if (!region || !region->ram) {
        if (region) bus->fault = (ddvm_bus_fault){DDVM_FAULT_DEVICE,
            DDVM_ACCESS_READ, address, width};
        return false;
    }
    const uint32_t offset = address - region->base;
    *value = 0u;
    for (unsigned i = 0; i < width; ++i)
        *value |= (uint64_t)region->ram[offset + i] << (8u * i);
    bus->exclusive_valid = true;
    bus->exclusive_address = address;
    bus->exclusive_width = width;
    return true;
}

bool ddvm_bus_store_exclusive(ddvm_memory_bus *bus, uint32_t address,
                              unsigned width, uint64_t value, bool *stored) {
    if (!bus || !stored ||
        (width != 1u && width != 2u && width != 4u && width != 8u))
        return false;
    if ((address & (width - 1u)) != 0u) {
        bus->exclusive_valid = false;
        bus->fault = (ddvm_bus_fault){DDVM_FAULT_ALIGNMENT, DDVM_ACCESS_WRITE,
                                      address, width};
        return false;
    }
    *stored = false;
    ddvm_memory_region *region = find_region(bus, address, width, DDVM_ACCESS_WRITE);
    if (!region || !region->ram) {
        bus->exclusive_valid = false;
        if (region) bus->fault = (ddvm_bus_fault){DDVM_FAULT_DEVICE,
            DDVM_ACCESS_WRITE, address, width};
        return false;
    }
    const bool match = bus->exclusive_valid &&
        bus->exclusive_address == address && bus->exclusive_width == width;
    bus->exclusive_valid = false;
    if (!match) return true;
    const uint32_t offset = address - region->base;
    for (unsigned i = 0; i < width; ++i)
        region->ram[offset + i] = (uint8_t)(value >> (8u * i));
    *stored = true;
    return true;
}

bool ddvm_bus_write_unaligned_ram(ddvm_memory_bus *bus, uint32_t address,
                                  unsigned width, uint32_t value) {
    if (!bus || (width != 2u && width != 4u)) return false;
    ddvm_memory_region *region = find_region(bus, address, width, DDVM_ACCESS_WRITE);
    if (!region || !region->ram) {
        if (region) bus->fault = (ddvm_bus_fault){DDVM_FAULT_DEVICE,
            DDVM_ACCESS_WRITE, address, width};
        return false;
    }
    invalidate_exclusive_on_write(bus, address, width);
    const uint32_t offset = address - region->base;
    for (unsigned i = 0; i < width; ++i)
        region->ram[offset + i] = (uint8_t)(value >> (8u * i));
    return true;
}

static bool range_mapped(ddvm_memory_bus *bus, uint32_t address, size_t size,
                         ddvm_access access) {
    if (size == 0 || size > UINT32_MAX) return false;
    for (size_t done = 0; done < size;) {
        ddvm_memory_region *region = find_region(bus, address + (uint32_t)done,
                                                 1u, access);
        if (!region) return false;
        size_t available = (size_t)((uint64_t)region->base + region->size -
                                    (address + done));
        size_t chunk = size - done < available ? size - done : available;
        done += chunk;
    }
    return true;
}

static bool privileged(uint32_t cpsr);


static void record_cpu_bus_fault(ddvm_arm32 *c, uint32_t virtual_address,
                                 ddvm_access access, unsigned width) {
    /* Preserve the established SCTLR.A=0 bus-alignment behavior. */
    if (c->bus.fault.kind == DDVM_FAULT_ALIGNMENT) return;
    const bool fetch = access == DDVM_ACCESS_FETCH;
    const bool write = access == DDVM_ACCESS_WRITE;
    const uint32_t fsr = 0x8u | ((!fetch && write) ? (1u << 11) : 0u);
    c->mmu_fault.kind = DDVM_MMU_FAULT_EXTERNAL;
    c->mmu_fault.access = fetch ? DDVM_MMU_FETCH :
                          (write ? DDVM_MMU_WRITE : DDVM_MMU_READ);
    c->mmu_fault.virtual_address = virtual_address;
    c->mmu_fault.fsr = fsr;
    if (fetch) {
        c->mmu_ifsr = fsr;
        c->mmu_ifar = virtual_address;
    } else {
        c->mmu_dfsr = fsr;
        c->mmu_dfar = virtual_address;
    }
    (void)width;
}

static bool translate_cpu_address(ddvm_arm32 *c, uint32_t address,
                                   ddvm_mmu_access access, uint32_t *physical) {
    ddvm_mmu mmu = {c->mmu_enabled || ((c->mmu_sctlr & DDVM_ARM32_SCTLR_M) != 0u), c->mmu_ttbr0, c->mmu_ttbr1, c->mmu_ttbcr, c->mmu_dacr};
    ddvm_mmu_fault fault;
    if (ddvm_mmu_translate(&mmu, &c->bus, address, access,
                           privileged(c->cpsr), physical, &fault))
        return true;
    c->mmu_fault.kind = (uint32_t)fault.kind;
    c->mmu_fault.access = (uint32_t)fault.access;
    c->mmu_fault.virtual_address = fault.virtual_address;
    c->mmu_fault.fsr = fault.fsr;
    if (access == DDVM_MMU_FETCH) {
        c->mmu_ifsr = fault.fsr;
        c->mmu_ifar = address;
    } else {
        c->mmu_dfsr = fault.fsr;
        c->mmu_dfar = address;
    }
    return false;
}

static bool raise_alignment_abort(ddvm_arm32 *c, uint32_t address,
                                    unsigned width, ddvm_access access,
                                    uint32_t instruction_address) {
    const bool write = access == DDVM_ACCESS_WRITE;
    c->mmu_fault.kind = DDVM_MMU_FAULT_ALIGNMENT;
    c->mmu_fault.access = write ? DDVM_MMU_WRITE : DDVM_MMU_READ;
    c->mmu_fault.virtual_address = address;
    c->mmu_fault.fsr = 0x1u | (write ? (1u << 11) : 0u);
    c->mmu_dfsr = c->mmu_fault.fsr;
    c->mmu_dfar = address;
    c->bus.fault = (ddvm_bus_fault){DDVM_FAULT_ALIGNMENT, access,
                                    address, width};
    (void)ddvm_arm32_raise_data_abort(c, instruction_address);
    return false;
}

static bool check_data_alignment(ddvm_arm32 *c, uint32_t address,
                                  unsigned width, ddvm_access access,
                                  uint32_t instruction_address) {
    if (width <= 1u || !(c->mmu_sctlr & DDVM_ARM32_SCTLR_A) ||
        (address & (width - 1u)) == 0u)
        return true;
    return raise_alignment_abort(c, address, width, access,
                                 instruction_address);
}

static bool read32(ddvm_arm32 *c, uint32_t address, uint32_t *value,
                   ddvm_access access) {
    uint32_t physical;
    const ddvm_mmu_access ma = access == DDVM_ACCESS_FETCH ? DDVM_MMU_FETCH :
                               DDVM_MMU_READ;
    if (!translate_cpu_address(c, address, ma, &physical)) return false;
    if (!ddvm_bus_read(&c->bus, physical, 4u, access, value)) {
        record_cpu_bus_fault(c, address, access, 4u);
        return false;
    }
    return true;
}

static bool condition_passed(uint32_t cpsr, unsigned cond) {
    const bool n = (cpsr & DDVM_ARM32_N) != 0;
    const bool z = (cpsr & DDVM_ARM32_Z) != 0;
    const bool carry = (cpsr & DDVM_ARM32_C) != 0;
    const bool v = (cpsr & DDVM_ARM32_V) != 0;

    switch (cond) {
    case 0x0: return z;
    case 0x1: return !z;
    case 0x2: return carry;
    case 0x3: return !carry;
    case 0x4: return n;
    case 0x5: return !n;
    case 0x6: return v;
    case 0x7: return !v;
    case 0x8: return carry && !z;
    case 0x9: return !carry || z;
    case 0xa: return n == v;
    case 0xb: return n != v;
    case 0xc: return !z && (n == v);
    case 0xd: return z || (n != v);
    case 0xe: return true;
    default: return false;
    }
}

static uint32_t ror32(uint32_t value, unsigned amount) {
    amount &= 31u;
    return amount ? (value >> amount) | (value << (32u - amount)) : value;
}

static void set_nz(ddvm_arm32 *c, uint32_t value) {
    c->cpsr &= ~(DDVM_ARM32_N | DDVM_ARM32_Z);
    if (value & 0x80000000u) c->cpsr |= DDVM_ARM32_N;
    if (value == 0) c->cpsr |= DDVM_ARM32_Z;
}


static int mode_bank(uint32_t mode) {
    switch (mode & DDVM_ARM32_MODE_MASK) {
    case DDVM_ARM32_MODE_USR:
    case DDVM_ARM32_MODE_SYS: return 0;
    case DDVM_ARM32_MODE_FIQ: return 1;
    case DDVM_ARM32_MODE_IRQ: return 2;
    case DDVM_ARM32_MODE_SVC: return 3;
    case DDVM_ARM32_MODE_ABT: return 4;
    case DDVM_ARM32_MODE_UND: return 5;
    default: return -1;
    }
}

static bool privileged(uint32_t cpsr) {
    return (cpsr & DDVM_ARM32_MODE_MASK) != DDVM_ARM32_MODE_USR;
}

static void switch_mode(ddvm_arm32 *c, uint32_t mode) {
    const int old_bank = mode_bank(c->cpsr);
    const int new_bank = mode_bank(mode);
    if (old_bank < 0 || new_bank < 0) return;
    if (old_bank != new_bank) {
        if (old_bank == 1) {
            for (unsigned i = 0; i < 7; ++i)
                c->banked[1][i] = c->r[8u + i];
        } else {
            c->banked[old_bank][5] = c->r[13];
            c->banked[old_bank][6] = c->r[14];
            if (new_bank == 1)
                for (unsigned i = 0; i < 5; ++i)
                    c->banked[0][i] = c->r[8u + i];
        }
        if (new_bank == 1) {
            for (unsigned i = 0; i < 7; ++i)
                c->r[8u + i] = c->banked[1][i];
        } else {
            if (old_bank == 1)
                for (unsigned i = 0; i < 5; ++i)
                    c->r[8u + i] = c->banked[0][i];
            c->r[13] = c->banked[new_bank][5];
            c->r[14] = c->banked[new_bank][6];
        }
    }
    c->cpsr = (c->cpsr & ~DDVM_ARM32_MODE_MASK) |
              (mode & DDVM_ARM32_MODE_MASK);
}

static bool read_spsr(const ddvm_arm32 *c, uint32_t *value) {
    const int bank = mode_bank(c->cpsr);
    if (bank <= 0) return false;
    *value = c->spsr[bank];
    return true;
}

static bool write_status(ddvm_arm32 *c, bool spsr, unsigned fields,
                         uint32_t value) {
    const int bank = mode_bank(c->cpsr);
    if (spsr && bank <= 0) return false;
    uint32_t mask = 0;
    if (fields & 1u) mask |= UINT32_C(0x000000ff);
    if (fields & 2u) mask |= UINT32_C(0x0000ff00);
    if (fields & 4u) mask |= UINT32_C(0x00ff0000);
    if (fields & 8u) mask |= UINT32_C(0xff000000);
    if (!spsr && !privileged(c->cpsr)) mask &= UINT32_C(0xff000000);
    if (spsr) {
        c->spsr[bank] = (c->spsr[bank] & ~mask) | (value & mask);
        return true;
    }
    const uint32_t merged = (c->cpsr & ~mask) | (value & mask);
    const uint32_t requested_mode = merged & DDVM_ARM32_MODE_MASK;
    if (requested_mode != (c->cpsr & DDVM_ARM32_MODE_MASK)) {
        if (!privileged(c->cpsr) || mode_bank(requested_mode) < 0)
            return false;
        switch_mode(c, requested_mode);
    }
    c->cpsr = (c->cpsr & ~mask) | (merged & mask);
    return true;
}

static bool exception_entry(ddvm_arm32 *c, uint32_t mode,
                            uint32_t vector_offset, uint32_t return_address) {
    const int bank = mode_bank(mode);
    if (bank <= 0) return false;
    c->bus.exclusive_valid = false;
    c->spsr[bank] = c->cpsr;
    switch_mode(c, mode);
    c->r[14] = return_address;
    c->cpsr &= ~DDVM_ARM32_T;
    c->cpsr |= DDVM_ARM32_I;
    if (mode == DDVM_ARM32_MODE_FIQ) c->cpsr |= DDVM_ARM32_F;
    c->r[15] = c->exception_vector_base + vector_offset;
    return true;
}

bool ddvm_arm32_raise_undefined(ddvm_arm32 *c, uint32_t instruction_address) {
    if (!c || c->halted) return false;
    return exception_entry(c, DDVM_ARM32_MODE_UND, 0x04u,
                           instruction_address + 4u);
}

bool ddvm_arm32_raise_irq(ddvm_arm32 *c) {
    if (!c || c->halted || (c->cpsr & DDVM_ARM32_I)) return false;
    /* r15 is the next instruction; IRQ LR is that address + 4 in A32. */
    return exception_entry(c, DDVM_ARM32_MODE_IRQ, 0x18u, c->r[15] + 4u);
}

bool ddvm_arm32_raise_fiq(ddvm_arm32 *c) {
    if (!c || c->halted || (c->cpsr & DDVM_ARM32_F)) return false;
    /* FIQ uses the same A32 asynchronous return-address convention as IRQ. */
    return exception_entry(c, DDVM_ARM32_MODE_FIQ, 0x1cu, c->r[15] + 4u);
}

bool ddvm_arm32_raise_prefetch_abort(ddvm_arm32 *c, uint32_t faulting_address) {
    if (!c || c->halted) return false;
    return exception_entry(c, DDVM_ARM32_MODE_ABT, 0x0cu,
                           faulting_address + 4u);
}

bool ddvm_arm32_raise_data_abort(ddvm_arm32 *c, uint32_t faulting_address) {
    if (!c || c->halted) return false;
    return exception_entry(c, DDVM_ARM32_MODE_ABT, 0x10u,
                           faulting_address + 8u);
}

bool ddvm_arm32_init(ddvm_arm32 *c, void *memory, size_t memory_size) {
    if (!c || !memory || memory_size < 4) return false;
    memset(c, 0, sizeof(*c));
    if (memory_size > UINT32_MAX || !ddvm_bus_init(&c->bus) ||
        !ddvm_bus_map_ram(&c->bus, 0u, memory, (uint32_t)memory_size,
                          DDVM_MEM_READ | DDVM_MEM_WRITE | DDVM_MEM_EXEC))
        return false;
    return true;
}

void ddvm_arm32_reset(ddvm_arm32 *c, uint32_t entry) {
    if (!c) return;
    memset(c->r, 0, sizeof(c->r));
    memset(c->spsr, 0, sizeof(c->spsr));
    memset(c->banked, 0, sizeof(c->banked));
    memset(&c->mmu_fault, 0, sizeof(c->mmu_fault));
    c->mmu_dfsr = c->mmu_ifsr = c->mmu_dfar = c->mmu_ifar = 0;
    memset(&c->bus.fault, 0, sizeof(c->bus.fault));
    c->bus.exclusive_valid = false;
    c->bus.exclusive_address = 0u;
    c->bus.exclusive_width = 0u;
    c->cpsr = DDVM_ARM32_MODE_USR;
    c->svc_immediate = 0u;
    c->exception_vector_base = 0u;
    c->fiq_pending = false;
    c->r[15] = entry;
    c->halted = false;
    c->irq_pending = false;
    c->instructions = 0;
    c->generic_timer_counter = 0u;
    c->generic_timer_compare = 0u;
    c->generic_timer_virtual_compare = 0u;
    c->generic_timer_frequency = UINT32_C(1000000);
    c->generic_timer_control = 0u;
    c->generic_timer_virtual_control = 0u;
    c->generic_timer_kctl = 0u;
}


void ddvm_arm32_reset_vb1(ddvm_arm32 *c) {
    if (!c) return;
    ddvm_arm32_reset(c, 0u);
    c->cpsr = DDVM_ARM32_MODE_SVC | DDVM_ARM32_I | DDVM_ARM32_F;
    c->mmu_enabled = false;
    c->mmu_sctlr = 0u;
    c->mmu_ttbr0 = 0u;
    c->mmu_ttbr1 = 0u;
    c->mmu_ttbcr = 0u;
    c->mmu_dacr = 0u;
    c->exception_vector_base = 0u;
}


/* The current core has no data/instruction cache, branch predictor, or TLB.
 * These architecturally defined maintenance operations therefore have no
 * state to change. Keep the accepted encodings explicit; unknown CP15
 * operations still take Undefined Instruction.
 */
static bool cp15_maintenance_is_nop(unsigned crn, unsigned crm,
                                   unsigned opc2) {
    if (crn == 7u) {
        if (crm == 5u)
            return opc2 == 0u || opc2 == 1u || opc2 == 2u ||
                   opc2 == 4u || opc2 == 6u || opc2 == 7u;
        if (crm == 6u || crm == 7u)
            return opc2 <= 2u;
        if (crm == 10u)
            return opc2 >= 1u && opc2 <= 5u;
        if (crm == 11u)
            return opc2 == 1u || opc2 == 2u;
        if (crm == 13u)
            return opc2 == 1u;
        if (crm == 14u)
            return opc2 >= 1u && opc2 <= 3u;
        if (crm == 15u)
            return opc2 == 1u || opc2 == 2u;
    }
    if (crn == 8u) {
        if (crm == 5u || crm == 6u) return opc2 <= 1u;
        if (crm == 7u) return opc2 <= 3u;
    }
    return false;
}

/* Implemented DDVM-VB1 CP15 system-control subset. */
static bool cp15_transfer(ddvm_arm32 *c, uint32_t insn, uint32_t pc) {
    if ((insn & 0x0f000010u) != 0x0e000010u || ((insn >> 8) & 15u) != 15u)
        return false;
    const bool read = (insn & (1u << 20)) != 0;
    const unsigned opc1=(insn>>21)&7u, crn=(insn>>16)&15u;
    const unsigned rt=(insn>>12)&15u, opc2=(insn>>5)&7u, crm=insn&15u;
    if (!privileged(c->cpsr)) {
        const bool counter_frequency_read = read && crn==14u && crm==0u && opc2==0u;
        const bool physical_timer_read = read && crn==14u && crm==2u &&
            (opc2==0u || opc2==1u) && (c->generic_timer_kctl & (1u<<9)) != 0u;
        const bool virtual_timer_read = read && crn==14u && crm==3u &&
            (opc2==0u || opc2==1u) && (c->generic_timer_kctl & (1u<<8)) != 0u;
        if (!counter_frequency_read && !physical_timer_read && !virtual_timer_read) {
            (void)ddvm_arm32_raise_undefined(c, pc);
            return true;
        }
    }
    uint32_t value=0;
    bool supported=opc1==0u;
    if (supported && read) {
        if(crn==1u&&crm==0u&&opc2==0u)value=c->mmu_sctlr;
        else if(crn==2u&&crm==0u&&opc2==0u)value=c->mmu_ttbr0;
        else if(crn==2u&&crm==0u&&opc2==1u)value=c->mmu_ttbr1;
        else if(crn==2u&&crm==0u&&opc2==2u)value=c->mmu_ttbcr;
        else if(crn==3u&&crm==0u&&opc2==0u)value=c->mmu_dacr;
        else if(crn==5u&&crm==0u&&opc2==0u)value=c->mmu_dfsr;
        else if(crn==5u&&crm==0u&&opc2==1u)value=c->mmu_ifsr;
        else if(crn==6u&&crm==0u&&opc2==0u)value=c->mmu_dfar;
        else if(crn==6u&&crm==0u&&opc2==2u)value=c->mmu_ifar;
        else if(crn==12u&&crm==0u&&opc2==0u)value=c->exception_vector_base;
        else if(crn==14u&&crm==0u&&opc2==0u)value=c->generic_timer_frequency;
        else if(crn==14u&&crm==1u&&opc2==0u)value=c->generic_timer_kctl;
        else if(crn==14u&&crm==2u&&opc2==0u)value=(uint32_t)(c->generic_timer_compare-c->generic_timer_counter);
        else if(crn==14u&&crm==2u&&opc2==1u)value=(c->generic_timer_control&3u)|(ddvm_arm32_generic_timer_irq_asserted(c)?4u:0u);
        else if(crn==14u&&crm==3u&&opc2==0u)value=(uint32_t)(c->generic_timer_virtual_compare-c->generic_timer_counter);
        else if(crn==14u&&crm==3u&&opc2==1u)value=(c->generic_timer_virtual_control&3u)|(ddvm_arm32_generic_timer_virtual_irq_asserted(c)?4u:0u);
        else supported=false;
        if(supported) {
            if(rt==15u)c->cpsr=(c->cpsr&0x0fffffffu)|(value&0xf0000000u);
            else c->r[rt]=value;
            return true;
        }
    } else if(supported) {
        value=rt==15u?pc+8u:c->r[rt];
        if(crn==1u&&crm==0u&&opc2==0u) {
            c->mmu_sctlr=value&(DDVM_ARM32_SCTLR_M|DDVM_ARM32_SCTLR_A|DDVM_ARM32_SCTLR_U);
            c->mmu_enabled=false;
            return true;
        }
        if(crn==2u&&crm==0u&&opc2==0u){c->mmu_ttbr0=value;return true;}
        if(crn==2u&&crm==0u&&opc2==1u){c->mmu_ttbr1=value;return true;}
        if(crn==2u&&crm==0u&&opc2==2u){c->mmu_ttbcr=value;return true;}
        if(crn==3u&&crm==0u&&opc2==0u){c->mmu_dacr=value;return true;}
        if(crn==12u&&crm==0u&&opc2==0u) {
            /* VBAR[4:0] are RES0: writes select a 32-byte-aligned base. */
            c->exception_vector_base=value&~UINT32_C(0x1f);
            return true;
        }
        if(crn==14u&&crm==1u&&opc2==0u) {
            c->generic_timer_kctl=value&UINT32_C(0x00000303);
            return true;
        }
        if(crn==14u&&crm==2u&&opc2==0u) {
            c->generic_timer_compare=c->generic_timer_counter+(uint64_t)(int64_t)(int32_t)value;
            return true;
        }
        if(crn==14u&&crm==2u&&opc2==1u) {
            c->generic_timer_control=value&3u;
            return true;
        }
        if(crn==14u&&crm==3u&&opc2==0u) {
            c->generic_timer_virtual_compare=c->generic_timer_counter+(uint64_t)(int64_t)(int32_t)value;
            return true;
        }
        if(crn==14u&&crm==3u&&opc2==1u) {
            c->generic_timer_virtual_control=value&3u;
            return true;
        }
        if (cp15_maintenance_is_nop(crn, crm, opc2)) return true;
    }
    (void)ddvm_arm32_raise_undefined(c,pc);
    return true;
}

/* AArch32 MRRC read access to the architectural 64-bit timer counters. */
static bool cp15_64_transfer(ddvm_arm32 *c, uint32_t insn, uint32_t pc) {
    if ((insn & 0x0fe00000u) != 0x0c400000u ||
        ((insn >> 8) & 15u) != 15u)
        return false;
    const bool read = (insn & (1u << 20)) != 0u;
    const unsigned rt2=(insn>>16)&15u, rt=(insn>>12)&15u;
    const unsigned opc1=(insn>>4)&15u, crm=insn&15u;
    if (!read || crm != 14u || opc1 > 1u || rt == 15u || rt2 == 15u ||
        rt == rt2) {
        (void)ddvm_arm32_raise_undefined(c, pc);
        return true;
    }
    const bool virtual_counter = opc1 == 1u;
    const uint32_t permission = virtual_counter ? (1u<<1) : 1u;
    if (!privileged(c->cpsr) && (c->generic_timer_kctl & permission) == 0u) {
        (void)ddvm_arm32_raise_undefined(c, pc);
        return true;
    }
    const uint64_t count = c->generic_timer_counter;
    c->r[rt] = (uint32_t)count;
    c->r[rt2] = (uint32_t)(count >> 32);
    return true;
}

void ddvm_arm32_set_irq_line(ddvm_arm32 *c, bool asserted) {
    if (c) c->irq_pending = asserted;
}

void ddvm_arm32_generic_timer_tick(ddvm_arm32 *c, uint32_t ticks) {
    if (c && ticks != 0u) c->generic_timer_counter += ticks;
}

bool ddvm_arm32_generic_timer_irq_asserted(const ddvm_arm32 *c) {
    return c && (c->generic_timer_control & 1u) != 0u &&
           (c->generic_timer_control & 2u) == 0u &&
           (int64_t)(c->generic_timer_counter - c->generic_timer_compare) >= 0;
}

bool ddvm_arm32_generic_timer_virtual_irq_asserted(const ddvm_arm32 *c) {
    return c && (c->generic_timer_virtual_control & 1u) != 0u &&
           (c->generic_timer_virtual_control & 2u) == 0u &&
           (int64_t)(c->generic_timer_counter - c->generic_timer_virtual_compare) >= 0;
}

void ddvm_arm32_set_fiq_line(ddvm_arm32 *c, bool asserted) {
    if (c) c->fiq_pending = asserted;
}

bool ddvm_arm32_set_vector_base(ddvm_arm32 *c, uint32_t base) {
    if (!c || (base & 0x1fu) != 0u || base > UINT32_MAX - 0x1cu)
        return false;
    c->exception_vector_base = base;
    return true;
}


bool ddvm_arm32_exception_return(ddvm_arm32 *c, uint32_t target) {
    uint32_t saved;
    if (!c || (target & 3u) != 0u || !read_spsr(c, &saved) ||
        mode_bank(saved) < 0 || (saved & DDVM_ARM32_T) != 0u)
        return false;
    switch_mode(c, saved & DDVM_ARM32_MODE_MASK);
    c->cpsr = saved;
    c->r[15] = target;
    return true;
}

bool ddvm_arm32_step(ddvm_arm32 *c) {
    if (!c || c->halted) return false;
    if (c->fiq_pending && !(c->cpsr & DDVM_ARM32_F))
        return ddvm_arm32_raise_fiq(c);
    if (c->irq_pending && !(c->cpsr & DDVM_ARM32_I))
        return ddvm_arm32_raise_irq(c);

    const uint32_t pc = c->r[15];
    if (pc & 3u) {
        c->mmu_fault.kind = DDVM_MMU_FAULT_ALIGNMENT;
        c->mmu_fault.access = DDVM_MMU_FETCH;
        c->mmu_fault.virtual_address = pc;
        c->mmu_fault.fsr = 0x1u;
        c->mmu_ifsr = 0x1u;
        c->mmu_ifar = pc;
        c->bus.fault = (ddvm_bus_fault){DDVM_FAULT_ALIGNMENT,
                                        DDVM_ACCESS_FETCH, pc, 4u};
        (void)ddvm_arm32_raise_prefetch_abort(c, pc);
        return true;
    }
    uint32_t insn;
    if (!read32(c, pc, &insn, DDVM_ACCESS_FETCH)) {
        (void)ddvm_arm32_raise_prefetch_abort(c, pc);
        return true;
    }
    c->r[15] = pc + 4u;
    c->instructions++;

    const unsigned cond = insn >> 28;
    if (!condition_passed(c->cpsr, cond)) return true;

    /* MOVW / MOVT: construct 32-bit constants used by freestanding payloads. */
    if ((insn & 0x0ff00000u) == 0x03000000u ||
        (insn & 0x0ff00000u) == 0x03400000u) {
        const bool move_top = (insn & 0x00400000u) != 0u;
        const unsigned rd = (insn >> 12) & 15u;
        if (rd == 15u) return ddvm_arm32_raise_undefined(c, pc);
        const uint32_t immediate = ((insn >> 4) & 0xf000u) | (insn & 0x0fffu);
        c->r[rd] = move_top
            ? ((c->r[rd] & 0x0000ffffu) | (immediate << 16))
            : immediate;
        return true;
    }

    /* BX / BLX (register): branch through an ARM register. Thumb
       interworking remains unsupported by this A32-only interpreter. */
    if ((insn & 0x0ffffff0u) == 0x012fff10u ||
        (insn & 0x0ffffff0u) == 0x012fff30u) {
        const bool link = (insn & 0x20u) != 0u;
        const unsigned rm = insn & 15u;
        const uint32_t target = rm == 15u ? pc + 8u : c->r[rm];
        if (target & 1u)
            return ddvm_arm32_raise_undefined(c, pc);
        if (link) c->r[14] = pc + 4u;
        c->r[15] = target & ~UINT32_C(3);
        return true;
    }

    /* CLZ: count leading zero bits in an ARM register. */
    if ((insn & 0x0fff0ff0u) == 0x016f0f10u) {
        const unsigned rd = (insn >> 12) & 15u;
        const unsigned rm = insn & 15u;
        if (rd == 15u || rm == 15u) return false;
        uint32_t value = c->r[rm];
        unsigned count = 0u;
        while (count < 32u && (value & 0x80000000u) == 0u) {
            ++count;
            value <<= 1;
        }
        c->r[rd] = count;
        return true;
    }

    /* CP15 64-bit counter transfers precede ordinary coprocessor transfers. */
    if ((insn & 0x0fe00000u) == 0x0c400000u && ((insn >> 8) & 15u) == 15u)
        return cp15_64_transfer(c, insn, pc);

    /* CP15 system-control register transfers. */
    if ((insn & 0x0f000010u) == 0x0e000010u && ((insn >> 8) & 15u) == 15u)
        return cp15_transfer(c, insn, pc);

    /* MRS CPSR/SPSR. */
    if ((insn & 0x0fbf0fffu) == 0x010f0000u) {
        const bool use_spsr = (insn & (1u << 22)) != 0;
        const unsigned rd = (insn >> 12) & 15u;
        uint32_t value;
        if (rd == 15u) return false;
        if (use_spsr) {
            if (!read_spsr(c, &value)) return false;
        } else value = c->cpsr;
        c->r[rd] = value;
        return true;
    }

    /* MSR CPSR/SPSR, register or rotated immediate. */
    if ((insn & 0x0fb0fff0u) == 0x0120f000u ||
        (insn & 0x0fb0f000u) == 0x0320f000u) {
        const bool use_spsr = (insn & (1u << 22)) != 0;
        const unsigned fields = (insn >> 16) & 15u;
        const bool immediate = (insn & (1u << 25)) != 0;
        uint32_t value;
        if (immediate) {
            const unsigned rotate = ((insn >> 8) & 15u) * 2u;
            value = ror32(insn & 255u, rotate);
        } else {
            const unsigned rm = insn & 15u;
            if (rm == 15u) return false;
            value = c->r[rm];
        }
        return fields != 0u && write_status(c, use_spsr, fields, value);
    }

    /* UMULL/UMLAL/SMULL/SMLAL: 64-bit long multiply. */
    if ((insn & 0x0f8000f0u) == 0x00800090u) {
        const bool signed_multiply = (insn & (1u << 22)) != 0u;
        const bool accumulate = (insn & (1u << 21)) != 0u;
        const bool set_flags = (insn & (1u << 20)) != 0u;
        const unsigned rd_hi = (insn >> 16) & 15u;
        const unsigned rd_lo = (insn >> 12) & 15u;
        const unsigned rs = (insn >> 8) & 15u;
        const unsigned rm = insn & 15u;
        if (rd_hi == 15u || rd_lo == 15u || rd_hi == rd_lo ||
            rs == 15u || rm == 15u)
            return ddvm_arm32_raise_undefined(c, pc);
        uint64_t result;
        if (signed_multiply) {
            const int64_t product = (int64_t)(int32_t)c->r[rm] *
                                    (int64_t)(int32_t)c->r[rs];
            result = (uint64_t)product;
        } else {
            result = (uint64_t)c->r[rm] * (uint64_t)c->r[rs];
        }
        if (accumulate)
            result += ((uint64_t)c->r[rd_hi] << 32) | c->r[rd_lo];
        c->r[rd_lo] = (uint32_t)result;
        c->r[rd_hi] = (uint32_t)(result >> 32);
        if (set_flags) {
            c->cpsr &= ~(DDVM_ARM32_N | DDVM_ARM32_Z);
            if (result & (UINT64_C(1) << 63)) c->cpsr |= DDVM_ARM32_N;
            if (result == 0u) c->cpsr |= DDVM_ARM32_Z;
        }
        return true;
    }

    /* MUL / MLA: 32-bit multiply, optionally accumulating Rn. */
    if ((insn & 0x0fc000f0u) == 0x00000090u) {
        const bool accumulate = (insn & (1u << 21)) != 0;
        const bool set_flags = (insn & (1u << 20)) != 0;
        const unsigned rd = (insn >> 16) & 15u;
        const unsigned rn = (insn >> 12) & 15u;
        const unsigned rs = (insn >> 8) & 15u;
        const unsigned rm = insn & 15u;
        if (rd == 15u || rs == 15u || rm == 15u ||
            (accumulate && rn == 15u)) return false;
        uint32_t result = c->r[rm] * c->r[rs];
        if (accumulate) result += c->r[rn];
        c->r[rd] = result;
        if (set_flags) set_nz(c, result);
        return true;
    }

    /* LDM / STM: transfer a register list in ascending register order. */
    if ((insn & 0x0e000000u) == 0x08000000u) {
        const bool pre = (insn & (1u << 24)) != 0;
        const bool up = (insn & (1u << 23)) != 0;
        const bool writeback = (insn & (1u << 21)) != 0;
        const bool load = (insn & (1u << 20)) != 0;
        const unsigned rn = (insn >> 16) & 15u;
        const uint32_t list = insn & 0xffffu;
        if (rn == 15u || list == 0u) return false;
        if (writeback && (list & (1u << rn))) return false;

        unsigned count = 0;
        for (unsigned reg = 0; reg < 16u; ++reg)
            if (list & (1u << reg)) ++count;

        const uint32_t base = c->r[rn];
        const uint32_t bytes = (uint32_t)count * 4u;
        const int64_t start_wide = up
            ? (int64_t)base + (pre ? 4 : 0)
            : (int64_t)base - (int64_t)bytes + (pre ? 0 : 4);
        if (start_wide < 0 || start_wide > UINT32_MAX) return false;
        const uint32_t start = (uint32_t)start_wide;
        const ddvm_access block_access = load ? DDVM_ACCESS_READ : DDVM_ACCESS_WRITE;
        if (!check_data_alignment(c, start, 4u, block_access, pc))
            return true;
        if (start & 3u) {
            const bool write = block_access == DDVM_ACCESS_WRITE;
            c->mmu_fault.kind = DDVM_MMU_FAULT_ALIGNMENT;
            c->mmu_fault.access = write ? DDVM_MMU_WRITE : DDVM_MMU_READ;
            c->mmu_fault.virtual_address = start;
            c->mmu_fault.fsr = 0x1u | (write ? (1u << 11) : 0u);
            c->mmu_dfsr = c->mmu_fault.fsr;
            c->mmu_dfar = start;
            c->bus.fault = (ddvm_bus_fault){DDVM_FAULT_ALIGNMENT,
                                            block_access, start, 4u};
            (void)ddvm_arm32_raise_data_abort(c, pc);
            return true;
        }
        if (!(c->mmu_enabled || (c->mmu_sctlr & DDVM_ARM32_SCTLR_M)) &&
            !range_mapped(&c->bus, start, bytes, block_access)) {
            record_cpu_bus_fault(c, start, block_access, 4u);
            (void)ddvm_arm32_raise_data_abort(c, pc);
            return true;
        }

        uint32_t address = start;
        for (unsigned reg = 0; reg < 16u; ++reg) {
            if (!(list & (1u << reg))) continue;
            if (load) {
                uint32_t value, physical;
                if (!translate_cpu_address(c, address, DDVM_MMU_READ, &physical)) {
                    (void)ddvm_arm32_raise_data_abort(c, pc);
                    return true;
                }
                if (!ddvm_bus_read(&c->bus, physical, 4u, DDVM_ACCESS_READ, &value)) {
                    record_cpu_bus_fault(c, address, DDVM_ACCESS_READ, 4u);
                    (void)ddvm_arm32_raise_data_abort(c, pc);
                    return true;
                }
                if (reg == 15u) c->r[15] = value & ~3u;
                else c->r[reg] = value;
            } else {
                const uint32_t value = reg == 15u ? pc + 8u : c->r[reg];
                uint32_t physical;
                if (!translate_cpu_address(c, address, DDVM_MMU_WRITE, &physical)) {
                    (void)ddvm_arm32_raise_data_abort(c, pc);
                    return true;
                }
                if (!ddvm_bus_write(&c->bus, physical, 4u, value)) {
                    record_cpu_bus_fault(c, address, DDVM_ACCESS_WRITE, 4u);
                    (void)ddvm_arm32_raise_data_abort(c, pc);
                    return true;
                }
            }
            address += 4u;
        }
        if (writeback)
            c->r[rn] = up ? base + bytes : base - bytes;
        return true;
    }

    /* ARMv7 exclusive byte, halfword, word and doubleword accesses.
       These operations are supported only for normal, contiguous RAM. */
    if ((insn & 0x0ff00fffu) == 0x01d00f9fu ||
        (insn & 0x0ff00fffu) == 0x01f00f9fu ||
        (insn & 0x0ff00fffu) == 0x01900f9fu ||
        (insn & 0x0ff00fffu) == 0x01b00f9fu) {
        const unsigned rn = (insn >> 16) & 15u;
        const unsigned rt = (insn >> 12) & 15u;
        const unsigned opcode = (insn >> 20) & 15u;
        const unsigned width = (opcode == 0xcu || opcode == 0xdu) ? 1u :
                               (opcode == 0xeu || opcode == 0xfu) ? 2u :
                               (opcode == 0x8u || opcode == 0x9u) ? 4u : 8u;
        if (rn == 15u || rt == 15u ||
            (width == 8u && ((rt & 1u) != 0u || rt >= 14u)))
            return ddvm_arm32_raise_undefined(c, pc);
        const uint32_t address = c->r[rn];
        if ((address & (width - 1u)) != 0u) {
            (void)raise_alignment_abort(c, address, width,
                                        DDVM_ACCESS_READ, pc);
            return true;
        }
        uint32_t physical;
        if (!translate_cpu_address(c, address, DDVM_MMU_READ, &physical)) {
            (void)ddvm_arm32_raise_data_abort(c, pc); return true;
        }
        uint64_t value;
        if (!ddvm_bus_load_exclusive(&c->bus, physical, width, &value)) {
            record_cpu_bus_fault(c, address, DDVM_ACCESS_READ, width);
            (void)ddvm_arm32_raise_data_abort(c, pc); return true;
        }
        c->r[rt] = (uint32_t)value;
        if (width == 8u) c->r[rt + 1u] = (uint32_t)(value >> 32);
        return true;
    }
    if ((insn & 0x0ff00ff0u) == 0x01c00f90u ||
        (insn & 0x0ff00ff0u) == 0x01e00f90u ||
        (insn & 0x0ff00ff0u) == 0x01800f90u ||
        (insn & 0x0ff00ff0u) == 0x01a00f90u) {
        const unsigned rn = (insn >> 16) & 15u;
        const unsigned rd = (insn >> 12) & 15u;
        const unsigned rt = insn & 15u;
        const unsigned opcode = (insn >> 20) & 15u;
        const unsigned width = (opcode == 0xcu || opcode == 0xdu) ? 1u :
                               (opcode == 0xeu || opcode == 0xfu) ? 2u :
                               (opcode == 0x8u || opcode == 0x9u) ? 4u : 8u;
        if (rn == 15u || rd == 15u || rt == 15u ||
            rd == rn || rd == rt ||
            (width == 8u && ((rt & 1u) != 0u || rt >= 14u ||
                             rd == rt + 1u)))
            return ddvm_arm32_raise_undefined(c, pc);
        const uint32_t address = c->r[rn];
        if ((address & (width - 1u)) != 0u) {
            (void)raise_alignment_abort(c, address, width,
                                        DDVM_ACCESS_WRITE, pc);
            return true;
        }
        uint32_t physical;
        if (!translate_cpu_address(c, address, DDVM_MMU_WRITE, &physical)) {
            (void)ddvm_arm32_raise_data_abort(c, pc); return true;
        }
        uint64_t value = c->r[rt];
        if (width == 8u) value |= (uint64_t)c->r[rt + 1u] << 32;
        bool stored = false;
        if (!ddvm_bus_store_exclusive(&c->bus, physical, width, value,
                                      &stored)) {
            record_cpu_bus_fault(c, address, DDVM_ACCESS_WRITE, width);
            (void)ddvm_arm32_raise_data_abort(c, pc); return true;
        }
        c->r[rd] = stored ? 0u : 1u;
        return true;
    }

    /* ARM halfword and signed-byte transfers (A32 extra load/store). */
    if ((insn & 0x0e000090u) == 0x00000090u &&
        ((insn >> 5) & 3u) != 0u) {
        const bool pre = (insn & (1u << 24)) != 0;
        const bool up = (insn & (1u << 23)) != 0;
        const bool immediate = (insn & (1u << 22)) != 0;
        const bool writeback = (insn & (1u << 21)) != 0;
        const bool load = (insn & (1u << 20)) != 0;
        const unsigned rn = (insn >> 16) & 15u;
        const unsigned rd = (insn >> 12) & 15u;
        const unsigned kind = (insn >> 5) & 3u;
        if (rn == 15u && (!pre || writeback)) return false;
        if (!load && kind != 1u) return false;
        uint32_t offset;
        if (immediate)
            offset = (((insn >> 8) & 15u) << 4) | (insn & 15u);
        else {
            if (insn & 0x00000f00u) return false;
            const unsigned rm = insn & 15u;
            if (rm == 15u) return false;
            offset = c->r[rm];
        }
        const uint32_t base = rn == 15u ? pc + 8u : c->r[rn];
        const uint32_t adjusted = up ? base + offset : base - offset;
        const uint32_t address = pre ? adjusted : base;
        const unsigned width = kind == 2u ? 1u : 2u;
        const ddvm_access access = load ? DDVM_ACCESS_READ : DDVM_ACCESS_WRITE;
        if (!check_data_alignment(c, address, width, access, pc)) return true;
        uint32_t physical;
        if (!translate_cpu_address(c, address,
                load ? DDVM_MMU_READ : DDVM_MMU_WRITE, &physical)) {
            (void)ddvm_arm32_raise_data_abort(c, pc);
            return true;
        }
        if (load) {
            uint32_t value;
            const bool unaligned = (address & (width - 1u)) != 0u;
            const bool read_ok = unaligned &&
                (c->mmu_sctlr & DDVM_ARM32_SCTLR_U)
                ? ddvm_bus_read_unaligned_ram(&c->bus, physical, width, &value)
                : ddvm_bus_read(&c->bus, physical, width, DDVM_ACCESS_READ, &value);
            if (!read_ok) {
                record_cpu_bus_fault(c, address, DDVM_ACCESS_READ, width);
                (void)ddvm_arm32_raise_data_abort(c, pc);
                return true;
            }
            if (kind == 2u)
                c->r[rd] = (uint32_t)(int32_t)(int8_t)value;
            else if (kind == 3u)
                c->r[rd] = (uint32_t)(int32_t)(int16_t)value;
            else
                c->r[rd] = value;
        } else {
            const bool unaligned = (address & 1u) != 0u;
            const bool write_ok = unaligned &&
                (c->mmu_sctlr & DDVM_ARM32_SCTLR_U)
                ? ddvm_bus_write_unaligned_ram(&c->bus, physical, 2u, c->r[rd])
                : ddvm_bus_write(&c->bus, physical, 2u, c->r[rd]);
            if (!write_ok) {
                record_cpu_bus_fault(c, address, DDVM_ACCESS_WRITE, 2u);
                (void)ddvm_arm32_raise_data_abort(c, pc);
                return true;
            }
        }
        if (!pre || writeback) {
            if (rn == 15u) return false;
            c->r[rn] = adjusted;
        }
        return true;
    }

    /* ARM data-processing instructions and immediate/register operands. */
    if (((insn >> 26) & 3u) == 0u && ((insn >> 25) & 1u) <= 1u) {
        const bool immediate = ((insn >> 25) & 1u) != 0;
        const unsigned opcode = (insn >> 21) & 15u;
        const bool set_flags = ((insn >> 20) & 1u) != 0;
        const unsigned rn = (insn >> 16) & 15u;
        const unsigned rd = (insn >> 12) & 15u;
        uint32_t op2;
        bool shifter_carry = (c->cpsr & DDVM_ARM32_C) != 0;

        if (immediate) {
            const unsigned rotate = ((insn >> 8) & 15u) * 2u;
            op2 = ror32(insn & 255u, rotate);
            if (rotate) shifter_carry = (op2 >> 31) != 0;
        } else {
            const unsigned rm = insn & 15u;
            const unsigned type = (insn >> 5) & 3u;
            op2 = c->r[rm];
            if (insn & (1u << 4)) {
                /* Register-controlled shifts use Rs[7:0], not an immediate
                   five-bit shift field. PC operands and bit[7] are reserved. */
                const unsigned rs = (insn >> 8) & 15u;
                if ((insn & (1u << 7)) || rm == 15u || rs == 15u)
                    return ddvm_arm32_raise_undefined(c, pc);
                const unsigned amount = c->r[rs] & 255u;
                if (amount != 0u) {
                    if (type == 0u) { /* LSL */
                        if (amount < 32u) {
                            shifter_carry = ((op2 >> (32u - amount)) & 1u) != 0u;
                            op2 <<= amount;
                        } else {
                            shifter_carry = amount == 32u && (op2 & 1u) != 0u;
                            op2 = 0u;
                        }
                    } else if (type == 1u) { /* LSR */
                        if (amount < 32u) {
                            shifter_carry = ((op2 >> (amount - 1u)) & 1u) != 0u;
                            op2 >>= amount;
                        } else {
                            shifter_carry = amount == 32u && (op2 >> 31) != 0u;
                            op2 = 0u;
                        }
                    } else if (type == 2u) { /* ASR */
                        if (amount < 32u) {
                            shifter_carry = ((op2 >> (amount - 1u)) & 1u) != 0u;
                            op2 = (uint32_t)((int32_t)op2 >> amount);
                        } else {
                            shifter_carry = (op2 >> 31) != 0u;
                            op2 = shifter_carry ? UINT32_MAX : 0u;
                        }
                    } else { /* ROR */
                        const unsigned rotate = amount & 31u;
                        if (rotate == 0u) {
                            shifter_carry = (op2 >> 31) != 0u;
                        } else {
                            op2 = ror32(op2, rotate);
                            shifter_carry = (op2 >> 31) != 0u;
                        }
                    }
                }
            } else {
                const unsigned shift = (insn >> 7) & 31u;
                if (type == 0u) {
                    if (shift) {
                        shifter_carry = ((op2 >> (32u - shift)) & 1u) != 0;
                        op2 <<= shift;
                    }
                } else if (type == 1u) {
                    const unsigned amount = shift ? shift : 32u;
                    shifter_carry = ((op2 >> (amount - 1u)) & 1u) != 0;
                    op2 = amount == 32u ? 0u : op2 >> amount;
                } else if (type == 2u) {
                    const unsigned amount = shift ? shift : 32u;
                    shifter_carry = ((op2 >> (amount - 1u)) & 1u) != 0;
                    op2 = amount == 32u
                        ? ((op2 & 0x80000000u) ? 0xffffffffu : 0u)
                        : (uint32_t)((int32_t)op2 >> amount);
                } else {
                    if (shift == 0u) {
                        const bool old_carry = (c->cpsr & DDVM_ARM32_C) != 0;
                        shifter_carry = (op2 & 1u) != 0;
                        op2 = (op2 >> 1) | (old_carry ? 0x80000000u : 0u);
                    } else {
                        op2 = ror32(op2, shift);
                        shifter_carry = (op2 >> 31) != 0;
                    }
                }
            }
        }


        const uint32_t a = c->r[rn];
        uint32_t result = 0;
        bool write_result = true;
        bool arithmetic = false;
        bool carry = false;
        bool overflow = false;

        switch (opcode) {
        case 0x0: result = a & op2; break;                 /* AND */
        case 0x1: result = a ^ op2; break;                 /* EOR */
        case 0x2: result = a - op2; arithmetic = true; carry = a >= op2;
                  overflow = (((a ^ op2) & (a ^ result)) >> 31) != 0; break;
        case 0x3: result = op2 - a; arithmetic = true; carry = op2 >= a;
                  overflow = (((op2 ^ a) & (op2 ^ result)) >> 31) != 0; break; /* RSB */
        case 0x4: result = a + op2; arithmetic = true;
                  carry = (uint64_t)a + op2 > UINT32_MAX;
                  overflow = ((~(a ^ op2) & (a ^ result)) >> 31) != 0; break;
        case 0x5: { /* ADC */
            const uint32_t cin = (c->cpsr & DDVM_ARM32_C) != 0u;
            const uint64_t wide = (uint64_t)a + op2 + cin;
            const int64_t signed_wide = (int64_t)(int32_t)a +
                                        (int64_t)(int32_t)op2 + cin;
            result = (uint32_t)wide; arithmetic = true;
            carry = (wide >> 32) != 0u;
            overflow = signed_wide > INT32_MAX || signed_wide < INT32_MIN;
            break;
        }
        case 0x6: { /* SBC */
            const uint32_t borrow = (c->cpsr & DDVM_ARM32_C) ? 0u : 1u;
            const uint64_t subtrahend = (uint64_t)op2 + borrow;
            const int64_t signed_wide = (int64_t)(int32_t)a -
                                        (int64_t)(int32_t)op2 - borrow;
            result = (uint32_t)((uint64_t)a - subtrahend);
            arithmetic = true; carry = (uint64_t)a >= subtrahend;
            overflow = signed_wide > INT32_MAX || signed_wide < INT32_MIN;
            break;
        }
        case 0x7: { /* RSC */
            const uint32_t borrow = (c->cpsr & DDVM_ARM32_C) ? 0u : 1u;
            const uint64_t subtrahend = (uint64_t)a + borrow;
            const int64_t signed_wide = (int64_t)(int32_t)op2 -
                                        (int64_t)(int32_t)a - borrow;
            result = (uint32_t)((uint64_t)op2 - subtrahend);
            arithmetic = true; carry = (uint64_t)op2 >= subtrahend;
            overflow = signed_wide > INT32_MAX || signed_wide < INT32_MIN;
            break;
        }
        case 0x8: result = a & op2; write_result = false; break; /* TST */
        case 0x9: result = a ^ op2; write_result = false; break; /* TEQ */
        case 0xa: result = a - op2; write_result = false; arithmetic = true;
                  carry = a >= op2;
                  overflow = (((a ^ op2) & (a ^ result)) >> 31) != 0; break; /* CMP */
        case 0xb: result = a + op2; write_result = false; arithmetic = true;
                  carry = (uint64_t)a + op2 > UINT32_MAX;
                  overflow = ((~(a ^ op2) & (a ^ result)) >> 31) != 0; break; /* CMN */
        case 0xc: result = a | op2; break;                 /* ORR */
        case 0xd: result = op2; break;                     /* MOV */
        case 0xe: result = a & ~op2; break;                /* BIC */
        case 0xf: result = ~op2; break;                    /* MVN */
        default: return false;
        }

        if (write_result && rd == 15u && set_flags)
            return ddvm_arm32_exception_return(c, result & ~3u);
        if (write_result) c->r[rd] = result;
        if (set_flags || !write_result) {
            set_nz(c, result);
            if (arithmetic) {
                c->cpsr &= ~(DDVM_ARM32_C | DDVM_ARM32_V);
                if (carry) c->cpsr |= DDVM_ARM32_C;
                if (overflow) c->cpsr |= DDVM_ARM32_V;
            } else {
                c->cpsr = (c->cpsr & ~DDVM_ARM32_C) |
                          (shifter_carry ? DDVM_ARM32_C : 0u);
            }
        }
        return true;
    }

    /* B / BL. */
    if (((insn >> 25) & 7u) == 5u) {
        int32_t immediate24 = (int32_t)(insn & 0x00ffffffu);
        if (immediate24 & 0x00800000) immediate24 -= 0x01000000;
        const int32_t displacement = immediate24 * 4;
        if (insn & (1u << 24)) c->r[14] = c->r[15];
        c->r[15] = c->r[15] + 4u + (uint32_t)displacement;
        return true;
    }

    /* ARM single data transfer: immediate offset, pre/post-index, byte/word. */
    if (((insn >> 26) & 3u) == 1u) {
        const bool register_offset = (insn & (1u << 25)) != 0;
        const bool pre = (insn & (1u << 24)) != 0;
        const bool up = (insn & (1u << 23)) != 0;
        const bool byte = (insn & (1u << 22)) != 0;
        const bool writeback = (insn & (1u << 21)) != 0;
        const bool load = (insn & (1u << 20)) != 0;
        const unsigned rn = (insn >> 16) & 15u;
        const unsigned rd = (insn >> 12) & 15u;
        if (register_offset && (insn & (1u << 4))) return false;
        uint32_t offset = insn & 0xfffu;
        if (register_offset) {
            const unsigned rm = insn & 15u;
            const unsigned shift = (insn >> 7) & 31u;
            const uint32_t rm_value = rm == 15u ? pc + 8u : c->r[rm];
            offset = rm_value << shift;
        }
        /* In A32 state, PC reads as the current instruction address + 8. */
        const uint32_t base = rn == 15u ? pc + 8u : c->r[rn];
        const uint32_t adjusted = up ? base + offset : base - offset;
        const uint32_t address = pre ? adjusted : base;
        const unsigned width = byte ? 1u : 4u;
        const ddvm_access data_access = load ? DDVM_ACCESS_READ : DDVM_ACCESS_WRITE;
        if (!check_data_alignment(c, address, width, data_access, pc))
            return true;
        if (load) {
            uint32_t value;
            uint32_t physical;
            if (!translate_cpu_address(c, address, DDVM_MMU_READ, &physical)) {
                (void)ddvm_arm32_raise_data_abort(c, pc);
                return true;
            }
            const bool unaligned = (address & (width - 1u)) != 0u;
            const bool read_ok = unaligned && width > 1u &&
                (c->mmu_sctlr & DDVM_ARM32_SCTLR_U)
                ? ddvm_bus_read_unaligned_ram(&c->bus, physical, width, &value)
                : ddvm_bus_read(&c->bus, physical, width, DDVM_ACCESS_READ,
                                &value);
            if (!read_ok) {
                record_cpu_bus_fault(c, address, DDVM_ACCESS_READ, width);
                (void)ddvm_arm32_raise_data_abort(c, pc);
                return true;
            }
            c->r[rd] = value;
        } else {
            uint32_t physical;
            if (!translate_cpu_address(c, address, DDVM_MMU_WRITE, &physical)) {
                (void)ddvm_arm32_raise_data_abort(c, pc);
                return true;
            }
            const bool unaligned = (address & (width - 1u)) != 0u;
            const bool write_ok = unaligned && width > 1u &&
                (c->mmu_sctlr & DDVM_ARM32_SCTLR_U)
                ? ddvm_bus_write_unaligned_ram(&c->bus, physical, width, c->r[rd])
                : ddvm_bus_write(&c->bus, physical, width, c->r[rd]);
            if (!write_ok) {
                record_cpu_bus_fault(c, address, DDVM_ACCESS_WRITE, width);
                (void)ddvm_arm32_raise_data_abort(c, pc);
                return true;
            }
        }
        if (!pre || writeback) c->r[rn] = adjusted;
        return true;
    }

    /* SWI/SVC enters Supervisor mode and branches to vector 0x08. */
    if ((insn & 0x0f000000u) == 0x0f000000u) {
        c->svc_immediate = insn & 0x00ffffffu;
        return exception_entry(c, DDVM_ARM32_MODE_SVC, 0x08u, pc + 4u);
    }

    /* An unallocated encoding enters the Undefined Instruction vector. */
    return ddvm_arm32_raise_undefined(c, pc);
}
