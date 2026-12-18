#ifndef DDVM_NETWORK_H
#define DDVM_NETWORK_H

#include "arm32.h"
#include "devices.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DDVM_NET_INTERFACE_COUNT 4u
#define DDVM_NET_QUEUE_DEPTH 4u
#define DDVM_NET_MIN_PACKET_SIZE 14u
#define DDVM_NET_MAX_PACKET_SIZE 1518u
#define DDVM_NET_MMIO_SIZE 0x1000u

#define DDVM_NET_REG_SELECT 0x000u
#define DDVM_NET_REG_VERSION 0x004u
#define DDVM_NET_REG_IRQ_STATUS 0x008u
#define DDVM_NET_REG_IRQ_ACK 0x00cu
#define DDVM_NET_REG_INTERFACE_COUNT 0x010u
#define DDVM_NET_REG_CAPABILITIES 0x014u
#define DDVM_NET_REG_CONTROL 0x100u
#define DDVM_NET_REG_STATUS 0x104u
#define DDVM_NET_REG_MAC_LOW 0x108u
#define DDVM_NET_REG_MAC_HIGH 0x10cu
#define DDVM_NET_REG_MTU 0x110u
#define DDVM_NET_REG_TX_LENGTH 0x114u
#define DDVM_NET_REG_TX_SUBMIT 0x118u
#define DDVM_NET_REG_RX_LENGTH 0x11cu
#define DDVM_NET_REG_RX_POP 0x120u
#define DDVM_NET_REG_TX_DATA 0x200u
#define DDVM_NET_REG_RX_DATA 0x800u

#define DDVM_NET_CONTROL_ENABLE UINT32_C(1)
#define DDVM_NET_CONTROL_RX_IRQ UINT32_C(2)
#define DDVM_NET_STATUS_ENABLED UINT32_C(1)
#define DDVM_NET_STATUS_LINK_UP UINT32_C(2)
#define DDVM_NET_STATUS_TX_FULL UINT32_C(4)
#define DDVM_NET_STATUS_RX_EMPTY UINT32_C(8)
#define DDVM_NET_VERSION UINT32_C(0x00010000)
#define DDVM_NET_CAP_MULTI_INTERFACE UINT32_C(1)
#define DDVM_NET_CAP_INDEPENDENT_MAC UINT32_C(2)
#define DDVM_NET_CAP_INDEPENDENT_QUEUES UINT32_C(4)
#define DDVM_NET_CAP_PER_INTERFACE_LINK UINT32_C(8)

typedef struct {
    uint16_t length;
    uint8_t bytes[DDVM_NET_MAX_PACKET_SIZE];
} ddvm_net_packet;

typedef struct {
    uint32_t control;
    bool link_up;
    uint8_t mac[6];
    uint16_t mtu;
    uint16_t tx_length;
    uint8_t tx_staging[DDVM_NET_MAX_PACKET_SIZE];
    ddvm_net_packet tx_queue[DDVM_NET_QUEUE_DEPTH];
    size_t tx_head, tx_count;
    ddvm_net_packet rx_queue[DDVM_NET_QUEUE_DEPTH];
    size_t rx_head, rx_count;
    size_t rx_read_offset;
} ddvm_net_interface;

typedef struct {
    ddvm_net_interface interfaces[DDVM_NET_INTERFACE_COUNT];
    unsigned selected_interface;
    uint32_t irq_status;
    ddvm_irq_controller *irqc;
    unsigned irq_number;
} ddvm_net_controller;

void ddvm_net_controller_init(ddvm_net_controller *controller,
                              ddvm_irq_controller *irqc, unsigned irq_number);
bool ddvm_net_controller_set_link(ddvm_net_controller *controller,
                                   unsigned interface_id, bool link_up);
bool ddvm_net_controller_receive(ddvm_net_controller *controller,
                                 unsigned interface_id, const void *packet,
                                 size_t length);
bool ddvm_net_controller_dequeue_tx(ddvm_net_controller *controller,
                                    unsigned interface_id, void *packet,
                                    size_t capacity, size_t *length);
bool ddvm_net_controller_map(ddvm_memory_bus *bus,
                             ddvm_net_controller *controller,
                             uint32_t base);

#endif
