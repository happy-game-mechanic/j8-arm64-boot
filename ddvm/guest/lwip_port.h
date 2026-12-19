#ifndef DDVM_LWIP_PORT_H
#define DDVM_LWIP_PORT_H

#include <stdbool.h>
#include <stdint.h>

bool ddvm_lwip_init(void);
void ddvm_lwip_poll(void);
unsigned ddvm_lwip_interface_count(void);
bool ddvm_lwip_start_udp_probe(void);
uint32_t sys_now(void);

#endif
