#include "devices.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#define GICD_BASE UINT32_C(0x08000000)
#define GICC_BASE UINT32_C(0x08010000)
#define GICD_CTLR 0x000u
#define GICD_ISENABLER 0x100u
#define GICD_IPRIORITYR 0x400u
#define GICD_ITARGETSR 0x800u
#define GICC_CTLR 0x000u
#define GICC_PMR 0x004u
#define GICC_IAR 0x00cu
#define GICC_EOIR 0x010u
#define GICC_HPPIR 0x018u

static void write32(ddvm_memory_bus *bus, uint32_t address, uint32_t value) {
    assert(ddvm_bus_write(bus, address, 4u, value));
}
static uint32_t read32(ddvm_memory_bus *bus, uint32_t address) {
    uint32_t value = 0u;
    assert(ddvm_bus_read(bus, address, 4u, DDVM_ACCESS_READ, &value));
    return value;
}

int main(void) {
    ddvm_memory_bus bus;
    ddvm_gicv2 gic;
    assert(ddvm_bus_init(&bus));
    ddvm_gicv2_init(&gic);
    assert(ddvm_gicv2_map(&bus, &gic, GICD_BASE, GICC_BASE));
    assert(bus.region_count == 2u);

    /* Pending interrupts remain masked until the individual IRQ is enabled. */
    assert(read32(&bus, GICD_BASE + 4u) == 1u);
    assert(ddvm_gicv2_raise(&gic, 40u));
    assert(!ddvm_gicv2_irq_asserted(&gic));
    write32(&bus, GICD_BASE + GICD_CTLR, 1u);
    assert(!ddvm_gicv2_irq_asserted(&gic));
    write32(&bus, GICC_BASE + GICC_CTLR, 1u);
    assert(!ddvm_gicv2_irq_asserted(&gic));

    /* Enable IRQs 40 and 41; lower numeric priority wins arbitration. */
    write32(&bus, GICD_BASE + GICD_ISENABLER + 4u,
            (1u << 8) | (1u << 9));
    assert(ddvm_bus_write(&bus, GICD_BASE + GICD_IPRIORITYR + 40u,
                          1u, 0x40u));
    assert(ddvm_bus_write(&bus, GICD_BASE + GICD_IPRIORITYR + 41u,
                          1u, 0x20u));
    assert(ddvm_gicv2_raise(&gic, 41u));
    assert(read32(&bus, GICC_BASE + GICC_HPPIR) == 41u);
    assert(read32(&bus, GICC_BASE + GICC_IAR) == 41u);
    assert((gic.active & (UINT64_C(1) << 41)) != 0u);
    assert((gic.pending & (UINT64_C(1) << 41)) == 0u);

    /* A lower-priority interrupt cannot pre-empt the active higher one. */
    assert(!ddvm_gicv2_irq_asserted(&gic));
    write32(&bus, GICC_BASE + GICC_EOIR, 41u);
    assert(ddvm_gicv2_irq_asserted(&gic));
    assert(read32(&bus, GICC_BASE + GICC_IAR) == 40u);
    write32(&bus, GICC_BASE + GICC_EOIR, 40u);
    assert(!ddvm_gicv2_irq_asserted(&gic));
    assert(read32(&bus, GICC_BASE + GICC_IAR) == DDVM_GICV2_SPURIOUS_ID);

    /* PMR masks priorities equal to or numerically above its threshold. */
    write32(&bus, GICC_BASE + GICC_PMR, 0x10u);
    assert(ddvm_gicv2_raise(&gic, 40u));
    assert(!ddvm_gicv2_irq_asserted(&gic));
    assert(read32(&bus, GICC_BASE + GICC_IAR) == DDVM_GICV2_SPURIOUS_ID);
    write32(&bus, GICC_BASE + GICC_PMR, 0x50u);
    assert(ddvm_gicv2_irq_asserted(&gic));
    assert(read32(&bus, GICC_BASE + GICC_IAR) == 40u);
    write32(&bus, GICC_BASE + GICC_EOIR, 40u);

    /* Disable clears delivery without discarding a pending interrupt. */
    write32(&bus, GICD_BASE + 0x184u, 1u << 8);
    assert(ddvm_gicv2_raise(&gic, 40u));
    assert(!ddvm_gicv2_irq_asserted(&gic));
    write32(&bus, GICD_BASE + GICD_ISENABLER + 4u, 1u << 8);
    assert(ddvm_gicv2_irq_asserted(&gic));

    /* SPI target routing honors the single implemented CPU target bit. */
    assert(ddvm_bus_write(&bus, GICD_BASE + GICD_ITARGETSR + 40u,
                          1u, 0u));
    assert(!ddvm_gicv2_irq_asserted(&gic));
    assert(ddvm_bus_write(&bus, GICD_BASE + GICD_ITARGETSR + 40u,
                          1u, 1u));
    assert(ddvm_gicv2_irq_asserted(&gic));
    assert(read32(&bus, GICD_BASE + 0xc00u) == UINT32_C(0x55555555));

    puts("DDVM GICv2 distributor, CPU interface, priority and EOI: PASS");
    return 0;
}
