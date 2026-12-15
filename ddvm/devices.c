#include "devices.h"
#include <string.h>
static bool valid_irq(unsigned irq){return irq<32u;}
void ddvm_irqc_init(ddvm_irq_controller *ic){if(ic)memset(ic,0,sizeof(*ic));}
bool ddvm_irqc_set_enabled(ddvm_irq_controller *ic,unsigned irq,bool enabled){
 if(!ic||!valid_irq(irq))return false;
 uint32_t bit=UINT32_C(1)<<irq;
 if(enabled)ic->enabled|=bit;else ic->enabled&=~bit;
 return true;
}
bool ddvm_irqc_raise(ddvm_irq_controller *ic,unsigned irq){
 if(!ic||!valid_irq(irq))return false;
 ic->pending|=UINT32_C(1)<<irq;return true;
}
bool ddvm_irqc_acknowledge(ddvm_irq_controller *ic,unsigned irq){
 if(!ic||!valid_irq(irq))return false;
 ic->pending&=~(UINT32_C(1)<<irq);return true;
}
bool ddvm_irqc_irq_asserted(const ddvm_irq_controller *ic){return ic&&(ic->pending&ic->enabled)!=0u;}
void ddvm_timer_init(ddvm_virtual_timer *t,ddvm_irq_controller *ic,unsigned irq){
 if(!t)return;
 memset(t,0,sizeof(*t));t->irqc=ic;t->irq_number=irq;
}
void ddvm_timer_tick(ddvm_virtual_timer *t,uint32_t ticks){
 if(!t||!(t->control&DDVM_TIMER_ENABLE)||ticks==0u)return;
 uint32_t old=t->count;t->count+=ticks;
 uint32_t distance=t->compare-old;
 bool crossed=distance<=ticks;
 if(crossed){t->status|=DDVM_TIMER_STATUS_IRQ;t->control&=~DDVM_TIMER_ENABLE;
  if((t->control&DDVM_TIMER_IRQ_ENABLE)&&t->irqc)(void)ddvm_irqc_raise(t->irqc,t->irq_number);}
}
static bool timer_read(void *ctx,uint32_t off,unsigned w,uint32_t *v){
 ddvm_virtual_timer*t=ctx;if(!t||w!=4u||!v||(off&3u))return false;
 switch(off){case 0:*v=t->count;return true;case 4:*v=t->compare;return true;
 case 8:*v=t->control;return true;case 12:*v=t->status;return true;default:return false;}
}
static bool timer_write(void *ctx,uint32_t off,unsigned w,uint32_t v){
 ddvm_virtual_timer*t=ctx;if(!t||w!=4u||(off&3u))return false;
 switch(off){case 0:t->count=v;return true;case 4:t->compare=v;return true;
 case 8:t->control=v&(DDVM_TIMER_ENABLE|DDVM_TIMER_IRQ_ENABLE);return true;
 case 12:t->status&=~(v&DDVM_TIMER_STATUS_IRQ);
  if(!(t->status&DDVM_TIMER_STATUS_IRQ)&&t->irqc)(void)ddvm_irqc_acknowledge(t->irqc,t->irq_number);
  return true;default:return false;}
}
static bool irqc_read(void *ctx,uint32_t off,unsigned w,uint32_t *v){
 ddvm_irq_controller*ic=ctx;if(!ic||w!=4u||!v||(off&3u))return false;
 switch(off){case 0:*v=ic->enabled;return true;case 4:*v=ic->pending;return true;
 case 8:*v=0;return true;default:return false;}
}
static bool irqc_write(void *ctx,uint32_t off,unsigned w,uint32_t v){
 ddvm_irq_controller*ic=ctx;if(!ic||w!=4u||(off&3u))return false;
 switch(off){case 0:ic->enabled=v;return true;case 4:ic->pending|=v;return true;
 case 8:ic->pending&=~v;return true;default:return false;}
}
bool ddvm_devices_map(ddvm_memory_bus*bus,ddvm_virtual_timer*t,ddvm_irq_controller*ic,uint32_t tb,uint32_t ib){
 if(!bus||!t||!ic||tb==ib)return false;
 if(!ddvm_bus_map_mmio(bus,tb,16u,DDVM_MEM_READ|DDVM_MEM_WRITE,t,timer_read,timer_write))return false;
 return ddvm_bus_map_mmio(bus,ib,12u,DDVM_MEM_READ|DDVM_MEM_WRITE,ic,irqc_read,irqc_write);
}

static void uart_update_irq(ddvm_uart *u) {
 if(!u||!u->irqc)return;
 if((u->control&DDVM_UART_CONTROL_RX_IRQ)&&(u->irq_status&DDVM_UART_IRQ_RX))
  (void)ddvm_irqc_raise(u->irqc,u->irq_number);
 else (void)ddvm_irqc_acknowledge(u->irqc,u->irq_number);
}
void ddvm_uart_init(ddvm_uart *u,ddvm_irq_controller *ic,unsigned irq,void *ctx,ddvm_uart_tx_fn tx) {
 if(!u)return;
 memset(u,0,sizeof(*u));u->irqc=ic;u->irq_number=irq;u->tx_context=ctx;u->tx=tx;
}
bool ddvm_uart_receive(ddvm_uart *u,uint8_t value) {
 if(!u||u->rx_ready)return false;
 u->rx_data=value;u->rx_ready=true;u->irq_status|=DDVM_UART_IRQ_RX;uart_update_irq(u);return true;
}
static bool uart_read(void *ctx,uint32_t off,unsigned width,uint32_t *value) {
 ddvm_uart *u=ctx;if(!u||width!=1u||!value)return false;
 switch(off) {
 case DDVM_UART_REG_DATA:
  *value=u->rx_ready?u->rx_data:0u;
  if(u->rx_ready){u->rx_ready=false;u->irq_status&=~DDVM_UART_IRQ_RX;uart_update_irq(u);}
  return true;
 case DDVM_UART_REG_STATUS:*value=(u->rx_ready?DDVM_UART_STATUS_RX_READY:0u)|DDVM_UART_STATUS_TX_READY;return true;
 case DDVM_UART_REG_CONTROL:*value=u->control;return true;
 case DDVM_UART_REG_IRQ_STATUS:*value=u->irq_status;return true;
 default:return false;
 }
}
static bool uart_write(void *ctx,uint32_t off,unsigned width,uint32_t value) {
 ddvm_uart *u=ctx;if(!u||width!=1u)return false;
 switch(off) {
 case DDVM_UART_REG_DATA:return u->tx&&u->tx(u->tx_context,(uint8_t)value);
 case DDVM_UART_REG_CONTROL:u->control=value&DDVM_UART_CONTROL_RX_IRQ;uart_update_irq(u);return true;
 case DDVM_UART_REG_IRQ_STATUS:u->irq_status&=~(value&DDVM_UART_IRQ_RX);uart_update_irq(u);return true;
 default:return false;
 }
}
bool ddvm_uart_map(ddvm_memory_bus *bus,ddvm_uart *u,uint32_t base) {
 if(!bus||!u)return false;
 return ddvm_bus_map_mmio(bus,base,16u,DDVM_MEM_READ|DDVM_MEM_WRITE,u,uart_read,uart_write);
}

/* PL011-compatible alias for the standalone ARM32 BIN platform. */
#define PL011_UARTDR 0x00u
#define PL011_UARTFR 0x18u
#define PL011_FR_RXFE (1u << 4)
#define PL011_FR_TXFE (1u << 7)
static bool pl011_uart_read(void *ctx,uint32_t off,unsigned width,uint32_t *value) {
 ddvm_uart *u=ctx;
 if(!u||!value||width!=4u||(off&3u))return false;
 switch(off) {
 case PL011_UARTDR:
  *value=u->rx_ready?u->rx_data:0u;
  if(u->rx_ready){u->rx_ready=false;u->irq_status&=~DDVM_UART_IRQ_RX;uart_update_irq(u);}
  return true;
 case PL011_UARTFR:
  *value=(u->rx_ready?0u:PL011_FR_RXFE)|PL011_FR_TXFE;
  return true;
 default:return false;
 }
}
static bool pl011_uart_write(void *ctx,uint32_t off,unsigned width,uint32_t value) {
 ddvm_uart *u=ctx;
 if(!u||width!=4u||(off&3u))return false;
 if(off==PL011_UARTDR)return u->tx&&u->tx(u->tx_context,(uint8_t)value);
 return false;
}
bool ddvm_uart_map_pl011(ddvm_memory_bus *bus,ddvm_uart *u,uint32_t base) {
 if(!bus||!u)return false;
 return ddvm_bus_map_mmio(bus,base,0x1000u,DDVM_MEM_READ|DDVM_MEM_WRITE,
                          u,pl011_uart_read,pl011_uart_write);
}
