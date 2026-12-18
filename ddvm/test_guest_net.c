#include "net.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void test_ethernet(void) {
    uint8_t f[64] = {0};
    ddvm_guest_eth_view v;
    f[12] = 0x08; f[13] = 0x06;
    assert(ddvm_guest_eth_parse(f, sizeof(f), &v));
    assert(v.ethertype == DDVM_GUEST_NET_ETH_ARP);
    assert(v.payload_length == sizeof(f) - 14u);
    assert(!ddvm_guest_eth_parse(f, 13u, &v));
}
static void test_arp(void) {
    uint8_t frame[42], mac[6] = {2,3,4,5,6,7};
    ddvm_guest_arp_view v;
    assert(ddvm_guest_arp_build_request(frame, sizeof(frame), mac,
                                        0xc0a80102u, 0xc0a80101u) == 42u);
    assert(frame[0] == 0xffu && frame[12] == 0x08u && frame[13] == 0x06u);
    assert(ddvm_guest_arp_parse(frame + 14u, 28u, &v));
    assert(v.operation == 1u && v.source_ipv4 == 0xc0a80102u);
    assert(v.destination_ipv4 == 0xc0a80101u);
    assert(memcmp(v.source_mac, mac, 6u) == 0);
    frame[16] = 0x00u;
    assert(!ddvm_guest_arp_parse(frame + 14u, 28u, &v));
}
static void test_ipv4(void) {
    uint8_t p[24] = {0x45,0,0,24,0,1,0,0,64,17,0,0,
                     192,168,1,2,192,168,1,1,1,2,3,4};
    ddvm_guest_ipv4_view v;
    const uint16_t sum = ddvm_guest_ipv4_checksum(p, 20u);
    p[10] = (uint8_t)(sum >> 8); p[11] = (uint8_t)sum;
    assert(ddvm_guest_ipv4_parse(p, sizeof(p), &v));
    assert(v.protocol == 17u && v.ttl == 64u && v.payload_length == 4u);
    p[8] = 0u;
    assert(!ddvm_guest_ipv4_parse(p, sizeof(p), &v));
    p[8] = 64u; p[0] = 0x44u;
    assert(!ddvm_guest_ipv4_parse(p, sizeof(p), &v));
}
int main(void) {
    test_ethernet(); test_arp(); test_ipv4();
    puts("guest network protocol tests: PASS");
    return 0;
}
