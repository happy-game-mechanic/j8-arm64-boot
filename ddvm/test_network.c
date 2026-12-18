#include "network.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void select_interface(ddvm_memory_bus *bus, unsigned id) {
    assert(ddvm_bus_write(bus, 0x3000u + DDVM_NET_REG_SELECT, 4u, id));
}

static void test_virtual_network_controller(void) {
    ddvm_memory_bus bus;
    ddvm_irq_controller irqc;
    ddvm_net_controller network;
    uint32_t value = 0u;
    uint8_t frame[64];
    uint8_t received[64];
    size_t length = 0u;

    for (size_t i = 0; i < sizeof(frame); ++i) frame[i] = (uint8_t)i;
    assert(ddvm_bus_init(&bus));
    ddvm_irqc_init(&irqc);
    ddvm_net_controller_init(&network, &irqc, 7u);
    assert(ddvm_net_controller_map(&bus, &network, 0x3000u));
    assert(ddvm_bus_read(&bus, 0x3004u, 4u, DDVM_ACCESS_READ, &value));
    assert(value == DDVM_NET_VERSION);
    assert(!ddvm_bus_write(&bus, 0x3000u, 4u, DDVM_NET_INTERFACE_COUNT));

    select_interface(&bus, 0u);
    assert(ddvm_bus_write(&bus, 0x3100u, 4u,
                          DDVM_NET_CONTROL_ENABLE | DDVM_NET_CONTROL_RX_IRQ));
    assert(ddvm_net_controller_set_link(&network, 0u, true));
    assert(ddvm_bus_read(&bus, 0x3104u, 4u, DDVM_ACCESS_READ, &value));
    assert((value & (DDVM_NET_STATUS_ENABLED | DDVM_NET_STATUS_LINK_UP)) ==
           (DDVM_NET_STATUS_ENABLED | DDVM_NET_STATUS_LINK_UP));

    assert(ddvm_bus_write(&bus, 0x3114u, 4u, sizeof(frame)));
    for (size_t i = 0; i < sizeof(frame); ++i)
        assert(ddvm_bus_write(&bus, 0x3200u + (uint32_t)i, 1u, frame[i]));
    assert(ddvm_bus_write(&bus, 0x3118u, 4u, 1u));
    assert(ddvm_net_controller_dequeue_tx(&network, 0u, received,
                                           sizeof(received), &length));
    assert(length == sizeof(frame) &&
           memcmp(frame, received, sizeof(frame)) == 0);
    assert(!ddvm_net_controller_dequeue_tx(&network, 0u, received,
                                            sizeof(received), &length));

    for (size_t queued = 0; queued < DDVM_NET_QUEUE_DEPTH; ++queued) {
        assert(ddvm_bus_write(&bus, 0x3114u, 4u, sizeof(frame)));
        for (size_t i = 0; i < sizeof(frame); ++i)
            assert(ddvm_bus_write(&bus, 0x3200u + (uint32_t)i, 1u, frame[i]));
        assert(ddvm_bus_write(&bus, 0x3118u, 4u, 1u));
    }
    assert(ddvm_bus_read(&bus, 0x3104u, 4u, DDVM_ACCESS_READ, &value));
    assert((value & DDVM_NET_STATUS_TX_FULL) != 0u);
    assert(ddvm_bus_write(&bus, 0x3114u, 4u, sizeof(frame)));
    for (size_t i = 0; i < sizeof(frame); ++i)
        assert(ddvm_bus_write(&bus, 0x3200u + (uint32_t)i, 1u, frame[i]));
    assert(!ddvm_bus_write(&bus, 0x3118u, 4u, 1u));
    for (size_t queued = 0; queued < DDVM_NET_QUEUE_DEPTH; ++queued)
        assert(ddvm_net_controller_dequeue_tx(&network, 0u, received,
                                               sizeof(received), &length));

    assert(ddvm_net_controller_receive(&network, 0u, frame, sizeof(frame)));
    assert(ddvm_irqc_set_enabled(&irqc, 7u, true));
    assert(ddvm_irqc_irq_asserted(&irqc));
    assert(ddvm_bus_read(&bus, 0x311cu, 4u, DDVM_ACCESS_READ, &value));
    assert(value == sizeof(frame));
    memset(received, 0, sizeof(received));
    for (size_t i = 0; i < sizeof(frame); ++i) {
        assert(ddvm_bus_read(&bus, 0x3800u + (uint32_t)i, 1u,
                             DDVM_ACCESS_READ, &value));
        received[i] = (uint8_t)value;
    }
    assert(memcmp(frame, received, sizeof(frame)) == 0);
    assert(ddvm_bus_write(&bus, 0x3120u, 4u, 1u));
    assert(ddvm_bus_write(&bus, 0x300cu, 4u, 1u));
    assert(!ddvm_irqc_irq_asserted(&irqc));

    select_interface(&bus, 1u);
    assert(ddvm_bus_write(&bus, 0x3100u, 4u, DDVM_NET_CONTROL_ENABLE));
    assert(ddvm_net_controller_set_link(&network, 1u, true));
    for (size_t queued = 0; queued < DDVM_NET_QUEUE_DEPTH; ++queued)
        assert(ddvm_net_controller_receive(&network, 1u, frame, sizeof(frame)));
    assert(!ddvm_net_controller_receive(&network, 1u, frame, sizeof(frame)));
    assert(network.interfaces[1].rx_count == DDVM_NET_QUEUE_DEPTH);
    assert(!ddvm_irqc_irq_asserted(&irqc));
    for (size_t queued = 0; queued < DDVM_NET_QUEUE_DEPTH; ++queued) {
        assert(ddvm_bus_write(&bus, 0x3120u, 4u, 1u));
    }
    assert(!ddvm_net_controller_receive(&network, 4u, frame, sizeof(frame)));
    assert(!ddvm_net_controller_receive(&network, 1u, frame, 0u));
    assert(!ddvm_net_controller_receive(&network, 1u, frame,
                                         DDVM_NET_MIN_PACKET_SIZE - 1u));
    assert(!ddvm_net_controller_receive(&network, 1u, frame,
                                         DDVM_NET_MAX_PACKET_SIZE + 1u));
    assert(!ddvm_bus_write(&bus, 0x3114u, 4u, DDVM_NET_MIN_PACKET_SIZE - 1u));
    assert(!ddvm_bus_write(&bus, 0x3114u, 4u, DDVM_NET_MAX_PACKET_SIZE + 1u));
    assert(!ddvm_bus_write(&bus, 0x3110u, 4u, 1501u));
    assert(!ddvm_bus_read(&bus, 0x3200u, 4u, DDVM_ACCESS_READ, &value));
    assert(bus.fault.kind == DDVM_FAULT_DEVICE);

    select_interface(&bus, 0u);
    assert(ddvm_bus_read(&bus, 0x3104u, 4u, DDVM_ACCESS_READ, &value));
    assert((value & DDVM_NET_STATUS_RX_EMPTY) != 0u);
    assert(network.interfaces[0].mac[0] == 0x02u);
    assert(network.interfaces[1].mac[5] == 2u);
}


static void test_multiple_virtual_interfaces(void) {
    ddvm_memory_bus bus;
    ddvm_irq_controller irqc;
    ddvm_net_controller network;
    uint32_t value = 0u;
    uint8_t frames[DDVM_NET_INTERFACE_COUNT][64];
    uint8_t received[64];
    size_t length = 0u;
    const uint32_t base = 0x3000u;

    assert(ddvm_bus_init(&bus));
    ddvm_irqc_init(&irqc);
    ddvm_net_controller_init(&network, &irqc, 9u);
    assert(ddvm_net_controller_map(&bus, &network, base));
    assert(ddvm_bus_read(&bus, base + DDVM_NET_REG_INTERFACE_COUNT, 4u,
                         DDVM_ACCESS_READ, &value));
    assert(value == DDVM_NET_INTERFACE_COUNT);
    assert(ddvm_bus_read(&bus, base + DDVM_NET_REG_CAPABILITIES, 4u,
                         DDVM_ACCESS_READ, &value));
    assert((value & (DDVM_NET_CAP_MULTI_INTERFACE |
                     DDVM_NET_CAP_INDEPENDENT_MAC |
                     DDVM_NET_CAP_INDEPENDENT_QUEUES |
                     DDVM_NET_CAP_PER_INTERFACE_LINK)) ==
                    (DDVM_NET_CAP_MULTI_INTERFACE |
                     DDVM_NET_CAP_INDEPENDENT_MAC |
                     DDVM_NET_CAP_INDEPENDENT_QUEUES |
                     DDVM_NET_CAP_PER_INTERFACE_LINK));

    for (unsigned id = 0; id < DDVM_NET_INTERFACE_COUNT; ++id) {
        for (size_t byte = 0; byte < sizeof(frames[id]); ++byte)
            frames[id][byte] = (uint8_t)(byte + id * 17u);

        select_interface(&bus, id);
        assert(ddvm_bus_read(&bus, base + DDVM_NET_REG_MAC_LOW, 4u,
                             DDVM_ACCESS_READ, &value));
        assert(value == 0x00000002u);
        assert(ddvm_bus_read(&bus, base + DDVM_NET_REG_MAC_HIGH, 4u,
                             DDVM_ACCESS_READ, &value));
        assert(value == ((id + 1u) << 8));

        assert(ddvm_bus_write(&bus, base + DDVM_NET_REG_CONTROL, 4u,
                              DDVM_NET_CONTROL_ENABLE |
                              DDVM_NET_CONTROL_RX_IRQ));
        assert(ddvm_net_controller_set_link(&network, id, true));
        assert(ddvm_net_controller_receive(&network, id, frames[id],
                                            sizeof(frames[id])));

        assert(ddvm_bus_write(&bus, base + DDVM_NET_REG_TX_LENGTH, 4u,
                              sizeof(frames[id])));
        for (size_t byte = 0; byte < sizeof(frames[id]); ++byte)
            assert(ddvm_bus_write(&bus, base + DDVM_NET_REG_TX_DATA +
                                  (uint32_t)byte, 1u, frames[id][byte]));
        assert(ddvm_bus_write(&bus, base + DDVM_NET_REG_TX_SUBMIT, 4u, 1u));
    }

    assert(network.irq_status ==
           ((UINT32_C(1) << DDVM_NET_INTERFACE_COUNT) - 1u));
    assert(ddvm_irqc_set_enabled(&irqc, 9u, true));
    assert(ddvm_irqc_irq_asserted(&irqc));

    for (unsigned id = 0; id < DDVM_NET_INTERFACE_COUNT; ++id) {
        select_interface(&bus, id);
        assert(ddvm_bus_read(&bus, base + DDVM_NET_REG_STATUS, 4u,
                             DDVM_ACCESS_READ, &value));
        assert((value & (DDVM_NET_STATUS_ENABLED |
                         DDVM_NET_STATUS_LINK_UP)) ==
                        (DDVM_NET_STATUS_ENABLED |
                         DDVM_NET_STATUS_LINK_UP));
        assert(ddvm_bus_read(&bus, base + DDVM_NET_REG_RX_LENGTH, 4u,
                             DDVM_ACCESS_READ, &value));
        assert(value == sizeof(frames[id]));

        assert(ddvm_net_controller_dequeue_tx(&network, id, received,
                                               sizeof(received), &length));
        assert(length == sizeof(frames[id]));
        assert(memcmp(received, frames[id], length) == 0);
        assert(!ddvm_net_controller_dequeue_tx(&network, id, received,
                                                sizeof(received), &length));

        assert(ddvm_bus_write(&bus, base + DDVM_NET_REG_RX_POP, 4u, 1u));
        assert((network.irq_status & (UINT32_C(1) << id)) == 0u);
    }

    assert(network.irq_status == 0u);
    assert(!ddvm_irqc_irq_asserted(&irqc));
}

int main(void) {
    test_virtual_network_controller();
    test_multiple_virtual_interfaces();
    puts("DDVM virtual network controller tests: PASS");
    return 0;
}
