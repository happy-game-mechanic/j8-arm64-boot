#ifndef DDVM_GUEST_NET_H
#define DDVM_GUEST_NET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DDVM_GUEST_NET_MAX_FRAME 1518u
#define DDVM_GUEST_NET_ETH_HEADER 14u
#define DDVM_GUEST_NET_ETH_IPV4 0x0800u
#define DDVM_GUEST_NET_ETH_ARP 0x0806u
#define DDVM_GUEST_NET_IPV4_HEADER_MIN 20u
#define DDVM_GUEST_NET_ARP_PACKET_SIZE 28u

typedef struct {
    volatile uint8_t *mmio;
    unsigned interface_id;
    uint8_t mac[6];
    bool initialized;
} ddvm_guest_net;

typedef struct {
    uint8_t destination[6];
    uint8_t source[6];
    uint16_t ethertype;
    const uint8_t *payload;
    size_t payload_length;
} ddvm_guest_eth_view;

typedef struct {
    uint8_t source_mac[6];
    uint8_t destination_mac[6];
    uint32_t source_ipv4;
    uint32_t destination_ipv4;
    uint8_t operation;
} ddvm_guest_arp_view;

typedef struct {
    uint8_t protocol;
    uint8_t ttl;
    uint32_t source_ipv4;
    uint32_t destination_ipv4;
    const uint8_t *payload;
    size_t payload_length;
} ddvm_guest_ipv4_view;

/* mmio_base is the mapped DDVM network-controller base address. */
bool ddvm_guest_net_init(ddvm_guest_net *net, uintptr_t mmio_base,
                         unsigned interface_id);
bool ddvm_guest_net_set_enabled(ddvm_guest_net *net, bool enabled);
bool ddvm_guest_net_link_up(const ddvm_guest_net *net);
bool ddvm_guest_net_send(ddvm_guest_net *net, const void *frame, size_t length);
bool ddvm_guest_net_receive(ddvm_guest_net *net, void *frame, size_t capacity,
                            size_t *length);

bool ddvm_guest_eth_parse(const void *frame, size_t length,
                          ddvm_guest_eth_view *view);
size_t ddvm_guest_arp_build_request(void *frame, size_t capacity,
                                    const uint8_t source_mac[6],
                                    uint32_t source_ipv4,
                                    uint32_t target_ipv4);
bool ddvm_guest_arp_parse(const void *packet, size_t length,
                          ddvm_guest_arp_view *view);
bool ddvm_guest_ipv4_parse(const void *packet, size_t length,
                           ddvm_guest_ipv4_view *view);
uint16_t ddvm_guest_ipv4_checksum(const void *header, size_t length);

#endif
