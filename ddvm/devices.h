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
#define DDVM_UART_REG_DATA 0x00u
#define DDVM_UART_REG_STATUS 0x04u
#define DDVM_UART_REG_CONTROL 0x08u
#define DDVM_UART_REG_IRQ_STATUS 0x0cu
#define DDVM_UART_STATUS_RX_READY UINT32_C(1)
#define DDVM_UART_STATUS_TX_READY UINT32_C(2)
#define DDVM_UART_CONTROL_RX_IRQ UINT32_C(1)
#define DDVM_UART_IRQ_RX UINT32_C(1)
typedef bool (*ddvm_uart_tx_fn)(void *, uint8_t);
typedef struct { bool rx_ready; uint8_t rx_data; uint32_t control,irq_status; ddvm_irq_controller *irqc; unsigned irq_number; void *tx_context; ddvm_uart_tx_fn tx; } ddvm_uart;
void ddvm_uart_init(ddvm_uart *,ddvm_irq_controller *,unsigned,void *,ddvm_uart_tx_fn);
bool ddvm_uart_receive(ddvm_uart *,uint8_t);
bool ddvm_uart_map(ddvm_memory_bus *,ddvm_uart *,uint32_t);
bool ddvm_uart_map_pl011(ddvm_memory_bus *,ddvm_uart *,uint32_t);


/* Single-CPU ARM GICv2 foundation: 64 interrupt IDs, Group 0 only. */
#define DDVM_GICV2_IRQ_COUNT 64u
#define DDVM_GICV2_SPURIOUS_ID 1023u
#define DDVM_GICV2_DISTRIBUTOR_SIZE 0x10000u
#define DDVM_GICV2_CPU_INTERFACE_SIZE 0x10000u
typedef struct {
    void *owner;
    bool cpu_interface;
} ddvm_gicv2_window;
typedef struct {
    bool distributor_enabled;
    bool cpu_interface_enabled;
    uint8_t priority[DDVM_GICV2_IRQ_COUNT];
    uint8_t target[DDVM_GICV2_IRQ_COUNT];
    uint32_t config[4];
    uint64_t enabled;
    uint64_t pending;
    uint64_t active;
    uint8_t priority_mask;
    ddvm_gicv2_window distributor_window;
    ddvm_gicv2_window cpu_window;
} ddvm_gicv2;
void ddvm_gicv2_init(ddvm_gicv2 *gic);
bool ddvm_gicv2_raise(ddvm_gicv2 *gic, unsigned irq);
bool ddvm_gicv2_set_enabled(ddvm_gicv2 *gic, unsigned irq, bool enabled);
bool ddvm_gicv2_irq_asserted(const ddvm_gicv2 *gic);
bool ddvm_gicv2_map(ddvm_memory_bus *bus, ddvm_gicv2 *gic,
                    uint32_t distributor_base, uint32_t cpu_interface_base);

#endif
