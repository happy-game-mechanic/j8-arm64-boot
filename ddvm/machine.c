#include "machine.h"
#include "fs_policy.h"

#include <stdlib.h>
#include <stdlib.h>
#include <string.h>

static const uint32_t ddvm_vb1_firmware_rom[DDVM_MACHINE_VB1_FIRMWARE_SIZE / 4u] = {
    [0] = UINT32_C(0xea000006),
    [1] = UINT32_C(0xeafffffe), [2] = UINT32_C(0xeafffffe),
    [3] = UINT32_C(0xeafffffe), [4] = UINT32_C(0xeafffffe),
    [5] = UINT32_C(0xeafffffe), [6] = UINT32_C(0xeafffffe),
    [7] = UINT32_C(0xeafffffe),
    [8] = UINT32_C(0xe59fd008), /* LDR sp, [pc, #8] */
    [9] = UINT32_C(0xe59f0008), /* LDR r0, [pc, #8] */
    [10] = UINT32_C(0xe12fff10), /* BX r0 */
    [12] = DDVM_MACHINE_VB1_FIRMWARE_STACK_TOP,
    [13] = DDVM_MACHINE_VB1_FIRMWARE_RAM_ENTRY
};

static bool valid_irq(unsigned irq) {
    return irq < 32u;
}

static bool valid_region(uint32_t base, uint32_t size) {
    return size != 0u &&
           (uint64_t)base + size <= UINT64_C(0x100000000);
}

static bool overlaps(uint32_t a, uint32_t as, uint32_t b, uint32_t bs) {
    return (uint64_t)a < (uint64_t)b + bs &&
           (uint64_t)b < (uint64_t)a + as;
}

static bool config_valid(const ddvm_machine_config *config, uint32_t entry) {
    if (!config || !config->ram || config->ram_size < 4u ||
        config->ram_size > UINT32_MAX ||
        ((config->bin_ram == NULL) != (config->bin_ram_size == 0u)) ||
        ((config->exec_ram == NULL) != (config->exec_ram_size == 0u)) ||
        (config->bin_ram_size > UINT32_MAX) ||
        (config->bin_ram && !valid_region(config->bin_ram_base,
                                           (uint32_t)config->bin_ram_size)) ||
        (!config->bin_ram && config->bin_ram_base != 0u) ||
        (config->exec_ram_size > UINT32_MAX) ||
        (config->exec_ram && !valid_region(config->exec_ram_base,
                                            (uint32_t)config->exec_ram_size)) ||
        (!config->exec_ram && config->exec_ram_base != 0u) ||
        ((config->block_storage == NULL) != (config->block_storage_size == 0u)) ||
        (config->block_storage != NULL &&
         (config->block_storage_size < DDVM_BLOCK_SECTOR_SIZE ||
          config->block_storage_size % DDVM_BLOCK_SECTOR_SIZE != 0u ||
          config->block_storage_size / DDVM_BLOCK_SECTOR_SIZE > UINT32_MAX ||
          config->block_read != NULL || config->block_sector_count != 0u ||
          config->block_read_context != NULL)) ||
        (config->block_read != NULL &&
         (config->block_storage != NULL || config->block_storage_size != 0u ||
          config->block_sector_count == 0u || config->block_read_context == NULL)) ||
        (config->block_read == NULL &&
         (config->block_sector_count != 0u || config->block_read_context != NULL)) ||
        !valid_region(config->ram_base, (uint32_t)config->ram_size) ||
        !valid_region(config->timer_base, DDVM_MACHINE_TIMER_SIZE) ||
        !valid_region(config->irqc_base, DDVM_MACHINE_IRQC_SIZE) ||
        !valid_region(config->uart_base, DDVM_MACHINE_UART_SIZE) ||
         (config->network_base != 0u &&
          (!valid_region(config->network_base, DDVM_NET_MMIO_SIZE) ||
           !valid_irq(config->network_irq) ||
           config->network_irq == config->timer_irq ||
           config->network_irq == config->uart_irq)) ||
        !valid_region(DDVM_MACHINE_PL011_UART_BASE, DDVM_MACHINE_PL011_UART_SIZE) ||
        !valid_irq(config->timer_irq) || !valid_irq(config->uart_irq) ||
        config->timer_irq == config->uart_irq || (entry & 3u) != 0u ||
        (config->vb1_firmware_enabled
             ? (entry != DDVM_MACHINE_VB1_RESET_ENTRY ||
                config->ram_base != DDVM_MACHINE_VB1_RAM_BASE ||
                config->ram_size != DDVM_MACHINE_VB1_RAM_SIZE)
             : (entry < config->ram_base ||
                (uint64_t)entry + 4u > (uint64_t)config->ram_base + config->ram_size)))
        return false;

    /* The VB1 GIC windows are reserved even while legacy devices coexist. */
    if (overlaps(config->ram_base, (uint32_t)config->ram_size,
                 DDVM_MACHINE_GICD_BASE, DDVM_GICV2_DISTRIBUTOR_SIZE) ||
        overlaps(config->ram_base, (uint32_t)config->ram_size,
                 DDVM_MACHINE_GICC_BASE, DDVM_GICV2_CPU_INTERFACE_SIZE) ||
        overlaps(config->timer_base, DDVM_MACHINE_TIMER_SIZE,
                 DDVM_MACHINE_GICD_BASE, DDVM_GICV2_DISTRIBUTOR_SIZE) ||
        overlaps(config->timer_base, DDVM_MACHINE_TIMER_SIZE,
                 DDVM_MACHINE_GICC_BASE, DDVM_GICV2_CPU_INTERFACE_SIZE) ||
        overlaps(config->irqc_base, DDVM_MACHINE_IRQC_SIZE,
                 DDVM_MACHINE_GICD_BASE, DDVM_GICV2_DISTRIBUTOR_SIZE) ||
        overlaps(config->irqc_base, DDVM_MACHINE_IRQC_SIZE,
                 DDVM_MACHINE_GICC_BASE, DDVM_GICV2_CPU_INTERFACE_SIZE) ||
        overlaps(config->uart_base, DDVM_MACHINE_UART_SIZE,
                 DDVM_MACHINE_GICD_BASE, DDVM_GICV2_DISTRIBUTOR_SIZE) ||
        overlaps(config->uart_base, DDVM_MACHINE_UART_SIZE,
                 DDVM_MACHINE_GICC_BASE, DDVM_GICV2_CPU_INTERFACE_SIZE) ||
        overlaps(DDVM_MACHINE_PL011_UART_BASE, DDVM_MACHINE_PL011_UART_SIZE,
                 DDVM_MACHINE_GICD_BASE, DDVM_GICV2_DISTRIBUTOR_SIZE) ||
        overlaps(DDVM_MACHINE_PL011_UART_BASE, DDVM_MACHINE_PL011_UART_SIZE,
                 DDVM_MACHINE_GICC_BASE, DDVM_GICV2_CPU_INTERFACE_SIZE))
        return false;

    if (config->network_base != 0u &&
        (overlaps(config->network_base, DDVM_NET_MMIO_SIZE,
                  DDVM_MACHINE_GICD_BASE, DDVM_GICV2_DISTRIBUTOR_SIZE) ||
         overlaps(config->network_base, DDVM_NET_MMIO_SIZE,
                  DDVM_MACHINE_GICC_BASE, DDVM_GICV2_CPU_INTERFACE_SIZE)))
        return false;

    if (config->bin_ram &&
        (overlaps(config->bin_ram_base, (uint32_t)config->bin_ram_size,
                  DDVM_MACHINE_GICD_BASE, DDVM_GICV2_DISTRIBUTOR_SIZE) ||
         overlaps(config->bin_ram_base, (uint32_t)config->bin_ram_size,
                  DDVM_MACHINE_GICC_BASE, DDVM_GICV2_CPU_INTERFACE_SIZE)))
        return false;
    if (config->exec_ram &&
        (overlaps(config->exec_ram_base, (uint32_t)config->exec_ram_size,
                  DDVM_MACHINE_GICD_BASE, DDVM_GICV2_DISTRIBUTOR_SIZE) ||
         overlaps(config->exec_ram_base, (uint32_t)config->exec_ram_size,
                  DDVM_MACHINE_GICC_BASE, DDVM_GICV2_CPU_INTERFACE_SIZE)))
        return false;

    const uint32_t ram_size = (uint32_t)config->ram_size;
    const uint32_t bin_ram_size = (uint32_t)config->bin_ram_size;
    const uint32_t exec_ram_size = (uint32_t)config->exec_ram_size;
    if (config->bin_ram &&
        (overlaps(config->ram_base, ram_size, config->bin_ram_base, bin_ram_size) ||
         overlaps(config->bin_ram_base, bin_ram_size, config->timer_base, DDVM_MACHINE_TIMER_SIZE) ||
         overlaps(config->bin_ram_base, bin_ram_size, config->irqc_base, DDVM_MACHINE_IRQC_SIZE) ||
         overlaps(config->bin_ram_base, bin_ram_size, config->uart_base, DDVM_MACHINE_UART_SIZE) ||
         overlaps(config->bin_ram_base, bin_ram_size, DDVM_MACHINE_PL011_UART_BASE, DDVM_MACHINE_PL011_UART_SIZE)))
        return false;
    if (config->network_base != 0u &&
        (overlaps(config->network_base, DDVM_NET_MMIO_SIZE,
                  config->ram_base, ram_size) ||
         overlaps(config->network_base, DDVM_NET_MMIO_SIZE,
                  config->timer_base, DDVM_MACHINE_TIMER_SIZE) ||
         overlaps(config->network_base, DDVM_NET_MMIO_SIZE,
                  config->irqc_base, DDVM_MACHINE_IRQC_SIZE) ||
         overlaps(config->network_base, DDVM_NET_MMIO_SIZE,
                  config->uart_base, DDVM_MACHINE_UART_SIZE) ||
         overlaps(config->network_base, DDVM_NET_MMIO_SIZE,
                  DDVM_MACHINE_PL011_UART_BASE, DDVM_MACHINE_PL011_UART_SIZE) ||
         (config->vb1_firmware_enabled &&
          overlaps(config->network_base, DDVM_NET_MMIO_SIZE,
                   DDVM_MACHINE_VB1_FIRMWARE_BASE,
                   DDVM_MACHINE_VB1_FIRMWARE_SIZE)) ||
         (config->bin_ram && overlaps(config->network_base, DDVM_NET_MMIO_SIZE,
                  config->bin_ram_base, bin_ram_size)) ||
         (config->exec_ram && overlaps(config->network_base, DDVM_NET_MMIO_SIZE,
                  config->exec_ram_base, exec_ram_size))))
        return false;

    if (config->exec_ram &&
        (exec_ram_size <= DDVM_MACHINE_EXEC_STACK_SIZE ||
         overlaps(config->exec_ram_base, exec_ram_size, config->ram_base, ram_size) ||
         (config->bin_ram && overlaps(config->exec_ram_base, exec_ram_size,
                                      config->bin_ram_base, bin_ram_size)) ||
         overlaps(config->exec_ram_base, exec_ram_size, config->timer_base, DDVM_MACHINE_TIMER_SIZE) ||
         overlaps(config->exec_ram_base, exec_ram_size, config->irqc_base, DDVM_MACHINE_IRQC_SIZE) ||
         overlaps(config->exec_ram_base, exec_ram_size, config->uart_base, DDVM_MACHINE_UART_SIZE) ||
         overlaps(config->exec_ram_base, exec_ram_size, DDVM_MACHINE_PL011_UART_BASE, DDVM_MACHINE_PL011_UART_SIZE)))
        return false;
    return !overlaps(config->ram_base, ram_size, DDVM_MACHINE_PL011_UART_BASE,
                     DDVM_MACHINE_PL011_UART_SIZE) &&
           !overlaps(config->timer_base, DDVM_MACHINE_TIMER_SIZE,
                     DDVM_MACHINE_PL011_UART_BASE, DDVM_MACHINE_PL011_UART_SIZE) &&
           !overlaps(config->irqc_base, DDVM_MACHINE_IRQC_SIZE,
                     DDVM_MACHINE_PL011_UART_BASE, DDVM_MACHINE_PL011_UART_SIZE) &&
           !overlaps(config->uart_base, DDVM_MACHINE_UART_SIZE,
                     DDVM_MACHINE_PL011_UART_BASE, DDVM_MACHINE_PL011_UART_SIZE) &&
           !overlaps(config->ram_base, ram_size, config->timer_base,
                     DDVM_MACHINE_TIMER_SIZE) &&
           !overlaps(config->ram_base, ram_size, config->irqc_base,
                     DDVM_MACHINE_IRQC_SIZE) &&
           !overlaps(config->ram_base, ram_size, config->uart_base,
                     DDVM_MACHINE_UART_SIZE) &&
           !overlaps(config->timer_base, DDVM_MACHINE_TIMER_SIZE,
                     config->irqc_base, DDVM_MACHINE_IRQC_SIZE) &&
           !overlaps(config->timer_base, DDVM_MACHINE_TIMER_SIZE,
                     config->uart_base, DDVM_MACHINE_UART_SIZE) &&
           !overlaps(config->irqc_base, DDVM_MACHINE_IRQC_SIZE,
                     config->uart_base, DDVM_MACHINE_UART_SIZE);
}

bool ddvm_machine_config_init_vb1(ddvm_machine_config *config,
                                  void *ram, size_t ram_size) {
    if (!config || !ram || ram_size != DDVM_MACHINE_VB1_RAM_SIZE)
        return false;

    memset(config, 0, sizeof(*config));
    config->ram = ram;
    config->ram_size = ram_size;
    config->vb1_firmware_enabled = true;
    config->ram_base = DDVM_MACHINE_VB1_RAM_BASE;
    /* Legacy diagnostic MMIO remains isolated in a compatibility window. */
    config->timer_base = DDVM_MACHINE_VB1_COMPAT_TIMER_BASE;
    config->irqc_base = DDVM_MACHINE_VB1_COMPAT_IRQC_BASE;
    config->uart_base = DDVM_MACHINE_VB1_COMPAT_UART_BASE;
    config->timer_irq = 4u;
    config->uart_irq = 5u;
    config->network_base = DDVM_MACHINE_VB1_COMPAT_NETWORK_BASE;
    config->network_irq = DDVM_MACHINE_VB1_COMPAT_NETWORK_IRQ;
    return true;
}

bool ddvm_machine_init(ddvm_machine *machine,
                       const ddvm_machine_config *config, uint32_t entry) {
    if (!machine || !config_valid(config, entry))
        return false;

    memset(machine, 0, sizeof(*machine));
    ddvm_ramfs_init(&machine->ramfs);
    if (config->block_storage &&
        !ddvm_block_device_init(&machine->block_device, config->block_storage,
                                config->block_storage_size))
        return false;
    if (config->block_read &&
        !ddvm_block_device_init_reader(&machine->block_device,
            config->block_sector_count, config->block_read_context,
            config->block_read))
        return false;
    if (machine->block_device.initialized) {
        uint32_t first_sector = 0u, sector_count = 0u;
        bool found = ddvm_mbr_find_linux_partition_index(&machine->block_device,
            config->root_partition_index, &first_sector, &sector_count);
        if (!found && config->root_partition_index == 0u)
            found = ddvm_gpt_find_linux_partition(&machine->block_device,
                                                   &first_sector, &sector_count);
        if (found) {
            if (ddvm_block_device_init_view(&machine->partition_device,
                                               &machine->block_device,
                                               first_sector, sector_count))
                machine->filesystem_mounted =
                    ddvm_ext2_mount(&machine->ext2_fs,
                                    &machine->partition_device);
        } else if (config->root_partition_index == 0u) {
            /* Preserve support for unpartitioned ext2 test images, but never
             * mistake stale sectors before a selected root partition for /. */
            machine->filesystem_mounted =
                ddvm_ext2_mount(&machine->ext2_fs, &machine->block_device);
        }
    }
    if (!ddvm_bus_init(&machine->cpu.bus) ||
        (config->vb1_firmware_enabled &&
         !ddvm_bus_map_ram(&machine->cpu.bus, DDVM_MACHINE_VB1_FIRMWARE_BASE,
                           (void *)ddvm_vb1_firmware_rom,
                           DDVM_MACHINE_VB1_FIRMWARE_SIZE,
                           DDVM_MEM_READ | DDVM_MEM_EXEC)) ||
        !ddvm_bus_map_ram(&machine->cpu.bus, config->ram_base, config->ram,
                          (uint32_t)config->ram_size,
                          DDVM_MACHINE_RAM_PERMISSIONS))
        return false;
    if (config->bin_ram &&
        !ddvm_bus_map_ram(&machine->cpu.bus, config->bin_ram_base,
                          config->bin_ram, (uint32_t)config->bin_ram_size,
                          DDVM_MACHINE_RAM_PERMISSIONS))
        return false;

    if (config->exec_ram &&
        !ddvm_bus_map_ram(&machine->cpu.bus, config->exec_ram_base,
                          config->exec_ram, (uint32_t)config->exec_ram_size,
                          DDVM_MACHINE_RAM_PERMISSIONS)) return false;

    ddvm_irqc_init(&machine->irqc);
    ddvm_timer_init(&machine->timer, &machine->irqc, config->timer_irq);
    ddvm_uart_init(&machine->uart, &machine->irqc, config->uart_irq,
                   config->uart_tx_context, config->uart_tx);
    if (config->network_base != 0u)
        ddvm_net_controller_init(&machine->network, &machine->irqc,
                                 config->network_irq);

    if (!ddvm_devices_map(&machine->cpu.bus, &machine->timer, &machine->irqc,
                          config->timer_base, config->irqc_base) ||
        !ddvm_uart_map(&machine->cpu.bus, &machine->uart, config->uart_base) ||
        !ddvm_uart_map_pl011(&machine->cpu.bus, &machine->uart,
                             DDVM_MACHINE_PL011_UART_BASE))
        return false;
    if (config->network_base != 0u &&
        !ddvm_net_controller_map(&machine->cpu.bus, &machine->network,
                                 config->network_base))
        return false;

    ddvm_gicv2_init(&machine->gicv2);
    if (!ddvm_gicv2_map(&machine->cpu.bus, &machine->gicv2,
                        DDVM_MACHINE_GICD_BASE, DDVM_MACHINE_GICC_BASE))
        return false;

    machine->exec_ram = config->exec_ram;
    machine->exec_ram_base = config->exec_ram_base;
    machine->exec_ram_size = (uint32_t)config->exec_ram_size;
    machine->reset_entry = entry;
    machine->vb1_firmware_enabled = config->vb1_firmware_enabled;
    machine->firmware.status = config->vb1_firmware_enabled
        ? DDVM_FIRMWARE_RESET : DDVM_FIRMWARE_DISABLED;
    machine->firmware.handoff_entry = config->vb1_firmware_enabled
        ? DDVM_MACHINE_VB1_FIRMWARE_RAM_ENTRY : 0u;
    machine->firmware.initial_stack = config->vb1_firmware_enabled
        ? DDVM_MACHINE_VB1_FIRMWARE_STACK_TOP : 0u;
    machine->firmware.boot_attempts = config->vb1_firmware_enabled ? 1u : 0u;
    machine->timer_base = config->timer_base;
    machine->irqc_base = config->irqc_base;
    machine->uart_base = config->uart_base;
    machine->network_base = config->network_base;
    machine->timer_irq = config->timer_irq;
    machine->uart_irq = config->uart_irq;
    machine->network_irq = config->network_irq;
    machine->uart_tx_context = config->uart_tx_context;
    machine->uart_tx = config->uart_tx;
    machine->guest_io_context = config->guest_io_context;
    machine->guest_write = config->guest_write;
    machine->initialized = true;
    if (machine->vb1_firmware_enabled)
        ddvm_arm32_reset_vb1(&machine->cpu);
    else
        ddvm_arm32_reset(&machine->cpu, entry);
    machine->running = true;
    return true;
}

bool ddvm_machine_load_flat_image(ddvm_machine *machine, const void *image,
                                  size_t image_size, uint32_t load_address,
                                  uint32_t entry_offset) {
    if (!machine || !machine->initialized || machine->running || !image ||
        image_size < 4u || image_size > UINT32_MAX ||
        (load_address & 3u) != 0u || (entry_offset & 3u) != 0u ||
        entry_offset > image_size || image_size - entry_offset < 4u ||
        (uint64_t)load_address + image_size > UINT64_C(0x100000000))
        return false;

    ddvm_memory_region *ram_region = NULL;
    for (size_t i = 0; i < machine->cpu.bus.region_count; ++i) {
        ddvm_memory_region *region = &machine->cpu.bus.regions[i];
        if (region->ram && load_address >= region->base &&
            (uint64_t)load_address + image_size <=
                (uint64_t)region->base + region->size &&
            (region->permissions & (DDVM_MEM_WRITE | DDVM_MEM_EXEC)) ==
                (DDVM_MEM_WRITE | DDVM_MEM_EXEC)) {
            ram_region = region;
            break;
        }
    }
    if (!ram_region)
        return false;

    const uint32_t entry = load_address + entry_offset;
    if ((entry & 3u) != 0u)
        return false;

    /* All validation is complete before guest RAM is modified. */
    memcpy(ram_region->ram + (load_address - ram_region->base),
           image, image_size);
    machine->image_load_address = load_address;
    machine->image_size = (uint32_t)image_size;
    machine->reset_entry = entry;
    return true;
}


bool ddvm_machine_load_bin32(ddvm_machine *machine, const void *image,
                             size_t image_size) {
    return ddvm_machine_load_flat_image(machine, image, image_size,
                                        DDVM_BIN32_LOAD_ADDRESS,
                                        DDVM_BIN32_ENTRY_OFFSET);
}

static uint16_t read_le16(const uint8_t *p) {
    return (uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8);
}

static uint32_t read_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

typedef struct {
    uint32_t offset, address, file_size, memory_size, flags;
} ddvm_elf_segment;

static ddvm_memory_region *find_load_ram(ddvm_machine *machine,
                                         uint32_t address, uint32_t size,
                                         bool executable) {
    const uint64_t end = (uint64_t)address + size;
    for (size_t i = 0; i < machine->cpu.bus.region_count; ++i) {
        ddvm_memory_region *region = &machine->cpu.bus.regions[i];
        if (region->ram && address >= region->base &&
            end <= (uint64_t)region->base + region->size &&
            (region->permissions & DDVM_MEM_WRITE) != 0u &&
            (!executable || (region->permissions & DDVM_MEM_EXEC) != 0u))
            return region;
    }
    return NULL;
}

static bool load_elf32(ddvm_machine *machine, const void *image,
                         size_t image_size, bool executable_region) {
    const uint8_t *bytes = (const uint8_t *)image;
    ddvm_elf_segment segments[32];
    size_t segment_count = 0u;
    uint32_t entry, lowest = UINT32_MAX;
    uint64_t highest = 0u;
    bool entry_executable = false;
    const bool region_ready = machine && machine->exec_ram &&
        machine->exec_ram_size > DDVM_MACHINE_EXEC_STACK_SIZE;

    if (!machine || !machine->initialized ||
        (executable_region ? (!machine->running || !region_ready || machine->exec_program_active)
                           : machine->running) ||
        !bytes || image_size < 52u || image_size > UINT32_MAX ||
        bytes[0] != 0x7fu || bytes[1] != 'E' || bytes[2] != 'L' ||
        bytes[3] != 'F' || bytes[4] != 1u || bytes[5] != 1u ||
        bytes[6] != 1u || read_le16(bytes + 16u) != 2u ||
        read_le16(bytes + 18u) != 40u || read_le32(bytes + 20u) != 1u ||
        read_le16(bytes + 40u) != 52u ||
        read_le16(bytes + 42u) != 32u)
        return false;

    entry = read_le32(bytes + 24u);
    const uint32_t phoff = read_le32(bytes + 28u);
    const uint16_t phnum = read_le16(bytes + 44u);
    const uint64_t exec_limit = executable_region
        ? (uint64_t)machine->exec_ram_base + machine->exec_ram_size -
              DDVM_MACHINE_EXEC_STACK_SIZE
        : UINT64_C(0x100000000);
    if ((entry & 3u) != 0u || phnum == 0u || phnum > 32u ||
        (uint64_t)phoff + (uint64_t)phnum * 32u > image_size)
        return false;

    for (uint16_t i = 0; i < phnum; ++i) {
        const uint8_t *ph = bytes + phoff + (size_t)i * 32u;
        if (read_le32(ph) != 1u) continue;
        const uint32_t offset = read_le32(ph + 4u);
        const uint32_t vaddr = read_le32(ph + 8u);
        const uint32_t paddr = read_le32(ph + 12u);
        const uint32_t filesz = read_le32(ph + 16u);
        const uint32_t memsz = read_le32(ph + 20u);
        const uint32_t flags = read_le32(ph + 24u);
        const uint32_t align = read_le32(ph + 28u);
        const uint64_t segment_end = (uint64_t)vaddr + memsz;
        if (filesz > memsz || (uint64_t)offset + filesz > image_size ||
            segment_end > UINT64_C(0x100000000) || vaddr != paddr ||
            (align > 1u && ((align & (align - 1u)) != 0u ||
             (offset & (align - 1u)) != (vaddr & (align - 1u)))) ||
            (memsz != 0u && (!find_load_ram(machine, vaddr, memsz,
                                             (flags & 1u) != 0u) ||
             (executable_region &&
              (vaddr < machine->exec_ram_base || segment_end > exec_limit)))))
            return false;
        if (memsz == 0u) continue;
        if (segment_count >= sizeof(segments) / sizeof(segments[0])) return false;
        for (size_t j = 0; j < segment_count; ++j) {
            const uint64_t other_end =
                (uint64_t)segments[j].address + segments[j].memory_size;
            if ((uint64_t)vaddr < other_end &&
                (uint64_t)segments[j].address < segment_end) return false;
        }
        segments[segment_count++] = (ddvm_elf_segment){offset,vaddr,filesz,memsz,flags};
        if (vaddr < lowest) lowest = vaddr;
        if (segment_end > highest) highest = segment_end;
        if ((flags & 1u) != 0u && entry >= vaddr &&
            (uint64_t)entry + 4u <= (uint64_t)vaddr + filesz)
            entry_executable = true;
    }
    if (segment_count == 0u || !entry_executable ||
        highest - lowest > UINT32_MAX ||
        (executable_region &&
         (entry < machine->exec_ram_base || (uint64_t)entry + 4u > exec_limit)))
        return false;
    for (size_t i = 0; i < segment_count; ++i) {
        const ddvm_elf_segment *segment = &segments[i];
        if (!find_load_ram(machine, segment->address, segment->memory_size,
                           (segment->flags & 1u) != 0u)) return false;
    }
    for (size_t i = 0; i < segment_count; ++i) {
        const ddvm_elf_segment *segment = &segments[i];
        ddvm_memory_region *region = find_load_ram(machine, segment->address,
            segment->memory_size, (segment->flags & 1u) != 0u);
        uint8_t *destination = region->ram + (segment->address - region->base);
        memcpy(destination, bytes + segment->offset, segment->file_size);
        memset(destination + segment->file_size, 0,
               segment->memory_size - segment->file_size);
    }
    if (executable_region) {
        machine->exec_entry = entry;
    } else {
        machine->image_load_address = lowest;
        machine->image_size = (uint32_t)(highest - lowest);
        machine->elf_entry = entry;
        machine->reset_entry = entry;
    }
    return true;
}

bool ddvm_machine_load_elf32(ddvm_machine *machine, const void *image,
                              size_t image_size) {
    return load_elf32(machine, image, image_size, false);
}

bool ddvm_machine_load_exec_elf32(ddvm_machine *machine, const void *image,
                                   size_t image_size) {
    if (image_size > DDVM_GUEST_EXEC_MAX_IMAGE_SIZE) return false;
    return load_elf32(machine, image, image_size, true);
}

void ddvm_machine_reset(ddvm_machine *machine) {
    if (!machine || !machine->initialized)
        return;

    const uint32_t firmware_attempts = machine->vb1_firmware_enabled
        ? machine->firmware.boot_attempts + 1u : 0u;
    ddvm_ramfs_init(&machine->ramfs);
    machine->caller_context_depth = 0u;
    machine->exec_program_active = false;
    machine->firmware.boot_image_loaded = false;
    memset(machine->caller_context_exec, 0, sizeof(machine->caller_context_exec));

    ddvm_irqc_init(&machine->irqc);
    ddvm_gicv2_init(&machine->gicv2);
    ddvm_timer_init(&machine->timer, &machine->irqc, machine->timer_irq);
    ddvm_uart_init(&machine->uart, &machine->irqc, machine->uart_irq,
                   machine->uart_tx_context, machine->uart_tx);
    if (machine->network_base != 0u)
        ddvm_net_controller_init(&machine->network, &machine->irqc,
                                 machine->network_irq);
    if (machine->vb1_firmware_enabled)
        ddvm_arm32_reset_vb1(&machine->cpu);
    else
        ddvm_arm32_reset(&machine->cpu, machine->reset_entry);
    /* Non-firmware profiles retain the legacy host-established stack.
     * VB1 firmware must establish SP itself before the RAM handoff. */
    if (!machine->vb1_firmware_enabled) {
        uint64_t stack_end = 0u;
        for (size_t i = 0; i < machine->cpu.bus.region_count; ++i) {
            const ddvm_memory_region *region = &machine->cpu.bus.regions[i];
            if (region->ram) {
                stack_end = (uint64_t)region->base + region->size;
                break;
            }
        }
        if (stack_end != 0u)
            machine->cpu.r[13] = (uint32_t)(stack_end & ~UINT64_C(7));
    }
    machine->firmware.status = machine->vb1_firmware_enabled
        ? DDVM_FIRMWARE_RESET : DDVM_FIRMWARE_DISABLED;
    machine->firmware.failure = DDVM_FIRMWARE_FAILURE_NONE;
    machine->firmware.post_status = DDVM_FIRMWARE_POST_NOT_RUN;
    machine->firmware.post_checks = 0u;
    machine->firmware.post_failure = DDVM_FIRMWARE_POST_FAILURE_NONE;
    machine->firmware.boot_device_status =
        DDVM_FIRMWARE_BOOT_DEVICE_NOT_SCANNED;
    machine->firmware.boot_partition_scheme =
        DDVM_FIRMWARE_BOOT_PARTITION_NONE;
    machine->firmware.boot_target = DDVM_FIRMWARE_BOOT_TARGET_NONE;
    machine->firmware.boot_partition_first_sector = 0u;
    machine->firmware.boot_partition_sector_count = 0u;
    machine->firmware.handoff_entry = machine->vb1_firmware_enabled
        ? DDVM_MACHINE_VB1_FIRMWARE_RAM_ENTRY : 0u;
    machine->firmware.initial_stack = machine->vb1_firmware_enabled
        ? DDVM_MACHINE_VB1_FIRMWARE_STACK_TOP : 0u;
    machine->firmware.boot_attempts = firmware_attempts;
    machine->last_exception = DDVM_MACHINE_EXCEPTION_NONE;
    machine->last_exception_address = 0u;
    machine->exit_status = 0u;
    machine->generic_timer_fractional_numerator = 0u;
    machine->stop_reason = DDVM_STOP_NONE;
    machine->running = true;
}

bool ddvm_machine_start(ddvm_machine *machine) {
    if (!machine || !machine->initialized)
        return false;
    ddvm_machine_reset(machine);
    return true;
}

void ddvm_machine_stop(ddvm_machine *machine) {
    if (!machine || !machine->initialized)
        return;
    machine->cpu.halted = true;
    machine->running = false;
    ddvm_ramfs_init(&machine->ramfs);
    if (machine->stop_reason == DDVM_STOP_NONE) machine->stop_reason = DDVM_STOP_REQUESTED;
}

static void sync_irq(ddvm_machine *machine) {
    const uint64_t virtual_timer_irq = UINT64_C(1) << 27;
    const uint64_t physical_timer_irq = UINT64_C(1) << 30;
    if (ddvm_arm32_generic_timer_virtual_irq_asserted(&machine->cpu))
        machine->gicv2.pending |= virtual_timer_irq;
    else
        machine->gicv2.pending &= ~virtual_timer_irq;
    if (ddvm_arm32_generic_timer_irq_asserted(&machine->cpu))
        machine->gicv2.pending |= physical_timer_irq;
    else
        machine->gicv2.pending &= ~physical_timer_irq;
    ddvm_arm32_set_irq_line(&machine->cpu,
        ddvm_irqc_irq_asserted(&machine->irqc) ||
        ddvm_gicv2_irq_asserted(&machine->gicv2));
}

static void capture_exception(ddvm_machine *machine, uint32_t old_mode,
                              uint32_t old_pc) {
    const uint32_t mode = machine->cpu.cpsr & DDVM_ARM32_MODE_MASK;
    const uint32_t vector = machine->cpu.r[15];
    /* The core has already decoded the SVC and entered vector 0x08.
       Do not refetch the caller instruction here: the caller may be in a
       protected guest mapping even though the exception itself is valid. */
    const bool svc_entry = mode == DDVM_ARM32_MODE_SVC && vector == 0x08u;
    if (mode == old_mode && !svc_entry)
        return;

    if (svc_entry) {
        machine->last_exception = DDVM_MACHINE_EXCEPTION_SVC;
        machine->last_exception_address = old_pc;
    } else if (mode == DDVM_ARM32_MODE_UND && vector == 0x04u) {
        machine->last_exception = DDVM_MACHINE_EXCEPTION_UNDEFINED;
        machine->last_exception_address = old_pc;
    } else if (mode == DDVM_ARM32_MODE_IRQ && vector == 0x18u) {
        machine->last_exception = DDVM_MACHINE_EXCEPTION_IRQ;
        machine->last_exception_address = old_pc;
    } else if (mode == DDVM_ARM32_MODE_ABT && vector == 0x0cu) {
        machine->last_exception = DDVM_MACHINE_EXCEPTION_PREFETCH_ABORT;
        machine->last_exception_address = machine->cpu.mmu_ifar;
    } else if (mode == DDVM_ARM32_MODE_ABT && vector == 0x10u) {
        machine->last_exception = DDVM_MACHINE_EXCEPTION_DATA_ABORT;
        machine->last_exception_address = machine->cpu.mmu_dfar;
    }
}


static bool guest_ram_range(ddvm_machine *machine, uint32_t address,
                            size_t length, bool write) {
    if (length == 0u) return true;
    const uint64_t end = (uint64_t)address + length;
    if (end > UINT64_C(0x100000000)) return false;
    for (size_t i = 0; i < machine->cpu.bus.region_count; ++i) {
        ddvm_memory_region *region = &machine->cpu.bus.regions[i];
        const uint8_t permission = write ? DDVM_MEM_WRITE : DDVM_MEM_READ;
        if (region->ram && address >= region->base &&
            end <= (uint64_t)region->base + region->size &&
            (region->permissions & permission) != 0u) return true;
    }
    return false;
}


static bool guest_copy_string(ddvm_machine *machine, uint32_t address,
                              char *destination, size_t capacity) {
    if (!destination || capacity == 0u) return false;
    for (size_t i = 0; i < capacity; ++i) {
        uint32_t value = 0u;
        if ((uint64_t)address + i > UINT32_MAX ||
            !guest_ram_range(machine, address + (uint32_t)i, 1u, false) ||
            !ddvm_bus_read(&machine->cpu.bus, address + (uint32_t)i, 1u,
                           DDVM_ACCESS_READ, &value)) return false;
        destination[i] = (char)value;
        if (destination[i] == '\0') return i != 0u;
    }
    return false;
}
static bool guest_copy_bytes(ddvm_machine *machine, uint32_t address,
                             uint8_t *destination, uint32_t length) {
    if (length > DDVM_GUEST_IO_MAX ||
        !guest_ram_range(machine, address, length, false)) return false;
    for (uint32_t i = 0; i < length; ++i) {
        uint32_t value = 0u;
        if (!ddvm_bus_read(&machine->cpu.bus, address + i, 1u,
                           DDVM_ACCESS_READ, &value)) return false;
        destination[i] = (uint8_t)value;
    }
    return true;
}
static bool guest_launch_elf(ddvm_machine *machine) {
    if (!machine || machine->elf_entry == 0u ||
        (machine->cpu.cpsr & DDVM_ARM32_MODE_MASK) != DDVM_ARM32_MODE_SVC ||
        !find_load_ram(machine, machine->elf_entry, 4u, true))
        return false;

    uint64_t stack_end = 0u;
    for (size_t i = 0; i < machine->cpu.bus.region_count; ++i) {
        const ddvm_memory_region *region = &machine->cpu.bus.regions[i];
        if (region->ram) {
            stack_end = (uint64_t)region->base + region->size;
            break;
        }
    }
    if (stack_end == 0u || stack_end > UINT32_MAX)
        return false;

    const uint32_t stack_pointer = (uint32_t)(stack_end & ~UINT64_C(7));
    if (stack_pointer < 8u ||
        !guest_ram_range(machine, stack_pointer - 8u, 8u, true))
        return false;

    const ddvm_arm32_handoff handoff = {
        .entry_point = machine->elf_entry,
        .stack_pointer = stack_pointer,
        .r0 = DDVM_EXEC_ABI_VERSION,
        .r1 = 0u,
        .r2 = 0u,
        .cpsr = DDVM_EXEC_INITIAL_CPSR
    };
    if (!ddvm_arm32_handoff_valid(&handoff))
        return false;

    if (machine->caller_context_depth >= DDVM_GUEST_CONTEXT_DEPTH ||
        !ddvm_arm32_context_save(&machine->cpu,
            &machine->caller_contexts[machine->caller_context_depth]))
        return false;
    machine->caller_context_exec[machine->caller_context_depth] = false;
    ++machine->caller_context_depth;

    /* SVC's SPSR slot is 3. Exception return performs the banked-register
       switch correctly; assigning CPSR directly would corrupt the user SP. */
    machine->cpu.spsr[3] = handoff.cpsr;
    machine->cpu.r[0] = handoff.r0;
    machine->cpu.r[1] = handoff.r1;
    machine->cpu.r[2] = handoff.r2;
    if (!ddvm_arm32_exception_return(&machine->cpu, handoff.entry_point))
        return false;
    machine->cpu.r[13] = handoff.stack_pointer;
    return true;
}

static bool guest_launch_bin(ddvm_machine *machine) {
    if (!machine ||
        machine->image_load_address != DDVM_BIN32_LOAD_ADDRESS ||
        machine->image_size < 4u ||
        !find_load_ram(machine, DDVM_BIN32_LOAD_ADDRESS,
                       machine->image_size, true) ||
        (machine->cpu.cpsr & DDVM_ARM32_MODE_MASK) != DDVM_ARM32_MODE_SVC)
        return false;

    ddvm_memory_region *bin_region =
        find_load_ram(machine, DDVM_BIN32_LOAD_ADDRESS,
                      machine->image_size, true);
    if (!bin_region)
        return false;

    const uint64_t stack_end =
        (uint64_t)bin_region->base + bin_region->size;
    if (stack_end > UINT32_MAX)
        return false;
    const uint32_t stack_pointer =
        (uint32_t)(stack_end & ~UINT64_C(7));
    if (stack_pointer < 8u ||
        !guest_ram_range(machine, stack_pointer - 8u, 8u, true))
        return false;

    const ddvm_arm32_handoff handoff = {
        .entry_point = DDVM_BIN32_LOAD_ADDRESS,
        .stack_pointer = stack_pointer,
        .r0 = DDVM_EXEC_ABI_VERSION,
        .r1 = 0u,
        .r2 = 0u,
        .cpsr = DDVM_EXEC_INITIAL_CPSR
    };
    if (!ddvm_arm32_handoff_valid(&handoff))
        return false;

    if (machine->caller_context_depth >= DDVM_GUEST_CONTEXT_DEPTH ||
        !ddvm_arm32_context_save(&machine->cpu,
            &machine->caller_contexts[machine->caller_context_depth]))
        return false;
    machine->caller_context_exec[machine->caller_context_depth] = false;
    ++machine->caller_context_depth;

    /* Return from guest SVC into the BIN's User-mode entry point.
       The machine bus and virtual devices remain untouched. */
    machine->cpu.spsr[3] = handoff.cpsr;
    machine->cpu.r[0] = handoff.r0;
    machine->cpu.r[1] = handoff.r1;
    machine->cpu.r[2] = handoff.r2;
    if (!ddvm_arm32_exception_return(&machine->cpu, handoff.entry_point))
        return false;
    machine->cpu.r[13] = handoff.stack_pointer;
    return true;
}


static bool guest_launch_exec_elf(ddvm_machine *machine) {
    if (!machine || machine->exec_entry == 0u || !machine->exec_ram ||
        machine->exec_program_active ||
        (machine->cpu.cpsr & DDVM_ARM32_MODE_MASK) != DDVM_ARM32_MODE_SVC)
        return false;
    const uint64_t stack_end = (uint64_t)machine->exec_ram_base +
                               machine->exec_ram_size;
    if (stack_end > UINT32_MAX) return false;
    const uint32_t stack_pointer = (uint32_t)(stack_end & ~UINT64_C(7));
    if (stack_pointer < 8u ||
        !guest_ram_range(machine, stack_pointer - 8u, 8u, true))
        return false;
    const ddvm_arm32_handoff handoff = {
        .entry_point = machine->exec_entry,
        .stack_pointer = stack_pointer,
        .r0 = DDVM_EXEC_ABI_VERSION,
        .r1 = 0u,
        .r2 = 0u,
        .cpsr = DDVM_EXEC_INITIAL_CPSR
    };
    if (!ddvm_arm32_handoff_valid(&handoff) ||
        machine->caller_context_depth >= DDVM_GUEST_CONTEXT_DEPTH)
        return false;
    machine->cpu.r[0] = 0u;
    const uint32_t slot = machine->caller_context_depth;
    if (!ddvm_arm32_context_save(&machine->cpu,
                                 &machine->caller_contexts[slot]))
        return false;
    machine->caller_context_exec[slot] = true;
    ++machine->caller_context_depth;
    machine->cpu.spsr[3] = handoff.cpsr;
    machine->cpu.r[0] = handoff.r0;
    machine->cpu.r[1] = handoff.r1;
    machine->cpu.r[2] = handoff.r2;
    if (!ddvm_arm32_exception_return(&machine->cpu, handoff.entry_point)) {
        --machine->caller_context_depth;
        machine->caller_context_exec[slot] = false;
        return false;
    }
    machine->cpu.r[13] = handoff.stack_pointer;
    machine->exec_program_active = true;
    return true;
}

static bool guest_return_to_caller(ddvm_machine *machine) {
    if (!machine || machine->caller_context_depth == 0u ||
        (machine->cpu.cpsr & DDVM_ARM32_MODE_MASK) != DDVM_ARM32_MODE_SVC)
        return false;
    const ddvm_arm32_context *saved =
        &machine->caller_contexts[machine->caller_context_depth - 1u];
    const uint32_t return_pc = saved->r[14];
    if (!ddvm_arm32_context_restore(&machine->cpu, saved))
        return false;
    /* The saved SVC SPSR contains the original caller mode and flags. */
    if (!ddvm_arm32_exception_return(&machine->cpu, return_pc))
        return false;
    if (machine->caller_context_exec[machine->caller_context_depth - 1u])
        machine->exec_program_active = false;
    machine->caller_context_exec[machine->caller_context_depth - 1u] = false;
    --machine->caller_context_depth;
    return true;
}

static bool guest_exec_path(ddvm_machine *machine, const char *path) {
    uint32_t inode_number = 0u;
    ddvm_ext2_inode inode;
    uint8_t *image;
    size_t bytes_read = 0u;
    bool loaded;
    if (!machine || !machine->filesystem_mounted ||
        machine->exec_program_active ||
        !ddvm_fs_policy_execution_allowed(path) ||
        !ddvm_ext2_lookup(&machine->ext2_fs, path, &inode_number) ||
        !ddvm_ext2_read_inode(&machine->ext2_fs, inode_number, &inode) ||
        (inode.mode & DDVM_EXT2_MODE_TYPE) != DDVM_EXT2_MODE_REG ||
        (inode.mode & 0111u) == 0u || inode.size < 52u ||
        inode.size > DDVM_GUEST_EXEC_MAX_IMAGE_SIZE)
        return false;
    image = (uint8_t *)malloc(inode.size);
    if (!image) return false;
    loaded = ddvm_ext2_read_path(&machine->ext2_fs, path, 0u,
                                 image, inode.size, &bytes_read) &&
             bytes_read == inode.size &&
             ddvm_machine_load_exec_elf32(machine, image, inode.size);
    free(image);
    return loaded && guest_launch_exec_elf(machine);
}


static bool firmware_launch_kernel_elf(ddvm_machine *machine) {
    ddvm_block_device partition = {0};
    ddvm_ext2_fs filesystem = {0};
    ddvm_ext2_inode inode;
    uint32_t inode_number = 0u;
    uint8_t *staging = NULL;
    size_t bytes_read = 0u;
    bool launched = false;

    if (!machine || !machine->initialized || !machine->running ||
        !machine->vb1_firmware_enabled ||
        machine->firmware.status != DDVM_FIRMWARE_HANDED_OFF ||
        !machine->firmware.boot_image_loaded ||
        machine->firmware.boot_device_status !=
            DDVM_FIRMWARE_BOOT_DEVICE_READY ||
        machine->firmware.boot_target != DDVM_FIRMWARE_BOOT_TARGET_USB ||
        machine->firmware.boot_partition_sector_count == 0u ||
        !machine->exec_ram ||
        machine->exec_ram_size <= DDVM_MACHINE_EXEC_STACK_SIZE ||
        machine->exec_program_active ||
        machine->caller_context_depth >= DDVM_GUEST_CONTEXT_DEPTH ||
        (machine->cpu.cpsr & DDVM_ARM32_MODE_MASK) != DDVM_ARM32_MODE_SVC)
        return false;

    /* Reopen only the partition selected by BIOS discovery. This firmware
       service intentionally bypasses the ordinary guest exec-path policy. */
    if (!ddvm_block_device_init_view(&partition, &machine->block_device,
            machine->firmware.boot_partition_first_sector,
            machine->firmware.boot_partition_sector_count) ||
        !ddvm_ext2_mount(&filesystem, &partition) ||
        !ddvm_ext2_lookup(&filesystem, "/kernel.elf", &inode_number) ||
        !ddvm_ext2_read_inode(&filesystem, inode_number, &inode) ||
        (inode.mode & DDVM_EXT2_MODE_TYPE) != DDVM_EXT2_MODE_REG ||
        inode.size < 52u || inode.size > DDVM_GUEST_EXEC_MAX_IMAGE_SIZE)
        return false;

    staging = (uint8_t *)malloc(inode.size);
    if (!staging)
        return false;
    if (!ddvm_ext2_read_file(&filesystem, &inode, 0u, staging,
                             inode.size, &bytes_read) ||
        bytes_read != inode.size ||
        !ddvm_machine_load_exec_elf32(machine, staging, inode.size))
        goto done;

    /* The existing ELF guest runner saves the complete SVC/BIN context.
       A zero return value is restored to BIN when the kernel issues return. */
    machine->cpu.r[0] = 0u;
    launched = guest_launch_exec_elf(machine);
    if (!launched)
        machine->cpu.r[0] = UINT32_MAX;

done:
    free(staging);
    return launched;
}

static uint32_t guest_hardware_diagnostics(ddvm_machine *machine) {
    if (!machine || !machine->initialized) return 0u;

    uint32_t flags = 0u;
    if (machine->vb1_firmware_enabled &&
        machine->firmware.post_status == DDVM_FIRMWARE_POST_PASSED) {
        flags |= machine->firmware.post_checks & DDVM_GUEST_DIAG_POST_ALL;
        flags |= DDVM_GUEST_DIAG_POST_PASSED;
    }

    if (machine->network_base == 0u) return flags;
    flags |= DDVM_GUEST_DIAG_NETWORK_ATTACHED;

    uint32_t version = 0u, count = 0u, capabilities = 0u;
    uint32_t selected = 0u;
    bool selected_valid = false;
    const uint32_t required_capabilities =
        DDVM_NET_CAP_MULTI_INTERFACE |
        DDVM_NET_CAP_INDEPENDENT_MAC |
        DDVM_NET_CAP_INDEPENDENT_QUEUES |
        DDVM_NET_CAP_PER_INTERFACE_LINK;
    bool passed =
        ddvm_bus_read(&machine->cpu.bus,
            machine->network_base + DDVM_NET_REG_VERSION, 4u,
            DDVM_ACCESS_READ, &version) &&
        version == DDVM_NET_VERSION &&
        ddvm_bus_read(&machine->cpu.bus,
            machine->network_base + DDVM_NET_REG_INTERFACE_COUNT, 4u,
            DDVM_ACCESS_READ, &count) &&
        count == DDVM_NET_INTERFACE_COUNT &&
        ddvm_bus_read(&machine->cpu.bus,
            machine->network_base + DDVM_NET_REG_CAPABILITIES, 4u,
            DDVM_ACCESS_READ, &capabilities) &&
        (capabilities & required_capabilities) == required_capabilities &&
        ddvm_bus_read(&machine->cpu.bus,
            machine->network_base + DDVM_NET_REG_SELECT, 4u,
            DDVM_ACCESS_READ, &selected) &&
        selected < DDVM_NET_INTERFACE_COUNT;
    selected_valid = passed;

    uint32_t mac_low[DDVM_NET_INTERFACE_COUNT] = {0};
    uint32_t mac_high[DDVM_NET_INTERFACE_COUNT] = {0};
    if (passed) {
        for (uint32_t i = 0u; i < DDVM_NET_INTERFACE_COUNT; ++i) {
            uint32_t status = 0u, mtu = 0u;
            if (!ddvm_bus_write(&machine->cpu.bus,
                    machine->network_base + DDVM_NET_REG_SELECT, 4u, i) ||
                !ddvm_bus_read(&machine->cpu.bus,
                    machine->network_base + DDVM_NET_REG_STATUS, 4u,
                    DDVM_ACCESS_READ, &status) ||
                !ddvm_bus_read(&machine->cpu.bus,
                    machine->network_base + DDVM_NET_REG_MTU, 4u,
                    DDVM_ACCESS_READ, &mtu) ||
                mtu < 576u || mtu > 1500u ||
                !ddvm_bus_read(&machine->cpu.bus,
                    machine->network_base + DDVM_NET_REG_MAC_LOW, 4u,
                    DDVM_ACCESS_READ, &mac_low[i]) ||
                !ddvm_bus_read(&machine->cpu.bus,
                    machine->network_base + DDVM_NET_REG_MAC_HIGH, 4u,
                    DDVM_ACCESS_READ, &mac_high[i])) {
                passed = false;
                break;
            }
            (void)status; /* Link-down is valid for an unbound virtual NIC. */
            for (uint32_t j = 0u; j < i; ++j) {
                if (mac_low[i] == mac_low[j] &&
                    mac_high[i] == mac_high[j]) {
                    passed = false;
                    break;
                }
            }
            if (!passed) break;
        }
    }

    /* Preserve the guest-visible interface selection across diagnostics. */
    if (selected_valid &&
        !ddvm_bus_write(&machine->cpu.bus,
            machine->network_base + DDVM_NET_REG_SELECT, 4u, selected))
        passed = false;
    if (passed) flags |= DDVM_GUEST_DIAG_NETWORK_PASSED;
    return flags;
}

static bool guest_syscall(ddvm_machine *machine) {
    /* The ARM core decoded the SVC while executing the caller instruction.
       Use its captured immediate: refetching through the host bus bypasses
       the guest MMU translation and can reject valid protected mappings. */
    const uint32_t number = machine->cpu.svc_immediate;
    machine->last_syscall_failure_stage = 1u;
    machine->last_exception_return_succeeded = false;
    machine->last_syscall_number = number;
    machine->last_syscall_address = machine->last_exception_address;
    machine->last_syscall_cpsr = machine->cpu.cpsr;
    machine->last_syscall_spsr = machine->cpu.spsr[3];
    machine->last_syscall_lr = machine->cpu.r[14];
    for (unsigned i = 0u; i < 4u; ++i)
        machine->last_syscall_args[i] = machine->cpu.r[i];
    uint32_t result = UINT32_MAX;
    if (number == DDVM_GUEST_SYSCALL_HARDWARE_DIAGNOSTICS) {
        machine->cpu.r[0] = guest_hardware_diagnostics(machine);
        if (!ddvm_arm32_exception_return(&machine->cpu, machine->cpu.r[14])) {
            machine->stop_reason = DDVM_STOP_GUEST_FAULT;
            machine->running = false;
            machine->cpu.halted = true;
            return false;
        }
        return true;
    }
    if (number == DDVM_GUEST_SYSCALL_EXEC_ELF) {
        if (machine->vb1_firmware_enabled &&
            machine->firmware.status == DDVM_FIRMWARE_HANDED_OFF &&
            machine->firmware.boot_image_loaded) {
            if (!firmware_launch_kernel_elf(machine)) {
                machine->cpu.r[0] = UINT32_MAX;
                if (!ddvm_arm32_exception_return(&machine->cpu,
                                                  machine->cpu.r[14])) {
                    machine->stop_reason = DDVM_STOP_GUEST_FAULT;
                    machine->running = false;
                    machine->cpu.halted = true;
                    return false;
                }
            }
        } else {
            /* Preserve the legacy preloaded-ELF route for non-firmware
               machines, with a zero status returned to the BIN caller. */
            machine->cpu.r[0] = 0u;
            if (!guest_launch_elf(machine)) {
                machine->stop_reason = DDVM_STOP_BAD_SYSCALL;
                machine->running = false;
                machine->cpu.halted = true;
            }
        }
        return true;
    }
    if (number == DDVM_GUEST_SYSCALL_RETURN) {
        if (!guest_return_to_caller(machine)) {
            machine->stop_reason = DDVM_STOP_BAD_SYSCALL;
            machine->running = false;
            machine->cpu.halted = true;
        }
        return true;
    }
    if (number == DDVM_GUEST_SYSCALL_EXEC_BIN) {
        if (!guest_launch_bin(machine)) {
            machine->stop_reason = DDVM_STOP_BAD_SYSCALL;
            machine->running = false;
            machine->cpu.halted = true;
        }
        return true;
    }
    if (number == DDVM_GUEST_SYSCALL_EXEC_PATH) {
        char path[256];
        if (guest_copy_string(machine, machine->cpu.r[0], path, sizeof(path)) &&
            guest_exec_path(machine, path)) return true;

        /* Failed launches return -1 to the caller; they must not fall through
         * to the unknown-syscall handler and stop the guest. */
        machine->cpu.r[0] = UINT32_MAX;
        if (!ddvm_arm32_exception_return(&machine->cpu, machine->cpu.r[14])) {
            machine->stop_reason = DDVM_STOP_GUEST_FAULT;
            machine->running = false;
            machine->cpu.halted = true;
            return false;
        }
        return true;
    }
    if (number == DDVM_GUEST_SYSCALL_EXIT) {
        machine->exit_status = machine->cpu.r[0];
        machine->stop_reason = DDVM_STOP_GUEST_EXIT;
        machine->running = false;
        machine->cpu.halted = true;
        return true;
    }
    if (number == DDVM_GUEST_SYSCALL_CLOCK_MS) {
        const uint32_t frequency = machine->cpu.generic_timer_frequency;
        if (frequency != 0u) {
            const uint64_t whole_seconds =
                machine->cpu.generic_timer_counter / frequency;
            const uint64_t remaining_ticks =
                machine->cpu.generic_timer_counter % frequency;
            result = (uint32_t)((uint32_t)whole_seconds * 1000u +
                (uint32_t)((remaining_ticks * 1000u) / frequency));
        }
    } else if (number == DDVM_GUEST_SYSCALL_WRITE) {
        const uint32_t fd = machine->cpu.r[0], address = machine->cpu.r[1];
        const uint32_t length = machine->cpu.r[2];
        uint8_t buffer[DDVM_GUEST_IO_MAX];
        if ((fd == 1u || fd == 2u) && length <= sizeof(buffer) &&
            guest_ram_range(machine, address, length, false) && machine->guest_write) {
            bool copied = true;
            for (uint32_t i = 0; i < length; ++i) {
                uint32_t value = 0u;
                if (!ddvm_bus_read(&machine->cpu.bus, address + i, 1u,
                                   DDVM_ACCESS_READ, &value)) { copied = false; break; }
                buffer[i] = (uint8_t)value;
            }
            if (copied) {
                if (machine->guest_write(machine->guest_io_context, fd, buffer, length))
                    result = length;
                else {
                    machine->stop_reason = DDVM_STOP_HOST_IO_ERROR;
                    machine->running = false;
                    machine->cpu.halted = true;
                    return true;
                }
            }
        }
    } else if (number == DDVM_GUEST_SYSCALL_READ) {
        const uint32_t fd = machine->cpu.r[0], address = machine->cpu.r[1];
        const uint32_t length = machine->cpu.r[2];
        if (fd == 0u && length != 0u && guest_ram_range(machine, address, 1u, true)) {
            if (!machine->uart.rx_ready) result = 0u;
            else {
                uint32_t value = 0u;
                if (!ddvm_bus_read(&machine->cpu.bus,
                                   machine->uart_base + DDVM_UART_REG_DATA,
                                   1u, DDVM_ACCESS_READ, &value) ||
                    !ddvm_bus_write(&machine->cpu.bus, address, 1u, value))
                    return false;
                result = 1u;
            }
        }
    } else if (number == DDVM_GUEST_SYSCALL_FILE_READ) {
        const uint32_t path_address = machine->cpu.r[0];
        const uint32_t destination = machine->cpu.r[1];
        const uint32_t offset = machine->cpu.r[2];
        const uint32_t length = machine->cpu.r[3];
        char path[256];
        uint8_t buffer[DDVM_GUEST_IO_MAX];
        bool terminated = false;
        if (machine->filesystem_mounted && length <= sizeof(buffer) &&
            guest_ram_range(machine, destination, length, true)) {
            for (uint32_t i = 0; i < sizeof(path); ++i) {
                uint32_t value = 0u;
                if (path_address > UINT32_MAX - i ||
                    !guest_ram_range(machine, path_address + i, 1u, false) ||
                    !ddvm_bus_read(&machine->cpu.bus, path_address + i, 1u,
                                   DDVM_ACCESS_READ, &value))
                    break;
                path[i] = (char)value;
                if (path[i] == '\0') { terminated = true; break; }
            }
            if (terminated && ddvm_fs_policy_allows(path, DDVM_FS_ACCESS_READ)) {
                size_t count = 0u;
                const bool read_ok = ddvm_ramfs_path(path)
                    ? ddvm_ramfs_read(&machine->ramfs, path, offset, buffer, length, &count)
                    : ddvm_ext2_read_path(&machine->ext2_fs, path, offset, buffer, length, &count);
                if (read_ok) {
                    bool copied = true;
                    for (size_t i = 0; i < count; ++i) {
                        if (!ddvm_bus_write(&machine->cpu.bus,
                                            destination + (uint32_t)i,
                                            1u, buffer[i])) {
                            copied = false;
                            break;
                        }
                    }
                    if (copied) result = (uint32_t)count;
                }
            }
        }
    } else if (number == DDVM_GUEST_SYSCALL_DIR_LIST) {
        const uint32_t path_address = machine->cpu.r[0];
        const uint32_t destination = machine->cpu.r[1];
        const uint32_t capacity = machine->cpu.r[2];
        char path[256];
        char listing[DDVM_GUEST_IO_MAX];
        bool terminated = false;
        if (machine->filesystem_mounted && capacity <= sizeof(listing) &&
            guest_ram_range(machine, destination, capacity, true)) {
            for (uint32_t i = 0; i < sizeof(path); ++i) {
                uint32_t value = 0u;
                if (path_address > UINT32_MAX - i ||
                    !guest_ram_range(machine, path_address + i, 1u, false) ||
                    !ddvm_bus_read(&machine->cpu.bus, path_address + i, 1u,
                                   DDVM_ACCESS_READ, &value)) break;
                path[i] = (char)value;
                if (path[i] == '\0') { terminated = true; break; }
            }
            if (terminated && ddvm_fs_policy_allows(path, DDVM_FS_ACCESS_READ)) {
                size_t count = 0u;
                const bool list_ok = ddvm_ramfs_path(path)
                    ? ddvm_ramfs_list(&machine->ramfs, path, listing, capacity, &count)
                    : ddvm_ext2_list_path(&machine->ext2_fs, path, listing, capacity, &count);
                bool listing_ready = list_ok;
                if (listing_ready && strcmp(path, "/") == 0) {
                    static const char tmp_entry[] = "tmp\n";
                    if (count + sizeof(tmp_entry) - 1u > capacity) {
                        listing_ready = false;
                    } else {
                        memcpy(listing + count, tmp_entry, sizeof(tmp_entry) - 1u);
                        count += sizeof(tmp_entry) - 1u;
                    }
                }
                if (listing_ready) {
                    bool copied = true;
                    for (size_t i = 0; i < count; ++i) {
                        if (!ddvm_bus_write(&machine->cpu.bus,
                                            destination + (uint32_t)i,
                                            1u, (uint8_t)listing[i])) {
                            copied = false; break;
                        }
                    }
                    if (copied) result = (uint32_t)count;
                }
            }
        }
    } else if (number == DDVM_GUEST_SYSCALL_FILE_STAT) {
        const uint32_t path_address = machine->cpu.r[0];
        const uint32_t destination = machine->cpu.r[1];
        char path[256]; bool terminated = false;
        if (machine->filesystem_mounted &&
            guest_ram_range(machine, destination, 20u, true)) {
            for (uint32_t i = 0; i < sizeof(path); ++i) {
                uint32_t value = 0u;
                if (path_address > UINT32_MAX - i ||
                    !guest_ram_range(machine, path_address + i, 1u, false) ||
                    !ddvm_bus_read(&machine->cpu.bus, path_address + i, 1u,
                                   DDVM_ACCESS_READ, &value)) break;
                path[i] = (char)value;
                if (path[i] == '\0') { terminated = true; break; }
            }
            if (terminated && ddvm_fs_policy_allows(path, DDVM_FS_ACCESS_READ)) {
                uint32_t fields[5] = {0u,0u,0u,0u,0u};
                bool stat_ok = false;
                if (ddvm_ramfs_path(path)) stat_ok = ddvm_ramfs_stat(&machine->ramfs, path, fields);
                else {
                    uint32_t inode_number; ddvm_ext2_inode inode;
                    if (ddvm_ext2_lookup(&machine->ext2_fs, path, &inode_number) &&
                        ddvm_ext2_read_inode(&machine->ext2_fs, inode_number, &inode)) {
                        fields[0]=inode_number; fields[1]=inode.mode; fields[2]=inode.size;
                        fields[3]=inode.links_count; fields[4]=inode.blocks_512; stat_ok=true;
                    }
                }
                if (stat_ok) {
                    bool copied = true;
                    for (uint32_t field = 0; field < 5u && copied; ++field)
                        for (uint32_t byte = 0; byte < 4u; ++byte)
                            if (!ddvm_bus_write(&machine->cpu.bus,
                                destination + field * 4u + byte, 1u,
                                (fields[field] >> (byte * 8u)) & 0xffu)) {
                                copied = false; break;
                            }
                    if (copied) result = 20u;
                }
            }
        }
    } else if (number == DDVM_GUEST_SYSCALL_BLOCK_WRITE) {
        /* Runtime USB block writes are categorically disabled. */
    } else if (number == DDVM_GUEST_SYSCALL_BLOCK_READ) {
        const uint32_t first_sector = machine->cpu.r[0];
        const uint32_t address = machine->cpu.r[1];
        const uint32_t sectors = machine->cpu.r[2];
        uint8_t buffer[DDVM_GUEST_BLOCK_MAX_SECTORS * DDVM_BLOCK_SECTOR_SIZE];
        if (machine->block_device.initialized && sectors != 0u &&
            sectors <= DDVM_GUEST_BLOCK_MAX_SECTORS) {
            const uint32_t length = sectors * DDVM_BLOCK_SECTOR_SIZE;
            const bool guest_write = number == DDVM_GUEST_SYSCALL_BLOCK_READ;
            if (guest_ram_range(machine, address, length, guest_write)) {
                bool transferred = true;
                if (number == DDVM_GUEST_SYSCALL_BLOCK_WRITE) {
                    for (uint32_t i = 0; i < length; ++i) {
                        uint32_t value = 0u;
                        if (!ddvm_bus_read(&machine->cpu.bus, address + i, 1u,
                                           DDVM_ACCESS_READ, &value)) {
                            transferred = false;
                            break;
                        }
                        buffer[i] = (uint8_t)value;
                    }
                    if (transferred)
                        transferred = ddvm_block_write(&machine->block_device,
                                                        first_sector, sectors, buffer);
                } else {
                    transferred = ddvm_block_read(&machine->block_device,
                                                   first_sector, sectors, buffer);
                    if (transferred) {
                        for (uint32_t i = 0; i < length; ++i) {
                            if (!ddvm_bus_write(&machine->cpu.bus, address + i,
                                                1u, buffer[i])) {
                                transferred = false;
                                break;
                            }
                        }
                    }
                }
                if (transferred) result = length;
            }
        }

    } else if (number == DDVM_GUEST_SYSCALL_FILE_WRITE) {
        char path[256]; uint8_t buffer[DDVM_GUEST_IO_MAX];
        size_t written = 0u; uint32_t inode_number = 0u;
        const uint32_t length = machine->cpu.r[3];
        if (length <= sizeof(buffer) &&
            guest_copy_string(machine, machine->cpu.r[0], path, sizeof(path)) &&
            ddvm_ramfs_path(path) &&
            ddvm_fs_policy_allows(path, DDVM_FS_ACCESS_MODIFY_FILE) &&
            guest_copy_bytes(machine, machine->cpu.r[2], buffer, length) &&
            ddvm_ramfs_write(&machine->ramfs, path, machine->cpu.r[1],
                             buffer, length, &written) && written == length)
            result = (uint32_t)written;
        (void)inode_number;
    } else if (number == DDVM_GUEST_SYSCALL_FILE_CREATE) {
        char path[256], parent[256], name[256]; uint32_t inode_number = 0u;
        if (guest_copy_string(machine, machine->cpu.r[0], path, sizeof(path)) &&
            ddvm_ramfs_path(path) &&
            ddvm_fs_policy_allows(path, DDVM_FS_ACCESS_CREATE_FILE) &&
            ddvm_ramfs_create(&machine->ramfs, path, false, &inode_number))
            result = inode_number;
        (void)parent; (void)name;
    } else if (number == DDVM_GUEST_SYSCALL_FILE_RENAME) {
        char old_path[256], new_path[256];
        if (guest_copy_string(machine, machine->cpu.r[0], old_path, sizeof(old_path)) &&
            guest_copy_string(machine, machine->cpu.r[1], new_path, sizeof(new_path)) &&
            ddvm_ramfs_path(old_path) && ddvm_ramfs_path(new_path) &&
            ddvm_fs_policy_can_rename(old_path, new_path) &&
            ddvm_ramfs_rename(&machine->ramfs, old_path, new_path))
            result = 0u;
    } else if (number == DDVM_GUEST_SYSCALL_FILE_DELETE) {
        char path[256];
        if (guest_copy_string(machine, machine->cpu.r[0], path, sizeof(path)) &&
            ddvm_ramfs_path(path) &&
            ddvm_fs_policy_allows(path, DDVM_FS_ACCESS_DELETE) &&
            ddvm_ramfs_delete(&machine->ramfs, path))
            result = 0u;
    } else if (number == DDVM_GUEST_SYSCALL_DIR_CREATE) {
        char path[256]; uint32_t inode_number = 0u;
        if (guest_copy_string(machine, machine->cpu.r[0], path, sizeof(path)) &&
            ddvm_ramfs_path(path) &&
            ddvm_fs_policy_allows(path, DDVM_FS_ACCESS_CREATE_DIRECTORY) &&
            ddvm_ramfs_create(&machine->ramfs, path, true, &inode_number))
            result = inode_number;
    } else {
        machine->stop_reason = DDVM_STOP_BAD_SYSCALL;
        machine->running = false;
        machine->cpu.halted = true;
        return true;
    }
    machine->cpu.r[0] = result;
    machine->last_syscall_failure_stage = 2u;
    machine->last_exception_return_target = machine->cpu.r[14];
    machine->last_exception_return_cpsr = machine->cpu.cpsr;
    machine->last_exception_return_spsr = machine->cpu.spsr[3];
    machine->last_exception_return_lr = machine->cpu.r[14];
    machine->last_exception_return_mode = machine->cpu.cpsr & DDVM_ARM32_MODE_MASK;
    machine->last_exception_return_succeeded =
        ddvm_arm32_exception_return(&machine->cpu, machine->cpu.r[14]);
    if (!machine->last_exception_return_succeeded) {
        machine->stop_reason = DDVM_STOP_GUEST_FAULT;
        machine->running = false;
        machine->cpu.halted = true;
        return false;
    }
    return true;
}

static void firmware_fail(ddvm_machine *, ddvm_firmware_failure);

static void firmware_post_uart_text(ddvm_machine *machine, const char *text) {
    if (!machine || !machine->uart.tx || !text) return;
    while (*text) {
        if (!ddvm_bus_write(&machine->cpu.bus,
                DDVM_MACHINE_VB1_PL011_BASE, 4u, (uint8_t)*text))
            break;
        ++text;
    }
}

static const char *firmware_post_failure_name(ddvm_firmware_post_failure failure) {
    switch (failure) {
    case DDVM_FIRMWARE_POST_FAILURE_RAM: return "RAM";
    case DDVM_FIRMWARE_POST_FAILURE_ROM: return "ROM";
    case DDVM_FIRMWARE_POST_FAILURE_UART: return "UART";
    case DDVM_FIRMWARE_POST_FAILURE_GICV2: return "GICv2";
    case DDVM_FIRMWARE_POST_FAILURE_TIMER: return "GENERIC TIMER";
    default: return "UNKNOWN";
    }
}

static bool firmware_boot_file_valid(const ddvm_ext2_fs *filesystem,
                                       const char *path, uint32_t maximum_size) {
    uint32_t inode_number = 0u;
    ddvm_ext2_inode inode;
    return ddvm_ext2_lookup(filesystem, path, &inode_number) &&
           ddvm_ext2_read_inode(filesystem, inode_number, &inode) &&
           (inode.mode & DDVM_EXT2_MODE_TYPE) == DDVM_EXT2_MODE_REG &&
           inode.size >= 4u && inode.size <= maximum_size;
}

bool ddvm_machine_firmware_discover_boot_device(ddvm_machine *machine) {
    if (!machine || !machine->initialized || !machine->vb1_firmware_enabled ||
        (machine->firmware.status != DDVM_FIRMWARE_RESET &&
         machine->firmware.status != DDVM_FIRMWARE_EXECUTING))
        return false;

    machine->firmware.boot_device_status =
        DDVM_FIRMWARE_BOOT_DEVICE_NOT_SCANNED;
    machine->firmware.boot_partition_scheme =
        DDVM_FIRMWARE_BOOT_PARTITION_NONE;
    machine->firmware.boot_target = DDVM_FIRMWARE_BOOT_TARGET_NONE;
    machine->firmware.boot_partition_first_sector = 0u;
    machine->firmware.boot_partition_sector_count = 0u;

    if (!machine->block_device.initialized) {
        machine->firmware.boot_device_status = DDVM_FIRMWARE_BOOT_DEVICE_NONE;
        machine->firmware.boot_target = DDVM_FIRMWARE_BOOT_TARGET_SETUP;
        firmware_post_uart_text(machine,
            "DDVM BIOS: NO USB BOOT DEVICE; SETUP FALLBACK\r\n");
        return true;
    }

    uint32_t first_sector = 0u, sector_count = 0u;
    ddvm_firmware_boot_partition_scheme scheme =
        DDVM_FIRMWARE_BOOT_PARTITION_NONE;
    if (ddvm_mbr_find_linux_partition_index(&machine->block_device, 0u,
                                             &first_sector, &sector_count)) {
        scheme = DDVM_FIRMWARE_BOOT_PARTITION_MBR;
    } else if (ddvm_gpt_find_linux_partition(&machine->block_device,
                                              &first_sector, &sector_count)) {
        scheme = DDVM_FIRMWARE_BOOT_PARTITION_GPT;
    }

    ddvm_block_device partition = {0};
    ddvm_ext2_fs filesystem = {0};
    if (scheme == DDVM_FIRMWARE_BOOT_PARTITION_NONE ||
        !ddvm_block_device_init_view(&partition, &machine->block_device,
                                     first_sector, sector_count) ||
        !ddvm_ext2_mount(&filesystem, &partition) ||
        !firmware_boot_file_valid(&filesystem, "/DroidDiag.bin",
            DDVM_MACHINE_VB1_BOOT_IMAGE_MAX_SIZE)) {
        machine->firmware.boot_device_status =
            DDVM_FIRMWARE_BOOT_DEVICE_INVALID;
        machine->firmware.boot_target = DDVM_FIRMWARE_BOOT_TARGET_SETUP;
        firmware_post_uart_text(machine,
            "DDVM BIOS: USB MEDIA NOT BOOTABLE; SETUP FALLBACK\r\n");
        return true;
    }

    machine->firmware.boot_device_status = DDVM_FIRMWARE_BOOT_DEVICE_READY;
    machine->firmware.boot_partition_scheme = scheme;
    machine->firmware.boot_target = DDVM_FIRMWARE_BOOT_TARGET_USB;
    machine->firmware.boot_partition_first_sector = first_sector;
    machine->firmware.boot_partition_sector_count = sector_count;
    firmware_post_uart_text(machine,
        "DDVM BIOS: USB BOOT DEVICE READY\r\n");
    return true;
}

bool ddvm_machine_firmware_load_boot_image(ddvm_machine *machine) {
    ddvm_block_device partition = {0};
    ddvm_ext2_fs filesystem = {0};
    ddvm_ext2_inode inode;
    uint32_t inode_number = 0u;
    uint8_t *staging = NULL;
    size_t bytes_read = 0u;
    ddvm_memory_region *ram_region = NULL;
    bool loaded = false;

    if (!machine || !machine->initialized || !machine->vb1_firmware_enabled ||
        machine->firmware.boot_device_status != DDVM_FIRMWARE_BOOT_DEVICE_READY ||
        machine->firmware.boot_target != DDVM_FIRMWARE_BOOT_TARGET_USB ||
        machine->firmware.boot_image_loaded ||
        machine->firmware.boot_partition_sector_count == 0u ||
        (machine->firmware.status != DDVM_FIRMWARE_RESET &&
         machine->firmware.status != DDVM_FIRMWARE_EXECUTING))
        return false;

    /* Recreate the exact partition selected by the read-only discovery pass. */
    if (!ddvm_block_device_init_view(&partition, &machine->block_device,
            machine->firmware.boot_partition_first_sector,
            machine->firmware.boot_partition_sector_count) ||
        !ddvm_ext2_mount(&filesystem, &partition) ||
        !ddvm_ext2_lookup(&filesystem, "/DroidDiag.bin", &inode_number) ||
        !ddvm_ext2_read_inode(&filesystem, inode_number, &inode) ||
        (inode.mode & DDVM_EXT2_MODE_TYPE) != DDVM_EXT2_MODE_REG ||
        inode.size < 4u ||
        inode.size > DDVM_MACHINE_VB1_BOOT_IMAGE_MAX_SIZE)
        return false;

    /* Stage and verify the complete file before touching guest RAM. */
    staging = (uint8_t *)malloc(inode.size);
    if (!staging)
        return false;
    if (!ddvm_ext2_read_file(&filesystem, &inode, 0u, staging,
                             inode.size, &bytes_read) ||
        bytes_read != inode.size)
        goto done;

    for (size_t i = 0u; i < machine->cpu.bus.region_count; ++i) {
        ddvm_memory_region *region = &machine->cpu.bus.regions[i];
        const uint64_t image_end =
            (uint64_t)DDVM_MACHINE_VB1_BOOT_IMAGE_LOAD_ADDRESS + inode.size;
        if (region->ram &&
            region->base == DDVM_MACHINE_VB1_RAM_BASE &&
            region->size == DDVM_MACHINE_VB1_RAM_SIZE &&
            DDVM_MACHINE_VB1_BOOT_IMAGE_LOAD_ADDRESS >= region->base &&
            image_end <= (uint64_t)region->base + region->size &&
            (region->permissions & (DDVM_MEM_WRITE | DDVM_MEM_EXEC)) ==
                (DDVM_MEM_WRITE | DDVM_MEM_EXEC)) {
            ram_region = region;
            break;
        }
    }
    if (!ram_region)
        goto done;

    memcpy(ram_region->ram +
               (DDVM_MACHINE_VB1_BOOT_IMAGE_LOAD_ADDRESS - ram_region->base),
           staging, inode.size);
    machine->image_load_address = DDVM_MACHINE_VB1_BOOT_IMAGE_LOAD_ADDRESS;
    machine->image_size = inode.size;
    machine->firmware.boot_image_loaded = true;
    loaded = true;

done:
    free(staging);
    return loaded;
}

bool ddvm_machine_firmware_run_post(ddvm_machine *machine) {
    if (!machine || !machine->initialized || !machine->vb1_firmware_enabled ||
        machine->firmware.post_status != DDVM_FIRMWARE_POST_NOT_RUN ||
        (machine->firmware.status != DDVM_FIRMWARE_RESET &&
         machine->firmware.status != DDVM_FIRMWARE_EXECUTING))
        return false;

    machine->firmware.post_checks = 0u;
    machine->firmware.post_failure = DDVM_FIRMWARE_POST_FAILURE_NONE;
    firmware_post_uart_text(machine, "DDVM BIOS: POST START\r\n");

    /* RAM test preserves the word at the top of guest RAM. */
    uint32_t saved = 0u, observed = 0u;
    const uint32_t scratch = DDVM_MACHINE_VB1_RAM_BASE +
                             DDVM_MACHINE_VB1_RAM_SIZE - 4u;
    if (!ddvm_bus_read(&machine->cpu.bus, scratch, 4u,
                       DDVM_ACCESS_READ, &saved) ||
        !ddvm_bus_write(&machine->cpu.bus, scratch, 4u,
                        UINT32_C(0xa55a3cc3)) ||
        !ddvm_bus_read(&machine->cpu.bus, scratch, 4u,
                       DDVM_ACCESS_READ, &observed) ||
        observed != UINT32_C(0xa55a3cc3) ||
        !ddvm_bus_write(&machine->cpu.bus, scratch, 4u, saved)) {
        machine->firmware.post_failure = DDVM_FIRMWARE_POST_FAILURE_RAM;
        goto failed;
    }
    machine->firmware.post_checks |= DDVM_FIRMWARE_POST_RAM;
    firmware_post_uart_text(machine, "DDVM BIOS: RAM PASS\r\n");

    uint32_t rom = 0u;
    bool rom_mapped = false;
    for (size_t i = 0; i < machine->cpu.bus.region_count; ++i) {
        const ddvm_memory_region *region = &machine->cpu.bus.regions[i];
        if (region->base == DDVM_MACHINE_VB1_FIRMWARE_BASE &&
            region->size == DDVM_MACHINE_VB1_FIRMWARE_SIZE && region->ram &&
            (region->permissions & (DDVM_MEM_READ | DDVM_MEM_EXEC)) ==
                (DDVM_MEM_READ | DDVM_MEM_EXEC) &&
            (region->permissions & DDVM_MEM_WRITE) == 0u) {
            rom_mapped = true;
            break;
        }
    }
    if (!rom_mapped ||
        !ddvm_bus_read(&machine->cpu.bus, DDVM_MACHINE_VB1_RESET_ENTRY,
                       4u, DDVM_ACCESS_FETCH, &rom) ||
        rom != UINT32_C(0xea000006)) {
        machine->firmware.post_failure = DDVM_FIRMWARE_POST_FAILURE_ROM;
        goto failed;
    }
    machine->firmware.post_checks |= DDVM_FIRMWARE_POST_ROM;
    firmware_post_uart_text(machine, "DDVM BIOS: ROM PASS\r\n");

    uint32_t uart_flags = 0u;
    if (!ddvm_bus_read(&machine->cpu.bus,
            DDVM_MACHINE_VB1_PL011_BASE + UINT32_C(0x18), 4u,
            DDVM_ACCESS_READ, &uart_flags)) {
        machine->firmware.post_failure = DDVM_FIRMWARE_POST_FAILURE_UART;
        goto failed;
    }
    machine->firmware.post_checks |= DDVM_FIRMWARE_POST_UART;
    firmware_post_uart_text(machine, "DDVM BIOS: UART PASS\r\n");

    uint32_t gic_type = 0u, gicd_control = 0u, gicc_control = 0u;
    if (!ddvm_bus_read(&machine->cpu.bus,
            DDVM_MACHINE_VB1_GICD_BASE + 4u, 4u,
            DDVM_ACCESS_READ, &gic_type) || gic_type != 1u ||
        !ddvm_bus_write(&machine->cpu.bus, DDVM_MACHINE_VB1_GICD_BASE,
                        4u, 1u) ||
        !ddvm_bus_write(&machine->cpu.bus, DDVM_MACHINE_VB1_GICC_BASE,
                        4u, 1u) ||
        !ddvm_bus_write(&machine->cpu.bus,
                        DDVM_MACHINE_VB1_GICC_BASE + 4u, 4u, 0xffu) ||
        !ddvm_bus_read(&machine->cpu.bus, DDVM_MACHINE_VB1_GICD_BASE,
                       4u, DDVM_ACCESS_READ, &gicd_control) ||
        !ddvm_bus_read(&machine->cpu.bus, DDVM_MACHINE_VB1_GICC_BASE,
                       4u, DDVM_ACCESS_READ, &gicc_control) ||
        gicd_control != 1u || gicc_control != 1u) {
        machine->firmware.post_failure = DDVM_FIRMWARE_POST_FAILURE_GICV2;
        goto failed;
    }
    machine->firmware.post_checks |= DDVM_FIRMWARE_POST_GICV2;
    firmware_post_uart_text(machine, "DDVM BIOS: GICv2 PASS\r\n");

    if (machine->cpu.generic_timer_frequency != UINT32_C(1000000)) {
        machine->firmware.post_failure = DDVM_FIRMWARE_POST_FAILURE_TIMER;
        goto failed;
    }
    machine->firmware.post_checks |= DDVM_FIRMWARE_POST_TIMER;
    firmware_post_uart_text(machine, "DDVM BIOS: GENERIC TIMER PASS\r\n");
    machine->firmware.post_status = DDVM_FIRMWARE_POST_PASSED;
    firmware_post_uart_text(machine, "DDVM BIOS: POST PASS\r\n");
    return true;

failed:
    machine->firmware.post_status = DDVM_FIRMWARE_POST_FAILED;
    firmware_post_uart_text(machine, "DDVM BIOS: POST FAIL: ");
    firmware_post_uart_text(machine, firmware_post_failure_name(
        (ddvm_firmware_post_failure)machine->firmware.post_failure));
    firmware_post_uart_text(machine, "\r\n");
    firmware_fail(machine, DDVM_FIRMWARE_FAILURE_REPORTED);
    return false;
}

bool ddvm_machine_firmware_get_board_info(
    const ddvm_machine *machine, ddvm_firmware_board_info *info) {
    if (!machine || !machine->initialized || !machine->vb1_firmware_enabled ||
        !info)
        return false;
    info->ram_base = DDVM_MACHINE_VB1_RAM_BASE;
    info->ram_size = DDVM_MACHINE_VB1_RAM_SIZE;
    info->reset_entry = DDVM_MACHINE_VB1_RESET_ENTRY;
    info->uart_base = DDVM_MACHINE_VB1_PL011_BASE;
    info->gicd_base = DDVM_MACHINE_VB1_GICD_BASE;
    info->gicc_base = DDVM_MACHINE_VB1_GICC_BASE;
    return true;
}

bool ddvm_machine_firmware_get_diagnostics(
    const ddvm_machine *machine, ddvm_firmware_diagnostics *diagnostics) {
    if (!machine || !machine->initialized || !machine->vb1_firmware_enabled ||
        !diagnostics)
        return false;
    diagnostics->firmware_status = machine->firmware.status;
    diagnostics->firmware_failure = machine->firmware.failure;
    diagnostics->post_status = machine->firmware.post_status;
    diagnostics->post_failure =
        (ddvm_firmware_post_failure)machine->firmware.post_failure;
    diagnostics->post_checks = machine->firmware.post_checks;
    diagnostics->boot_attempts = machine->firmware.boot_attempts;
    diagnostics->boot_device_status = machine->firmware.boot_device_status;
    diagnostics->boot_partition_scheme = machine->firmware.boot_partition_scheme;
    diagnostics->boot_target = machine->firmware.boot_target;
    diagnostics->boot_partition_first_sector =
        machine->firmware.boot_partition_first_sector;
    diagnostics->boot_partition_sector_count =
        machine->firmware.boot_partition_sector_count;
    return true;
}

bool ddvm_machine_firmware_report_failure(
    ddvm_machine *machine, ddvm_firmware_failure failure) {
    if (!machine || !machine->initialized || !machine->vb1_firmware_enabled ||
        (machine->firmware.status != DDVM_FIRMWARE_RESET &&
         machine->firmware.status != DDVM_FIRMWARE_EXECUTING) ||
        failure <= DDVM_FIRMWARE_FAILURE_NONE ||
        failure > DDVM_FIRMWARE_FAILURE_REPORTED)
        return false;
    machine->firmware.status = DDVM_FIRMWARE_FAILED;
    machine->firmware.failure = failure;
    machine->stop_reason = DDVM_STOP_GUEST_FAULT;
    machine->running = false;
    machine->cpu.halted = true;
    ddvm_ramfs_init(&machine->ramfs);
    return true;
}

static void firmware_fail(ddvm_machine *machine,
                          ddvm_firmware_failure failure) {
    (void)ddvm_machine_firmware_report_failure(machine, failure);
}

bool ddvm_machine_step(ddvm_machine *machine) {
    if (!machine || !machine->initialized || !machine->running)
        return false;

    if (machine->firmware.status == DDVM_FIRMWARE_RESET) {
        if (machine->cpu.r[15] != DDVM_MACHINE_VB1_RESET_ENTRY) {
            firmware_fail(machine, DDVM_FIRMWARE_FAILURE_INVALID_HANDOFF);
            return false;
        }
        if (!ddvm_machine_firmware_run_post(machine))
            return false;
        if (!ddvm_machine_firmware_discover_boot_device(machine))
            return false;
        if (machine->firmware.boot_device_status ==
                DDVM_FIRMWARE_BOOT_DEVICE_READY &&
            !ddvm_machine_firmware_load_boot_image(machine)) {
            firmware_fail(machine, DDVM_FIRMWARE_FAILURE_BOOT_IMAGE_LOAD);
            return false;
        }
        machine->firmware.status = DDVM_FIRMWARE_EXECUTING;
    }

    sync_irq(machine);
    const uint32_t old_mode = machine->cpu.cpsr & DDVM_ARM32_MODE_MASK;
    const uint32_t old_pc = machine->cpu.r[15];
    const uint32_t old_cpsr = machine->cpu.cpsr;
    const bool stepped = ddvm_arm32_step(&machine->cpu);
    machine->last_step_old_pc = old_pc;
    machine->last_step_old_cpsr = old_cpsr;
    machine->last_step_new_pc = machine->cpu.r[15];
    machine->last_step_new_cpsr = machine->cpu.cpsr;
    machine->last_step_spsr_svc = machine->cpu.spsr[3];
    machine->last_step_lr_svc = machine->cpu.banked[3][6];
    if (!stepped) {
        if (machine->firmware.status == DDVM_FIRMWARE_EXECUTING)
            firmware_fail(machine, DDVM_FIRMWARE_FAILURE_EXECUTION_FAULT);
        else
            machine->running = false;
        return false;
    }
    if (machine->firmware.status == DDVM_FIRMWARE_EXECUTING) {
        if (old_pc >= DDVM_MACHINE_VB1_FIRMWARE_BASE + 4u &&
            old_pc < DDVM_MACHINE_VB1_FIRMWARE_BASE + 0x20u) {
            firmware_fail(machine,
                          DDVM_FIRMWARE_FAILURE_UNHANDLED_EXCEPTION);
            return true;
        }
        if (machine->cpu.r[15] == machine->firmware.handoff_entry) {
            /* ROM has established the firmware stack and branched to BIN.
               Enter the BIN in User mode so its SVC instructions trap into
               the machine service layer instead of re-entering SVC in place. */
            const ddvm_arm32_handoff handoff = {
                .entry_point = machine->firmware.handoff_entry,
                .stack_pointer = machine->firmware.initial_stack,
                .r0 = machine->cpu.r[0],
                .r1 = machine->cpu.r[1],
                .r2 = machine->cpu.r[2],
                .cpsr = DDVM_EXEC_INITIAL_CPSR
            };
            if (machine->firmware.boot_image_loaded) {
                if (machine->image_load_address != handoff.entry_point ||
                    machine->image_size < 4u ||
                    !find_load_ram(machine, handoff.entry_point,
                                   machine->image_size, true) ||
                    handoff.stack_pointer < 8u ||
                    !guest_ram_range(machine, handoff.stack_pointer - 8u,
                                     8u, true) ||
                    !ddvm_arm32_handoff_valid(&handoff)) {
                    firmware_fail(machine,
                                  DDVM_FIRMWARE_FAILURE_INVALID_HANDOFF);
                    return true;
                }
                machine->cpu.spsr[3] = handoff.cpsr;
                if (!ddvm_arm32_exception_return(&machine->cpu,
                                                 handoff.entry_point)) {
                    firmware_fail(machine,
                                  DDVM_FIRMWARE_FAILURE_INVALID_HANDOFF);
                    return true;
                }
                machine->cpu.r[13] = handoff.stack_pointer;
            }
            machine->firmware.status = DDVM_FIRMWARE_HANDED_OFF;
        } else if (machine->cpu.r[15] >= DDVM_MACHINE_VB1_FIRMWARE_BASE +
                                           DDVM_MACHINE_VB1_FIRMWARE_SIZE) {
            firmware_fail(machine, DDVM_FIRMWARE_FAILURE_INVALID_HANDOFF);
            return true;
        }
    }
    capture_exception(machine, old_mode, old_pc);
    machine->last_step_exception = machine->last_exception;
    machine->last_step_exception_address = machine->last_exception_address;
    if (machine->last_exception_address == old_pc &&
        machine->last_exception == DDVM_MACHINE_EXCEPTION_SVC) {
        if (!guest_syscall(machine)) {
            machine->stop_reason = DDVM_STOP_GUEST_FAULT;
            machine->running = false;
            machine->cpu.halted = true;
        }
    } else if (machine->last_exception_address == old_pc &&
               (machine->last_exception == DDVM_MACHINE_EXCEPTION_UNDEFINED ||
                machine->last_exception == DDVM_MACHINE_EXCEPTION_PREFETCH_ABORT ||
                machine->last_exception == DDVM_MACHINE_EXCEPTION_DATA_ABORT)) {
        machine->stop_reason = DDVM_STOP_GUEST_FAULT;
        machine->running = false;
        machine->cpu.halted = true;
    }
    if (!machine->running) ddvm_ramfs_init(&machine->ramfs);
    return true;
}

ddvm_stop_reason ddvm_machine_run(ddvm_machine *machine, uint64_t instruction_limit) {
    if (!machine || !machine->initialized || !machine->running || instruction_limit == 0u)
        return DDVM_STOP_REQUESTED;
    uint64_t steps = 0u;
    while (machine->running && steps < instruction_limit) {
        if (!ddvm_machine_step(machine)) {
            if (machine->stop_reason == DDVM_STOP_NONE) machine->stop_reason = DDVM_STOP_GUEST_FAULT;
            break;
        }
        ++steps;
    }
    if (machine->running) {
        machine->running = false;
        machine->cpu.halted = true;
        machine->stop_reason = DDVM_STOP_INSTRUCTION_LIMIT;
    }
    if (!machine->running) ddvm_ramfs_init(&machine->ramfs);
    return machine->stop_reason;
}

void ddvm_machine_tick(ddvm_machine *machine, uint32_t ticks) {
    if (!machine || !machine->initialized)
        return;

    ddvm_timer_tick(&machine->timer, ticks);
    ddvm_arm32_generic_timer_tick(&machine->cpu, ticks);
    sync_irq(machine);
}

void ddvm_machine_advance_time_ns(ddvm_machine *machine, uint64_t elapsed_ns) {
    if (!machine || !machine->initialized || !machine->running || elapsed_ns == 0u)
        return;

    const uint64_t frequency = machine->cpu.generic_timer_frequency;
    if (frequency == 0u)
        return;

    const uint64_t whole_seconds = elapsed_ns / UINT64_C(1000000000);
    const uint64_t remaining_ns = elapsed_ns % UINT64_C(1000000000);
    const uint64_t fractional = remaining_ns * frequency +
        machine->generic_timer_fractional_numerator;
    const uint64_t ticks = whole_seconds * frequency +
        fractional / UINT64_C(1000000000);
    machine->generic_timer_fractional_numerator =
        fractional % UINT64_C(1000000000);

    if (ticks != 0u) {
        machine->cpu.generic_timer_counter += ticks;
        sync_irq(machine);
    }
}

bool ddvm_machine_uart_receive(ddvm_machine *machine, uint8_t value) {
    if (!machine || !machine->initialized)
        return false;

    const bool accepted = ddvm_uart_receive(&machine->uart, value);
    sync_irq(machine);
    return accepted;
}

bool ddvm_machine_network_receive(ddvm_machine *machine,
                                  unsigned interface_id,
                                  const void *packet, size_t length) {
    if (!machine || !machine->initialized || machine->network_base == 0u)
        return false;
    if (!ddvm_net_controller_receive(&machine->network, interface_id,
                                     packet, length))
        return false;
    sync_irq(machine);
    return true;
}

bool ddvm_machine_network_dequeue_tx(ddvm_machine *machine,
                                     unsigned interface_id,
                                     void *packet, size_t capacity,
                                     size_t *length) {
    if (!machine || !machine->initialized || machine->network_base == 0u)
        return false;
    return ddvm_net_controller_dequeue_tx(&machine->network, interface_id,
                                          packet, capacity, length);
}

bool ddvm_machine_network_set_link(ddvm_machine *machine,
                                   unsigned interface_id, bool link_up) {
    if (!machine || !machine->initialized || machine->network_base == 0u)
        return false;
    return ddvm_net_controller_set_link(&machine->network, interface_id,
                                        link_up);
}
