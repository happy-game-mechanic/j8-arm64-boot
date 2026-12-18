#include "net.h"

#define REG_SELECT 0x000u
#define REG_INTERFACE_COUNT 0x010u
#define REG_CAPABILITIES 0x014u
#define REG_CONTROL 0x100u
#define REG_STATUS 0x104u
#define REG_MAC_LOW 0x108u
#define REG_MAC_HIGH 0x10cu
#define REG_TX_LENGTH 0x114u
#define REG_TX_SUBMIT 0x118u
#define REG_RX_LENGTH 0x11cu
#define REG_RX_POP 0x120u
#define REG_TX_DATA 0x200u
#define REG_RX_DATA 0x800u
#define CONTROL_ENABLE 1u
#define CONTROL_RX_IRQ 2u
#define STATUS_ENABLED 1u
#define STATUS_LINK_UP 2u
#define STATUS_TX_FULL 4u
#define CAP_MULTI_INTERFACE 1u
#define CAP_INDEPENDENT_MAC 2u
#define CAP_INDEPENDENT_QUEUES 4u
#define CAP_PER_INTERFACE_LINK 8u

static uint32_t mmio_read32(const ddvm_guest_net *net, uint32_t offset) {
    volatile uint32_t *reg = (volatile uint32_t *)(net->mmio + offset);
    return *reg;
}
static void mmio_write32(ddvm_guest_net *net, uint32_t offset, uint32_t value) {
    volatile uint32_t *reg = (volatile uint32_t *)(net->mmio + offset);
    *reg = value;
}
static uint16_t read_be16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}
static uint32_t read_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}
static void write_be16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v;
}
static void write_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}
static void copy_bytes(uint8_t *d, const uint8_t *s, size_t n) {
    for (size_t i = 0; i < n; ++i) d[i] = s[i];
}

bool ddvm_guest_net_init(ddvm_guest_net *net, uintptr_t mmio_base,
                         unsigned interface_id) {
    if (!net || !mmio_base || interface_id >= 4u) return false;
    net->mmio = (volatile uint8_t *)mmio_base;
    net->interface_id = interface_id;
    net->initialized = false;
    mmio_write32(net, REG_SELECT, interface_id);
    if (mmio_read32(net, REG_INTERFACE_COUNT) < 4u) return false;
    const uint32_t caps = mmio_read32(net, REG_CAPABILITIES);
    const uint32_t required = CAP_MULTI_INTERFACE | CAP_INDEPENDENT_MAC |
                              CAP_INDEPENDENT_QUEUES | CAP_PER_INTERFACE_LINK;
    if ((caps & required) != required) return false;
    const uint32_t low = mmio_read32(net, REG_MAC_LOW);
    const uint32_t high = mmio_read32(net, REG_MAC_HIGH);
    net->mac[0] = (uint8_t)low; net->mac[1] = (uint8_t)(low >> 8);
    net->mac[2] = (uint8_t)(low >> 16); net->mac[3] = (uint8_t)(low >> 24);
    net->mac[4] = (uint8_t)high; net->mac[5] = (uint8_t)(high >> 8);
    net->initialized = true;
    return true;
}

bool ddvm_guest_net_set_enabled(ddvm_guest_net *net, bool enabled) {
    if (!net || !net->initialized) return false;
    mmio_write32(net, REG_SELECT, net->interface_id);
    mmio_write32(net, REG_CONTROL, enabled ? CONTROL_ENABLE : 0u);
    return true;
}

bool ddvm_guest_net_link_up(const ddvm_guest_net *net) {
    if (!net || !net->initialized) return false;
    mmio_write32((ddvm_guest_net *)net, REG_SELECT, net->interface_id);
    return (mmio_read32(net, REG_STATUS) & STATUS_LINK_UP) != 0u;
}

bool ddvm_guest_net_send(ddvm_guest_net *net, const void *frame, size_t length) {
    if (!net || !net->initialized || !frame ||
        length < DDVM_GUEST_NET_ETH_HEADER || length > DDVM_GUEST_NET_MAX_FRAME)
        return false;
    mmio_write32(net, REG_SELECT, net->interface_id);
    const uint32_t status = mmio_read32(net, REG_STATUS);\n    if ((status & (STATUS_ENABLED | STATUS_LINK_UP)) !=\n        (STATUS_ENABLED | STATUS_LINK_UP) || (status & STATUS_TX_FULL)) return false;
    mmio_write32(net, REG_TX_LENGTH, (uint32_t)length);
    const uint8_t *bytes = frame;
    for (size_t i = 0; i < length; ++i) net->mmio[REG_TX_DATA + i] = bytes[i];
    mmio_write32(net, REG_TX_SUBMIT, 1u);
    return true;
}

bool ddvm_guest_net_receive(ddvm_guest_net *net, void *frame, size_t capacity,
                            size_t *length) {
    if (!net || !net->initialized || !frame || !length) return false;
    mmio_write32(net, REG_SELECT, net->interface_id);
    const uint32_t pending = mmio_read32(net, REG_RX_LENGTH);
    if (pending < DDVM_GUEST_NET_ETH_HEADER || pending > DDVM_GUEST_NET_MAX_FRAME ||
        capacity < pending) return false;
    uint8_t *bytes = frame;
    for (uint32_t i = 0; i < pending; ++i) bytes[i] = net->mmio[REG_RX_DATA + i];
    mmio_write32(net, REG_RX_POP, 1u);
    *length = pending;
    return true;
}

bool ddvm_guest_eth_parse(const void *frame, size_t length,
                          ddvm_guest_eth_view *view) {
    if (!frame || !view || length < DDVM_GUEST_NET_ETH_HEADER) return false;
    const uint8_t *b = frame;
    copy_bytes(view->destination, b, 6u);
    copy_bytes(view->source, b + 6u, 6u);
    view->ethertype = read_be16(b + 12u);
    view->payload = b + DDVM_GUEST_NET_ETH_HEADER;
    view->payload_length = length - DDVM_GUEST_NET_ETH_HEADER;
    return true;
}

size_t ddvm_guest_arp_build_request(void *frame, size_t capacity,
                                    const uint8_t source_mac[6],
                                    uint32_t source_ipv4,
                                    uint32_t target_ipv4) {
    if (!frame || !source_mac || capacity < 42u) return 0u;
    uint8_t *b = frame;
    for (size_t i = 0; i < 6u; ++i) b[i] = 0xffu;
    copy_bytes(b + 6u, source_mac, 6u);
    write_be16(b + 12u, DDVM_GUEST_NET_ETH_ARP);
    write_be16(b + 14u, 1u);       /* Ethernet */
    write_be16(b + 16u, DDVM_GUEST_NET_ETH_IPV4);
    b[18] = 6u; b[19] = 4u;
    write_be16(b + 20u, 1u);       /* ARP request */
    copy_bytes(b + 22u, source_mac, 6u);
    write_be32(b + 28u, source_ipv4);
    for (size_t i = 32u; i < 38u; ++i) b[i] = 0u;
    write_be32(b + 38u, target_ipv4);
    return 42u;
}

bool ddvm_guest_arp_parse(const void *packet, size_t length,
                          ddvm_guest_arp_view *view) {
    if (!packet || !view || length < DDVM_GUEST_NET_ARP_PACKET_SIZE) return false;
    const uint8_t *b = packet;
    if (read_be16(b) != 1u || read_be16(b + 2u) != DDVM_GUEST_NET_ETH_IPV4 ||
        b[4] != 6u || b[5] != 4u) return false;
    const uint16_t op = read_be16(b + 6u);
    if (op != 1u && op != 2u) return false;
    copy_bytes(view->source_mac, b + 8u, 6u);
    copy_bytes(view->destination_mac, b + 18u, 6u);
    view->source_ipv4 = read_be32(b + 14u);
    view->destination_ipv4 = read_be32(b + 24u);
    view->operation = (uint8_t)op;
    return true;
}

uint16_t ddvm_guest_ipv4_checksum(const void *header, size_t length) {
    if (!header || length < DDVM_GUEST_NET_IPV4_HEADER_MIN || (length & 1u))
        return 0u;
    const uint8_t *b = header;
    uint32_t sum = 0u;
    for (size_t i = 0; i < length; i += 2u) {
        sum += read_be16(b + i);
        if (sum > 0xffffu) sum = (sum & 0xffffu) + (sum >> 16);
    }
    while (sum >> 16) sum = (sum & 0xffffu) + (sum >> 16);
    return (uint16_t)~sum;
}

bool ddvm_guest_ipv4_parse(const void *packet, size_t length,
                           ddvm_guest_ipv4_view *view) {
    if (!packet || !view || length < DDVM_GUEST_NET_IPV4_HEADER_MIN) return false;
    const uint8_t *b = packet;
    if ((b[0] >> 4) != 4u) return false;
    const size_t header_length = (size_t)(b[0] & 0x0fu) * 4u;
    if (header_length < DDVM_GUEST_NET_IPV4_HEADER_MIN ||
        header_length > length) return false;
    const uint16_t total = read_be16(b + 2u);
    if (total < header_length || total > length ||
        ddvm_guest_ipv4_checksum(b, header_length) != 0u) return false;
    view->protocol = b[9];
    view->ttl = b[8];
    view->source_ipv4 = read_be32(b + 12u);
    view->destination_ipv4 = read_be32(b + 16u);
    view->payload = b + header_length;
    view->payload_length = (size_t)total - header_length;
    return true;
}
