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


/* ---- ARM GICv2 single-CPU foundation ---------------------------------- */
#define GICD_CTLR       0x000u
#define GICD_TYPER      0x004u
#define GICD_ISENABLER  0x100u
#define GICD_ICENABLER  0x180u
#define GICD_ISPENDR    0x200u
#define GICD_ICPENDR    0x280u
#define GICD_ISACTIVER  0x300u
#define GICD_ICACTIVER  0x380u
#define GICD_IPRIORITYR 0x400u
#define GICD_ITARGETSR  0x800u
#define GICD_ICFGR      0xc00u
#define GICC_CTLR       0x000u
#define GICC_PMR        0x004u
#define GICC_IAR        0x00cu
#define GICC_EOIR       0x010u
#define GICC_RPR        0x014u
#define GICC_HPPIR      0x018u

static uint64_t gic_mask_word(unsigned word) {
    return UINT64_C(0xffffffff) << (word * 32u);
}

static int gic_candidate(const ddvm_gicv2 *gic) {
    if (!gic || !gic->distributor_enabled || !gic->cpu_interface_enabled)
        return -1;
    uint8_t active_priority = UINT8_MAX;
    for (unsigned i = 0; i < DDVM_GICV2_IRQ_COUNT; ++i) {
        if ((gic->active & (UINT64_C(1) << i)) != 0u &&
            gic->priority[i] < active_priority)
            active_priority = gic->priority[i];
    }
    int best = -1;
    uint8_t best_priority = UINT8_MAX;
    for (unsigned i = 0; i < DDVM_GICV2_IRQ_COUNT; ++i) {
        const uint64_t bit = UINT64_C(1) << i;
        const uint8_t priority = gic->priority[i];
        if ((gic->pending & gic->enabled & bit) == 0u ||
            (i >= 32u && (gic->target[i] & 1u) == 0u) ||
            priority >= gic->priority_mask ||
            priority >= active_priority)
            continue;
        if (best < 0 || priority < best_priority) {
            best = (int)i;
            best_priority = priority;
        }
    }
    return best;
}

void ddvm_gicv2_init(ddvm_gicv2 *gic) {
    if (!gic) return;
    memset(gic, 0, sizeof(*gic));
    memset(gic->priority, 0x80, sizeof(gic->priority));
    memset(gic->target, 0x01, sizeof(gic->target));
    gic->priority_mask = 0xffu;
    gic->distributor_window.owner = gic;
    gic->distributor_window.cpu_interface = false;
    gic->cpu_window.owner = gic;
    gic->cpu_window.cpu_interface = true;
}

bool ddvm_gicv2_raise(ddvm_gicv2 *gic, unsigned irq) {
    if (!gic || irq >= DDVM_GICV2_IRQ_COUNT) return false;
    gic->pending |= UINT64_C(1) << irq;
    return true;
}

bool ddvm_gicv2_set_enabled(ddvm_gicv2 *gic, unsigned irq, bool enabled) {
    if (!gic || irq >= DDVM_GICV2_IRQ_COUNT) return false;
    const uint64_t bit = UINT64_C(1) << irq;
    if (enabled) gic->enabled |= bit;
    else gic->enabled &= ~bit;
    return true;
}

bool ddvm_gicv2_irq_asserted(const ddvm_gicv2 *gic) {
    return gic_candidate(gic) >= 0;
}

static bool gic_byte_array_read(const uint8_t *bytes, uint32_t offset,
                                unsigned width, uint32_t *value) {
    if (!bytes || !value || (width != 1u && width != 2u && width != 4u) ||
        offset > DDVM_GICV2_IRQ_COUNT ||
        width > DDVM_GICV2_IRQ_COUNT - offset)
        return false;
    uint32_t result = 0u;
    for (unsigned i = 0; i < width; ++i)
        result |= (uint32_t)bytes[offset + i] << (i * 8u);
    *value = result;
    return true;
}

static bool gic_byte_array_write(uint8_t *bytes, uint32_t offset,
                                 unsigned width, uint32_t value) {
    if (!bytes || (width != 1u && width != 2u && width != 4u) ||
        offset > DDVM_GICV2_IRQ_COUNT ||
        width > DDVM_GICV2_IRQ_COUNT - offset)
        return false;
    for (unsigned i = 0; i < width; ++i)
        bytes[offset + i] = (uint8_t)(value >> (i * 8u));
    return true;
}

static bool gic_distributor_read(ddvm_gicv2 *gic, uint32_t off,
                                 unsigned width, uint32_t *value) {
    if (!gic || !value) return false;
    if (off >= GICD_IPRIORITYR &&
        off < GICD_IPRIORITYR + DDVM_GICV2_IRQ_COUNT)
        return gic_byte_array_read(gic->priority, off - GICD_IPRIORITYR,
                                   width, value);
    if (off >= GICD_ITARGETSR &&
        off < GICD_ITARGETSR + DDVM_GICV2_IRQ_COUNT)
        return gic_byte_array_read(gic->target, off - GICD_ITARGETSR,
                                   width, value);
    if (width != 4u || (off & 3u) != 0u) return false;
    if (off == GICD_CTLR) {
        *value = gic->distributor_enabled ? 1u : 0u;
        return true;
    }
    if (off == GICD_TYPER) {
        *value = 1u; /* Two 32-bit banks: 64 implemented interrupt IDs. */
        return true;
    }
    if (off >= GICD_ISENABLER && off < GICD_ISENABLER + 8u) {
        const unsigned word = (off - GICD_ISENABLER) / 4u;
        *value = (uint32_t)((gic->enabled & gic_mask_word(word)) >>
                            (word * 32u));
        return true;
    }
    if (off >= GICD_ICENABLER && off < GICD_ICENABLER + 8u) {
        const unsigned word = (off - GICD_ICENABLER) / 4u;
        *value = (uint32_t)((gic->enabled & gic_mask_word(word)) >>
                            (word * 32u));
        return true;
    }
    if (off >= GICD_ISPENDR && off < GICD_ISPENDR + 8u) {
        const unsigned word = (off - GICD_ISPENDR) / 4u;
        *value = (uint32_t)((gic->pending & gic_mask_word(word)) >>
                            (word * 32u));
        return true;
    }
    if (off >= GICD_ICPENDR && off < GICD_ICPENDR + 8u) {
        const unsigned word = (off - GICD_ICPENDR) / 4u;
        *value = (uint32_t)((gic->pending & gic_mask_word(word)) >>
                            (word * 32u));
        return true;
    }
    if (off >= GICD_ISACTIVER && off < GICD_ISACTIVER + 8u) {
        const unsigned word = (off - GICD_ISACTIVER) / 4u;
        *value = (uint32_t)((gic->active & gic_mask_word(word)) >>
                            (word * 32u));
        return true;
    }
    if (off >= GICD_ICACTIVER && off < GICD_ICACTIVER + 8u) {
        const unsigned word = (off - GICD_ICACTIVER) / 4u;
        *value = (uint32_t)((gic->active & gic_mask_word(word)) >>
                            (word * 32u));
        return true;
    }
    if (off >= GICD_ICFGR && off < GICD_ICFGR + 16u) {
        const unsigned word = (off - GICD_ICFGR) / 4u;
        *value = word == 0u ? UINT32_C(0x55555555) : gic->config[word];
        return true;
    }
    return false;
}

static bool gic_distributor_write(ddvm_gicv2 *gic, uint32_t off,
                                  unsigned width, uint32_t value) {
    if (!gic) return false;
    if (off >= GICD_IPRIORITYR &&
        off < GICD_IPRIORITYR + DDVM_GICV2_IRQ_COUNT)
        return gic_byte_array_write(gic->priority, off - GICD_IPRIORITYR,
                                    width, value);
    if (off >= GICD_ITARGETSR &&
        off < GICD_ITARGETSR + DDVM_GICV2_IRQ_COUNT) {
        uint8_t targets[4];
        if (width != 1u && width != 2u && width != 4u) return false;
        if (off - GICD_ITARGETSR + width > DDVM_GICV2_IRQ_COUNT) return false;
        for (unsigned i = 0; i < width; ++i)
            targets[i] = (uint8_t)((value >> (i * 8u)) & 1u);
        for (unsigned i = 0; i < width; ++i) {
            const unsigned irq = off - GICD_ITARGETSR + i;
            if (irq >= 32u) gic->target[irq] = targets[i];
        }
        return true;
    }
    if (width != 4u || (off & 3u) != 0u) return false;
    if (off == GICD_CTLR) {
        gic->distributor_enabled = (value & 1u) != 0u;
        return true;
    }
    if (off >= GICD_ISENABLER && off < GICD_ISENABLER + 8u) {
        const unsigned shift = ((off - GICD_ISENABLER) / 4u) * 32u;
        gic->enabled |= (uint64_t)value << shift;
        return true;
    }
    if (off >= GICD_ICENABLER && off < GICD_ICENABLER + 8u) {
        const unsigned shift = ((off - GICD_ICENABLER) / 4u) * 32u;
        gic->enabled &= ~((uint64_t)value << shift);
        return true;
    }
    if (off >= GICD_ISPENDR && off < GICD_ISPENDR + 8u) {
        const unsigned shift = ((off - GICD_ISPENDR) / 4u) * 32u;
        gic->pending |= (uint64_t)value << shift;
        return true;
    }
    if (off >= GICD_ICPENDR && off < GICD_ICPENDR + 8u) {
        const unsigned shift = ((off - GICD_ICPENDR) / 4u) * 32u;
        gic->pending &= ~((uint64_t)value << shift);
        return true;
    }
    if (off >= GICD_ISACTIVER && off < GICD_ISACTIVER + 8u) {
        const unsigned shift = ((off - GICD_ISACTIVER) / 4u) * 32u;
        gic->active |= (uint64_t)value << shift;
        return true;
    }
    if (off >= GICD_ICACTIVER && off < GICD_ICACTIVER + 8u) {
        const unsigned shift = ((off - GICD_ICACTIVER) / 4u) * 32u;
        gic->active &= ~((uint64_t)value << shift);
        return true;
    }
    if (off >= GICD_ICFGR && off < GICD_ICFGR + 16u) {
        const unsigned word = (off - GICD_ICFGR) / 4u;
        const uint32_t writable = word == 0u ? 0u : UINT32_C(0xaaaaaaaa);
        gic->config[word] = (gic->config[word] & ~writable) |
                            (value & writable);
        return true;
    }
    return false;
}

static bool gic_cpu_read(ddvm_gicv2 *gic, uint32_t off,
                         unsigned width, uint32_t *value) {
    if (!gic || !value || width != 4u || (off & 3u) != 0u) return false;
    switch (off) {
    case GICC_CTLR:
        *value = gic->cpu_interface_enabled ? 1u : 0u;
        return true;
    case GICC_PMR:
        *value = gic->priority_mask;
        return true;
    case GICC_IAR: {
        const int irq = gic_candidate(gic);
        if (irq < 0) {
            *value = DDVM_GICV2_SPURIOUS_ID;
        } else {
            const uint64_t bit = UINT64_C(1) << (unsigned)irq;
            gic->pending &= ~bit;
            gic->active |= bit;
            *value = (uint32_t)irq;
        }
        return true;
    }
    case GICC_EOIR:
        *value = 0u;
        return true;
    case GICC_RPR: {
        uint8_t priority = UINT8_MAX;
        for (unsigned i = 0; i < DDVM_GICV2_IRQ_COUNT; ++i)
            if ((gic->active & (UINT64_C(1) << i)) != 0u &&
                gic->priority[i] < priority)
                priority = gic->priority[i];
        *value = priority;
        return true;
    }
    case GICC_HPPIR: {
        const int irq = gic_candidate(gic);
        *value = irq < 0 ? DDVM_GICV2_SPURIOUS_ID : (uint32_t)irq;
        return true;
    }
    default:
        return false;
    }
}

static bool gic_cpu_write(ddvm_gicv2 *gic, uint32_t off,
                          unsigned width, uint32_t value) {
    if (!gic || width != 4u || (off & 3u) != 0u) return false;
    switch (off) {
    case GICC_CTLR:
        gic->cpu_interface_enabled = (value & 1u) != 0u;
        return true;
    case GICC_PMR:
        gic->priority_mask = (uint8_t)value;
        return true;
    case GICC_EOIR: {
        const unsigned irq = value & 0x3ffu;
        if (irq < DDVM_GICV2_IRQ_COUNT)
            gic->active &= ~(UINT64_C(1) << irq);
        return true;
    }
    default:
        return false;
    }
}

static bool gic_mmio_read(void *context, uint32_t offset, unsigned width,
                          uint32_t *value) {
    ddvm_gicv2_window *window = context;
    if (!window || !window->owner) return false;
    ddvm_gicv2 *gic = window->owner;
    return window->cpu_interface
        ? gic_cpu_read(gic, offset, width, value)
        : gic_distributor_read(gic, offset, width, value);
}

static bool gic_mmio_write(void *context, uint32_t offset, unsigned width,
                           uint32_t value) {
    ddvm_gicv2_window *window = context;
    if (!window || !window->owner) return false;
    ddvm_gicv2 *gic = window->owner;
    return window->cpu_interface
        ? gic_cpu_write(gic, offset, width, value)
        : gic_distributor_write(gic, offset, width, value);
}

bool ddvm_gicv2_map(ddvm_memory_bus *bus, ddvm_gicv2 *gic,
                    uint32_t distributor_base, uint32_t cpu_interface_base) {
    if (!bus || !gic || distributor_base == cpu_interface_base)
        return false;
    gic->distributor_window.owner = gic;
    gic->distributor_window.cpu_interface = false;
    gic->cpu_window.owner = gic;
    gic->cpu_window.cpu_interface = true;
    if (!ddvm_bus_map_mmio(bus, distributor_base,
            DDVM_GICV2_DISTRIBUTOR_SIZE, DDVM_MEM_READ | DDVM_MEM_WRITE,
            &gic->distributor_window, gic_mmio_read, gic_mmio_write))
        return false;
    return ddvm_bus_map_mmio(bus, cpu_interface_base,
            DDVM_GICV2_CPU_INTERFACE_SIZE, DDVM_MEM_READ | DDVM_MEM_WRITE,
            &gic->cpu_window, gic_mmio_read, gic_mmio_write);
}
