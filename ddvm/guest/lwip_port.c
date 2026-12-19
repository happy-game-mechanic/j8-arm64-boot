#include "lwip_port.h"
#include "net.h"
#include "runtime.h"

#include "lwip/etharp.h"
#include "netif/ethernet.h"
#include "lwip/init.h"
#include "lwip/ip4_addr.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/timeouts.h"
#include "lwip/udp.h"

#define DDVM_LWIP_INTERFACE_COUNT 4u
#define DDVM_LWIP_MMIO_BASE UINT32_C(0x10001000)

static ddvm_guest_net ddvm_devices[DDVM_LWIP_INTERFACE_COUNT];
static struct netif ddvm_netifs[DDVM_LWIP_INTERFACE_COUNT];
static uint8_t ddvm_frame[DDVM_GUEST_NET_MAX_FRAME];
static unsigned ddvm_initialized_count;
static bool ddvm_stack_ready;
static uint32_t ddvm_random_state = UINT32_C(0x6d2b79f5);
static struct udp_pcb *ddvm_probe_pcb;
static bool ddvm_probe_complete;
static bool ddvm_probe_reported;
static bool ddvm_probe_callback_reported;
static bool ddvm_probe_callback_seen;
static const char ddvm_probe_response[] = "DDVM-UDP-PONG";

static void ddvm_write_unsigned(uint32_t value) {
    static const uint32_t places[10] = {
        1000000000u, 100000000u, 10000000u, 1000000u, 100000u,
        10000u, 1000u, 100u, 10u, 1u
    };
    bool started = false;
    for (unsigned i = 0u; i < 10u; ++i) {
        uint32_t digit = 0u;
        while (value >= places[i]) {
            value -= places[i];
            ++digit;
        }
        if (digit != 0u || started || i == 9u) {
            const char ch = (char)('0' + digit);
            (void)ddvm_write(1u, &ch, 1u);
            started = true;
        }
    }
}

static void ddvm_write_ipv4(const ip4_addr_t *address) {
    ddvm_write_unsigned(ip4_addr1(address)); (void)ddvm_write(1u, ".", 1u);
    ddvm_write_unsigned(ip4_addr2(address)); (void)ddvm_write(1u, ".", 1u);
    ddvm_write_unsigned(ip4_addr3(address)); (void)ddvm_write(1u, ".", 1u);
    ddvm_write_unsigned(ip4_addr4(address));
}
static void ddvm_probe_receive(void *argument, struct udp_pcb *pcb, struct pbuf *packet, const ip_addr_t *address, u16_t port) {
    char response[sizeof(ddvm_probe_response)-1u]; (void)argument; (void)pcb; (void)address;
    if(packet && port==4243u && packet->tot_len==sizeof(response) && pbuf_copy_partial(packet,response,sizeof(response),0u)==sizeof(response)) {
        bool matches=true; for(unsigned i=0u;i<sizeof(response);++i) if(response[i]!=ddvm_probe_response[i]) matches=false;
        if(matches) { ddvm_probe_complete=true; ddvm_probe_callback_seen=true; }
    }
    if(packet) pbuf_free(packet);
}
bool ddvm_lwip_start_udp_probe(void) {
    if(!ddvm_stack_ready || ddvm_probe_pcb) return false;
    ddvm_probe_complete=false; ddvm_probe_reported=false; ddvm_probe_pcb=udp_new();
    if(!ddvm_probe_pcb) return false;
    if(udp_bind(ddvm_probe_pcb,IP_ADDR_ANY,4242u)!=ERR_OK) { udp_remove(ddvm_probe_pcb); ddvm_probe_pcb=NULL; return false; }
    udp_bind_netif(ddvm_probe_pcb, &ddvm_netifs[0]);
    udp_recv(ddvm_probe_pcb,ddvm_probe_receive,NULL);
    static const char request[]="DDVM-UDP-PING";
    struct pbuf *packet=pbuf_alloc(PBUF_TRANSPORT,(u16_t)(sizeof(request)-1u),PBUF_RAM);
    if(!packet || pbuf_take(packet,request,(u16_t)(sizeof(request)-1u))!=ERR_OK) { if(packet)pbuf_free(packet); udp_remove(ddvm_probe_pcb); ddvm_probe_pcb=NULL; return false; }
    ip4_addr_t gateway; IP4_ADDR(&gateway,10,77,0,1);
    const err_t result=udp_sendto(ddvm_probe_pcb,packet,(const ip_addr_t *)&gateway,4243u); pbuf_free(packet);
    struct netif *selected = netif_default;
    static const char route_label[] = "UDP route: selected=";
    (void)ddvm_write(1u, route_label, sizeof(route_label)-1u);
    if (selected != NULL) {
        (void)ddvm_write(1u, selected->name, 2u);
        static const char link_label[] = " link=";
        (void)ddvm_write(1u, link_label, sizeof(link_label)-1u);
        static const char up[] = "up";
        static const char down[] = "down";
        const bool link_up = netif_is_link_up(selected) != 0;
        (void)ddvm_write(1u, link_up ? up : down, link_up ? sizeof(up)-1u : sizeof(down)-1u);
        static const char address_label[] = " address=";
        (void)ddvm_write(1u, address_label, sizeof(address_label)-1u);
        ddvm_write_ipv4(netif_ip4_addr(selected));
        static const char mask_label[] = " netmask=";
        (void)ddvm_write(1u, mask_label, sizeof(mask_label)-1u);
        ddvm_write_ipv4(netif_ip4_netmask(selected));
        static const char gateway_label[] = " gateway=";
        (void)ddvm_write(1u, gateway_label, sizeof(gateway_label)-1u);
        ddvm_write_ipv4(netif_ip4_gw(selected));
        static const char flags_label[] = " flags=";
        (void)ddvm_write(1u, flags_label, sizeof(flags_label)-1u);
        ddvm_write_unsigned(selected->flags);
    } else {
        static const char missing[] = "none";
        (void)ddvm_write(1u, missing, sizeof(missing)-1u);
    }
    static const char result_label[] = " udp_sendto=";
    (void)ddvm_write(1u, result_label, sizeof(result_label)-1u);
    if (result < 0) {
        static const char minus[] = "-";
        (void)ddvm_write(1u, minus, 1u);
        ddvm_write_unsigned((uint32_t)(-(int32_t)result));
    } else {
        ddvm_write_unsigned((uint32_t)result);
    }
    static const char newline[] = "\n";
    (void)ddvm_write(1u, newline, sizeof(newline)-1u);
    if(result!=ERR_OK) { udp_remove(ddvm_probe_pcb); ddvm_probe_pcb=NULL; return false; }
    return true;
}


uint32_t sys_now(void) {
    return ddvm_clock_ms();
}

uint32_t ddvm_lwip_rand(void) {
    uint32_t value = ddvm_random_state;
    value ^= value << 13;
    value ^= value >> 17;
    value ^= value << 5;
    value += ddvm_clock_ms() + UINT32_C(0x9e3779b9);
    ddvm_random_state = value ? value : UINT32_C(0xa341316c);
    return ddvm_random_state;
}

static unsigned ddvm_linkoutput_calls;

static void ddvm_write_frame_ipv4(const uint8_t *address) {
    ddvm_write_unsigned(address[0]); (void)ddvm_write(1u, ".", 1u);
    ddvm_write_unsigned(address[1]); (void)ddvm_write(1u, ".", 1u);
    ddvm_write_unsigned(address[2]); (void)ddvm_write(1u, ".", 1u);
    ddvm_write_unsigned(address[3]);
}

static err_t ddvm_linkoutput(struct netif *netif, struct pbuf *packet) {
    ++ddvm_linkoutput_calls;
    ddvm_guest_net *device = netif ? (ddvm_guest_net *)netif->state : NULL;
    static const char prefix[] = "lwIP linkoutput call=";
    (void)ddvm_write(1u, prefix, sizeof(prefix)-1u);
    ddvm_write_unsigned(ddvm_linkoutput_calls);
    static const char iface_label[] = " iface=d";
    (void)ddvm_write(1u, iface_label, sizeof(iface_label)-1u);
    if (device) ddvm_write_unsigned(device->interface_id);
    else (void)ddvm_write(1u, "?", 1u);
    static const char length_label[] = " length=";
    (void)ddvm_write(1u, length_label, sizeof(length_label)-1u);
    ddvm_write_unsigned(packet ? packet->tot_len : 0u);

    if (!device || !packet || packet->tot_len < DDVM_GUEST_NET_ETH_HEADER ||
        packet->tot_len > sizeof(ddvm_frame)) {
        static const char invalid[] = " result=ERR_BUF\n";
        (void)ddvm_write(1u, invalid, sizeof(invalid)-1u);
        return ERR_BUF;
    }

    const u16_t copied = pbuf_copy_partial(packet, ddvm_frame,
                                           packet->tot_len, 0u);
    if (copied != packet->tot_len) {
        static const char copy_error[] = " result=ERR_BUF copy=short\n";
        (void)ddvm_write(1u, copy_error, sizeof(copy_error)-1u);
        return ERR_BUF;
    }

    static const char type_label[] = " ethertype=";
    (void)ddvm_write(1u, type_label, sizeof(type_label)-1u);
    const uint16_t ethertype = (uint16_t)(((uint16_t)ddvm_frame[12] << 8) |
                                          ddvm_frame[13]);
    ddvm_write_unsigned(ethertype);
    if (ethertype == 0x0806u && copied >= 42u) {
        static const char arp_label[] = " arp_op=";
        (void)ddvm_write(1u, arp_label, sizeof(arp_label)-1u);
        ddvm_write_unsigned((uint32_t)(((uint16_t)ddvm_frame[20] << 8) |
                                       ddvm_frame[21]));
        static const char sender_label[] = " sender=";
        (void)ddvm_write(1u, sender_label, sizeof(sender_label)-1u);
        ddvm_write_frame_ipv4(ddvm_frame + 28u);
        static const char target_label[] = " target=";
        (void)ddvm_write(1u, target_label, sizeof(target_label)-1u);
        ddvm_write_frame_ipv4(ddvm_frame + 38u);
    }

    const bool sent = ddvm_guest_net_send(device, ddvm_frame, copied);
    static const char result_label[] = " result=";
    (void)ddvm_write(1u, result_label, sizeof(result_label)-1u);
    static const char ok[] = "OK\n";
    static const char error[] = "ERR_IF\n";
    const char *status = sent ? ok : error;
    (void)ddvm_write(1u, status, sent ? sizeof(ok)-1u : sizeof(error)-1u);
    return sent ? ERR_OK : ERR_IF;
}

static err_t ddvm_netif_initialize(struct netif *netif) {
    ddvm_guest_net *device = (ddvm_guest_net *)netif->state;
    if (!device || !device->initialized) return ERR_IF;
    netif->name[0] = 'd';
    netif->name[1] = (char)('0' + device->interface_id);
    netif->hwaddr_len = 6u;
    for (unsigned i = 0u; i < 6u; ++i) netif->hwaddr[i] = device->mac[i];
    netif->mtu = 1500u;
    netif->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP;
    netif->output = etharp_output;
    netif->linkoutput = ddvm_linkoutput;
    return ERR_OK;
}

bool ddvm_lwip_init(void) {
    if (ddvm_stack_ready) return true;
    lwip_init();
    ddvm_random_state ^= ddvm_clock_ms() + UINT32_C(0x7f4a7c15);

    unsigned added = 0u;
    for (unsigned i = 0u; i < DDVM_LWIP_INTERFACE_COUNT; ++i) {
        if (!ddvm_guest_net_init(&ddvm_devices[i],
                                 (uintptr_t)DDVM_LWIP_MMIO_BASE, i) ||
            !ddvm_guest_net_set_enabled(&ddvm_devices[i], true)) {
            goto fail;
        }

        ip4_addr_t address, netmask, gateway;
        IP4_ADDR(&address, 10, 77, 0, 2u + i);
        IP4_ADDR(&netmask, 255, 255, 255, 0);
        IP4_ADDR(&gateway, 10, 77, 0, 1);
        if (netif_add(&ddvm_netifs[i], &address, &netmask, &gateway,
                      &ddvm_devices[i], ddvm_netif_initialize,
                      ethernet_input) == NULL) {
            goto fail;
        }
        ++added;
        netif_set_up(&ddvm_netifs[i]);
        if (ddvm_guest_net_link_up(&ddvm_devices[i])) {
            netif_set_link_up(&ddvm_netifs[i]);
        }
    }

    netif_set_default(&ddvm_netifs[0]);
    ddvm_initialized_count = DDVM_LWIP_INTERFACE_COUNT;
    ddvm_stack_ready = true;
    return true;

fail:
    for (unsigned i = 0u; i < DDVM_LWIP_INTERFACE_COUNT; ++i) {
        if (i < added) netif_remove(&ddvm_netifs[i]);
        if (ddvm_devices[i].initialized)
            (void)ddvm_guest_net_set_enabled(&ddvm_devices[i], false);
    }
    return false;
}

void ddvm_lwip_poll(void) {
    if (!ddvm_stack_ready) return;

    for (unsigned i = 0u; i < ddvm_initialized_count; ++i) {
        const bool link_up = ddvm_guest_net_link_up(&ddvm_devices[i]);
        if (link_up && !netif_is_link_up(&ddvm_netifs[i])) {
            netif_set_link_up(&ddvm_netifs[i]);
        } else if (!link_up && netif_is_link_up(&ddvm_netifs[i])) {
            netif_set_link_down(&ddvm_netifs[i]);
        }
        if (!link_up) continue;

        for (;;) {
            size_t length = 0u;
            if (!ddvm_guest_net_receive(&ddvm_devices[i], ddvm_frame,
                                        sizeof(ddvm_frame), &length)) {
                break;
            }
            struct pbuf *packet = pbuf_alloc(PBUF_RAW, (u16_t)length,
                                             PBUF_POOL);
            if (packet == NULL) continue;
            if (pbuf_take(packet, ddvm_frame, (u16_t)length) != ERR_OK ||
                ddvm_netifs[i].input(packet, &ddvm_netifs[i]) != ERR_OK) {
                pbuf_free(packet);
            }
        }
    }
    sys_check_timeouts();
    if(ddvm_probe_callback_seen && !ddvm_probe_callback_reported) {
        static const char callback[] = "UDP receive callback: PASS (port 4243, 13 bytes)\n";
        ddvm_probe_callback_reported=true;
        (void)ddvm_write(1u,callback,sizeof(callback)-1u);
    }
    if(ddvm_probe_complete && !ddvm_probe_reported) {
        static const char result[] = "UDP round-trip: PASS\n";
        ddvm_probe_reported=true;
        (void)ddvm_write(1u,result,sizeof(result)-1u);
    }
}

unsigned ddvm_lwip_interface_count(void) {
    return ddvm_initialized_count;
}
