#ifndef DDVM_DEVICES_H
#define DDVM_DEVICES_H
#include "arm32.h"
#include <stdbool.h>
#include <stdint.h>
#define DDVM_TIMER_REG_COUNT 0x00u
#define DDVM_TIMER_REG_COMPARE 0x04u
#define DDVM_TIMER_REG_CONTROL 0x08u
#define DDVM_TIMER_REG_STATUS 0x0cu
#define DDVM_TIMER_ENABLE UINT32_C(1)
#define DDVM_TIMER_IRQ_ENABLE UINT32_C(2)
#define DDVM_TIMER_STATUS_IRQ UINT32_C(1)
#define DDVM_IRQC_REG_ENABLE 0x00u
#define DDVM_IRQC_REG_PENDING 0x04u
#define DDVM_IRQC_REG_ACK 0x08u
typedef struct { uint32_t enabled, pending; } ddvm_irq_controller;
typedef struct { uint32_t count, compare, control, status; ddvm_irq_controller *irqc; unsigned irq_number; } ddvm_virtual_timer;
void ddvm_irqc_init(ddvm_irq_controller *irqc);
bool ddvm_irqc_set_enabled(ddvm_irq_controller *irqc,unsigned irq,bool enabled);
bool ddvm_irqc_raise(ddvm_irq_controller *irqc,unsigned irq);
bool ddvm_irqc_acknowledge(ddvm_irq_controller *irqc,unsigned irq);
bool ddvm_irqc_irq_asserted(const ddvm_irq_controller *irqc);
void ddvm_timer_init(ddvm_virtual_timer *timer,ddvm_irq_controller *irqc,unsigned irq_number);
void ddvm_timer_tick(ddvm_virtual_timer *timer,uint32_t ticks);
bool ddvm_devices_map(ddvm_memory_bus *bus,ddvm_virtual_timer *timer,ddvm_irq_controller *irqc,uint32_t timer_base,uint32_t irqc_base);
#endif
