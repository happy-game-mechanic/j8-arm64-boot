#include "machine.h"
#include <string.h>
static bool valid_irq(unsigned irq) { return irq < 32u; }
static bool valid_region(uint32_t base, uint32_t size) {
 return size != 0u && (uint64_t)base + size <= UINT64_C(0x100000000);
}
static bool overlaps(uint32_t a,uint32_t as,uint32_t b,uint32_t bs) {
 return (uint64_t)a < (uint64_t)b+bs && (uint64_t)b < (uint64_t)a+as;
}
static bool config_valid(const ddvm_machine_config *c,uint32_t entry) {
 if(!c||!c->ram||c->ram_size<4u||c->ram_size>UINT32_MAX||
 !valid_region(c->ram_base,(uint32_t)c->ram_size)||
 !valid_region(c->timer_base,DDVM_MACHINE_TIMER_SIZE)||
 !valid_region(c->irqc_base,DDVM_MACHINE_IRQC_SIZE)||
 !valid_region(c->uart_base,DDVM_MACHINE_UART_SIZE)||
 !valid_irq(c->timer_irq)||!valid_irq(c->uart_irq)||c->timer_irq==c->uart_irq||
 (entry&3u)!=0u||entry<c->ram_base||
 (uint64_t)entry+4u>(uint64_t)c->ram_base+c->ram_size)return false;
 const uint32_t rs=(uint32_t)c->ram_size;
 return !overlaps(c->ram_base,rs,c->timer_base,DDVM_MACHINE_TIMER_SIZE)&&
 !overlaps(c->ram_base,rs,c->irqc_base,DDVM_MACHINE_IRQC_SIZE)&&
 !overlaps(c->ram_base,rs,c->uart_base,DDVM_MACHINE_UART_SIZE)&&
 !overlaps(c->timer_base,DDVM_MACHINE_TIMER_SIZE,c->irqc_base,DDVM_MACHINE_IRQC_SIZE)&&
 !overlaps(c->timer_base,DDVM_MACHINE_TIMER_SIZE,c->uart_base,DDVM_MACHINE_UART_SIZE)&&
 !overlaps(c->irqc_base,DDVM_MACHINE_IRQC_SIZE,c->uart_base,DDVM_MACHINE_UART_SIZE);
}
bool ddvm_machine_init(ddvm_machine *m,const ddvm_machine_config *c,uint32_t entry) {
 if(!m||!config_valid(c,entry))return false;
 memset(m,0,sizeof(*m));
 if(!ddvm_bus_init(&m->cpu.bus)||
 !ddvm_bus_map_ram(&m->cpu.bus,c->ram_base,c->ram,(uint32_t)c->ram_size,
 DDVM_MACHINE_RAM_PERMISSIONS))return false;
 ddvm_irqc_init(&m->irqc); ddvm_timer_init(&m->timer,&m->irqc,c->timer_irq);
 ddvm_uart_init(&m->uart,&m->irqc,c->uart_irq,c->uart_tx_context,c->uart_tx);
 if(!ddvm_devices_map(&m->cpu.bus,&m->timer,&m->irqc,c->timer_base,c->irqc_base)||
 !ddvm_uart_map(&m->cpu.bus,&m->uart,c->uart_base))return false;
 m->reset_entry=entry;m->timer_base=c->timer_base;m->irqc_base=c->irqc_base;
 m->uart_base=c->uart_base;m->timer_irq=c->timer_irq;m->uart_irq=c->uart_irq;
 m->uart_tx_context=c->uart_tx_context;m->uart_tx=c->uart_tx;m->initialized=true;
 ddvm_arm32_reset(&m->cpu,entry);return true;
}
void ddvm_machine_reset(ddvm_machine *m) {
 if(!m||!m->initialized)return;
 ddvm_irqc_init(&m->irqc);ddvm_timer_init(&m->timer,&m->irqc,m->timer_irq);
 ddvm_uart_init(&m->uart,&m->irqc,m->uart_irq,m->uart_tx_context,m->uart_tx);
 ddvm_arm32_reset(&m->cpu,m->reset_entry);
}
static void sync_irq(ddvm_machine *m) {
 ddvm_arm32_set_irq_line(&m->cpu,ddvm_irqc_irq_asserted(&m->irqc));
}
bool ddvm_machine_step(ddvm_machine *m) {
 if(!m||!m->initialized)return false;
 sync_irq(m);return ddvm_arm32_step(&m->cpu);
}
void ddvm_machine_tick(ddvm_machine *m,uint32_t ticks) {
 if(!m||!m->initialized)return;
 ddvm_timer_tick(&m->timer,ticks);sync_irq(m);
}
bool ddvm_machine_uart_receive(ddvm_machine *m,uint8_t value) {
 if(!m||!m->initialized)return false;
 const bool accepted=ddvm_uart_receive(&m->uart,value);sync_irq(m);return accepted;
}
