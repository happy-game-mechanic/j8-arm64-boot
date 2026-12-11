#ifndef DDVM_MACHINE_H
#define DDVM_MACHINE_H
#include "arm32.h"
#include "devices.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define DDVM_MACHINE_RAM_PERMISSIONS (DDVM_MEM_READ | DDVM_MEM_WRITE | DDVM_MEM_EXEC)
#define DDVM_MACHINE_TIMER_SIZE 16u
#define DDVM_MACHINE_IRQC_SIZE 12u
#define DDVM_MACHINE_UART_SIZE 16u
typedef struct {
 void *ram; size_t ram_size; uint32_t ram_base, timer_base, irqc_base, uart_base;
 unsigned timer_irq, uart_irq; void *uart_tx_context; ddvm_uart_tx_fn uart_tx;
} ddvm_machine_config;
typedef struct {
 ddvm_arm32 cpu; ddvm_irq_controller irqc; ddvm_virtual_timer timer; ddvm_uart uart;
 uint32_t reset_entry, timer_base, irqc_base, uart_base; unsigned timer_irq, uart_irq;
 void *uart_tx_context; ddvm_uart_tx_fn uart_tx; bool initialized;
} ddvm_machine;
/* RAM storage is caller-owned and must outlive the machine. */
bool ddvm_machine_init(ddvm_machine *, const ddvm_machine_config *, uint32_t reset_entry);
void ddvm_machine_reset(ddvm_machine *);
bool ddvm_machine_step(ddvm_machine *);
void ddvm_machine_tick(ddvm_machine *, uint32_t ticks);
bool ddvm_machine_uart_receive(ddvm_machine *, uint8_t value);
#endif
