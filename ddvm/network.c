#include "network.h"

#include <string.h>

static uint32_t interface_bit(unsigned interface_id) {
    return UINT32_C(1) << interface_id;
}

static void update_irq(ddvm_net_controller *controller) {
    if (!controller || !controller->irqc) return;
    if (controller->irq_status != 0u)
        (void)ddvm_irqc_raise(controller->irqc, controller->irq_number);
    else
        (void)ddvm_irqc_acknowledge(controller->irqc, controller->irq_number);
}

void ddvm_net_controller_init(ddvm_net_controller *controller,
                              ddvm_irq_controller *irqc, unsigned irq_number) {
    if (!controller) return;
    memset(controller, 0, sizeof(*controller));
    controller->irqc = irqc;
    controller->irq_number = irq_number;
    for (unsigned i = 0; i < DDVM_NET_INTERFACE_COUNT; ++i) {
        ddvm_net_interface *interface = &controller->interfaces[i];
        interface->mtu = 1500u;
        interface->mac[0] = 0x02u;
        interface->mac[5] = (uint8_t)(i + 1u);
    }
}

bool ddvm_net_controller_set_link(ddvm_net_controller *controller,
                                   unsigned interface_id, bool link_up) {
    if (!controller || interface_id >= DDVM_NET_INTERFACE_COUNT) return false;
    controller->interfaces[interface_id].link_up = link_up;
    return true;
}

bool ddvm_net_controller_receive(ddvm_net_controller *controller,
                                 unsigned interface_id, const void *packet,
                                 size_t length) {
    if (!controller || interface_id >= DDVM_NET_INTERFACE_COUNT ||
        !packet || length < DDVM_NET_MIN_PACKET_SIZE ||
        length > DDVM_NET_MAX_PACKET_SIZE)
        return false;
    ddvm_net_interface *interface = &controller->interfaces[interface_id];
    if (!(interface->control & DDVM_NET_CONTROL_ENABLE) ||
        !interface->link_up || interface->rx_count == DDVM_NET_QUEUE_DEPTH ||
        length > interface->mtu + 18u)
        return false;
    size_t tail = (interface->rx_head + interface->rx_count) %
                  DDVM_NET_QUEUE_DEPTH;
    interface->rx_queue[tail].length = (uint16_t)length;
    memcpy(interface->rx_queue[tail].bytes, packet, length);
    ++interface->rx_count;
    if (interface->control & DDVM_NET_CONTROL_RX_IRQ)
        controller->irq_status |= interface_bit(interface_id);
    update_irq(controller);
    return true;
}

bool ddvm_net_controller_dequeue_tx(ddvm_net_controller *controller,
                                    unsigned interface_id, void *packet,
                                    size_t capacity, size_t *length) {
    if (!controller || interface_id >= DDVM_NET_INTERFACE_COUNT ||
        !packet || !length)
        return false;
    ddvm_net_interface *interface = &controller->interfaces[interface_id];
    if (interface->tx_count == 0u) return false;
    const ddvm_net_packet *queued = &interface->tx_queue[interface->tx_head];
    if (capacity < queued->length) return false;
    memcpy(packet, queued->bytes, queued->length);
    *length = queued->length;
    interface->tx_head = (interface->tx_head + 1u) % DDVM_NET_QUEUE_DEPTH;
    --interface->tx_count;
    return true;
}

static bool selected_interface(ddvm_net_controller *controller,
                               ddvm_net_interface **interface) {
    if (!controller || !interface ||
        controller->selected_interface >= DDVM_NET_INTERFACE_COUNT)
        return false;
    *interface = &controller->interfaces[controller->selected_interface];
    return true;
}

static bool network_read(void *context, uint32_t offset, unsigned width,
                         uint32_t *value) {
    ddvm_net_controller *controller = context;
    ddvm_net_interface *interface = NULL;
    if (!controller || !value) return false;
    if (width == 4u && (offset & 3u) == 0u) {
        if (offset == DDVM_NET_REG_SELECT) {
            *value = controller->selected_interface;
            return true;
        }
        if (offset == DDVM_NET_REG_VERSION) {
            *value = DDVM_NET_VERSION;
            return true;
        }
        if (offset == DDVM_NET_REG_INTERFACE_COUNT) {
            *value = DDVM_NET_INTERFACE_COUNT;
            return true;
        }
        if (offset == DDVM_NET_REG_CAPABILITIES) {
            *value = DDVM_NET_CAP_MULTI_INTERFACE |
                     DDVM_NET_CAP_INDEPENDENT_MAC |
                     DDVM_NET_CAP_INDEPENDENT_QUEUES |
                     DDVM_NET_CAP_PER_INTERFACE_LINK;
            return true;
        }
        if (offset == DDVM_NET_REG_IRQ_STATUS) {
            *value = controller->irq_status;
            return true;
        }
        if (!selected_interface(controller, &interface)) return false;
        switch (offset) {
        case DDVM_NET_REG_CONTROL:
            *value = interface->control;
            return true;
        case DDVM_NET_REG_STATUS:
            *value = (interface->control & DDVM_NET_CONTROL_ENABLE
                          ? DDVM_NET_STATUS_ENABLED : 0u) |
                     (interface->link_up ? DDVM_NET_STATUS_LINK_UP : 0u) |
                     (interface->tx_count == DDVM_NET_QUEUE_DEPTH
                          ? DDVM_NET_STATUS_TX_FULL : 0u) |
                     (interface->rx_count == 0u
                          ? DDVM_NET_STATUS_RX_EMPTY : 0u);
            return true;
        case DDVM_NET_REG_MAC_LOW:
            *value = (uint32_t)interface->mac[0] |
                     ((uint32_t)interface->mac[1] << 8) |
                     ((uint32_t)interface->mac[2] << 16) |
                     ((uint32_t)interface->mac[3] << 24);
            return true;
        case DDVM_NET_REG_MAC_HIGH:
            *value = (uint32_t)interface->mac[4] |
                     ((uint32_t)interface->mac[5] << 8);
            return true;
        case DDVM_NET_REG_MTU:
            *value = interface->mtu;
            return true;
        case DDVM_NET_REG_TX_LENGTH:
            *value = interface->tx_length;
            return true;
        case DDVM_NET_REG_RX_LENGTH:
            *value = interface->rx_count
                ? interface->rx_queue[interface->rx_head].length : 0u;
            return true;
        default:
            return false;
        }
    }
    if (width == 1u && offset >= DDVM_NET_REG_RX_DATA &&
        offset < DDVM_NET_REG_RX_DATA + DDVM_NET_MAX_PACKET_SIZE) {
        if (!selected_interface(controller, &interface) ||
            interface->rx_count == 0u)
            return false;
        const ddvm_net_packet *packet = &interface->rx_queue[interface->rx_head];
        if (interface->rx_read_offset >= packet->length) return false;
        *value = packet->bytes[interface->rx_read_offset++];
        return true;
    }
    return false;
}

static bool network_write(void *context, uint32_t offset, unsigned width,
                          uint32_t value) {
    ddvm_net_controller *controller = context;
    ddvm_net_interface *interface = NULL;
    if (!controller) return false;
    if (width == 4u && (offset & 3u) == 0u) {
        if (offset == DDVM_NET_REG_SELECT) {
            if (value >= DDVM_NET_INTERFACE_COUNT) return false;
            controller->selected_interface = (unsigned)value;
            return true;
        }
        if (offset == DDVM_NET_REG_IRQ_ACK) {
            controller->irq_status &= ~value;
            update_irq(controller);
            return true;
        }
        if (!selected_interface(controller, &interface)) return false;
        switch (offset) {
        case DDVM_NET_REG_CONTROL:
            interface->control = value &
                (DDVM_NET_CONTROL_ENABLE | DDVM_NET_CONTROL_RX_IRQ);
            return true;
        case DDVM_NET_REG_MAC_LOW:
            interface->mac[0] = (uint8_t)value;
            interface->mac[1] = (uint8_t)(value >> 8);
            interface->mac[2] = (uint8_t)(value >> 16);
            interface->mac[3] = (uint8_t)(value >> 24);
            return true;
        case DDVM_NET_REG_MAC_HIGH:
            if (value > UINT16_MAX) return false;
            interface->mac[4] = (uint8_t)value;
            interface->mac[5] = (uint8_t)(value >> 8);
            return true;
        case DDVM_NET_REG_MTU:
            if (value < 576u || value > 1500u) return false;
            interface->mtu = (uint16_t)value;
            return true;
        case DDVM_NET_REG_TX_LENGTH:
            if (value < DDVM_NET_MIN_PACKET_SIZE ||
                value > interface->mtu + 18u ||
                value > DDVM_NET_MAX_PACKET_SIZE)
                return false;
            interface->tx_length = (uint16_t)value;
            return true;
        case DDVM_NET_REG_TX_SUBMIT: {
            if (value != 1u || interface->tx_length == 0u ||
                !(interface->control & DDVM_NET_CONTROL_ENABLE) ||
                !interface->link_up ||
                interface->tx_count == DDVM_NET_QUEUE_DEPTH)
                return false;
            size_t tail = (interface->tx_head + interface->tx_count) %
                          DDVM_NET_QUEUE_DEPTH;
            interface->tx_queue[tail].length = interface->tx_length;
            memcpy(interface->tx_queue[tail].bytes, interface->tx_staging,
                   interface->tx_length);
            ++interface->tx_count;
            interface->tx_length = 0u;
            return true;
        }
        case DDVM_NET_REG_RX_POP:
            if (value != 1u || interface->rx_count == 0u) return false;
            interface->rx_head = (interface->rx_head + 1u) %
                                 DDVM_NET_QUEUE_DEPTH;
            --interface->rx_count;
            interface->rx_read_offset = 0u;
            if (interface->rx_count == 0u)
                controller->irq_status &= ~interface_bit(
                    controller->selected_interface);
            update_irq(controller);
            return true;
        default:
            return false;
        }
    }
    if (width == 1u && offset >= DDVM_NET_REG_TX_DATA &&
        offset < DDVM_NET_REG_TX_DATA + DDVM_NET_MAX_PACKET_SIZE) {
        if (!selected_interface(controller, &interface)) return false;
        size_t index = (size_t)(offset - DDVM_NET_REG_TX_DATA);
        if (index >= interface->tx_length || index >= DDVM_NET_MAX_PACKET_SIZE)
            return false;
        interface->tx_staging[index] = (uint8_t)value;
        return true;
    }
    return false;
}

bool ddvm_net_controller_map(ddvm_memory_bus *bus,
                             ddvm_net_controller *controller,
                             uint32_t base) {
    if (!bus || !controller) return false;
    return ddvm_bus_map_mmio(bus, base, DDVM_NET_MMIO_SIZE,
                             DDVM_MEM_READ | DDVM_MEM_WRITE,
                             controller, network_read, network_write);
}
