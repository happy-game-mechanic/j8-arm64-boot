#ifndef DDVM_MACHINE_H
#define DDVM_MACHINE_H

#include "arm32.h"
#include "boot_contract.h"
#include "devices.h"
#include "blockdev.h"
#include "ext2.h"
#include "partition.h"
#include "ramfs.h"
#include "network.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DDVM_MACHINE_BIN_RAM_BASE UINT32_C(0x80000000)
#define DDVM_MACHINE_BIN_RAM_SIZE (8u * 1024u * 1024u)
#define DDVM_MACHINE_EXEC_RAM_BASE UINT32_C(0x81000000)
#define DDVM_MACHINE_EXEC_RAM_SIZE (4u * 1024u * 1024u)
#define DDVM_MACHINE_EXEC_STACK_SIZE (64u * 1024u)
#define DDVM_GUEST_EXEC_MAX_IMAGE_SIZE (1024u * 1024u)
#define DDVM_MACHINE_VB1_RAM_BASE UINT32_C(0x40000000)
#define DDVM_MACHINE_VB1_RAM_SIZE (256u * 1024u * 1024u)
#define DDVM_MACHINE_VB1_BOOT_IMAGE_LOAD_ADDRESS DDVM_MACHINE_VB1_RAM_BASE
#define DDVM_MACHINE_VB1_BOOT_IMAGE_ENTRY_OFFSET UINT32_C(0)
#define DDVM_MACHINE_VB1_BOOT_IMAGE_MAX_SIZE \
    (DDVM_MACHINE_VB1_RAM_SIZE - DDVM_MACHINE_EXEC_STACK_SIZE)
#define DDVM_MACHINE_VB1_GICD_BASE UINT32_C(0x08000000)
#define DDVM_MACHINE_VB1_GICC_BASE UINT32_C(0x08010000)
#define DDVM_MACHINE_VB1_PL011_BASE UINT32_C(0x09000000)
#define DDVM_MACHINE_VB1_COMPAT_TIMER_BASE UINT32_C(0x10000000)
#define DDVM_MACHINE_VB1_COMPAT_IRQC_BASE UINT32_C(0x10000100)
#define DDVM_MACHINE_VB1_COMPAT_UART_BASE UINT32_C(0x10000200)
#define DDVM_MACHINE_VB1_COMPAT_NETWORK_BASE UINT32_C(0x10001000)
#define DDVM_MACHINE_VB1_COMPAT_NETWORK_IRQ 6u
#define DDVM_MACHINE_PL011_UART_BASE UINT32_C(0x09000000)
#define DDVM_MACHINE_PL011_UART_SIZE UINT32_C(0x00001000)
#define DDVM_MACHINE_GICD_BASE UINT32_C(0x08000000)
#define DDVM_MACHINE_GICC_BASE UINT32_C(0x08010000)
#define DDVM_MACHINE_RAM_PERMISSIONS (DDVM_MEM_READ | DDVM_MEM_WRITE | DDVM_MEM_EXEC)
#define DDVM_MACHINE_TIMER_SIZE 16u
#define DDVM_MACHINE_IRQC_SIZE 12u
#define DDVM_MACHINE_UART_SIZE 16u
#define DDVM_GUEST_SYSCALL_EXIT 0u
#define DDVM_GUEST_SYSCALL_WRITE 1u
#define DDVM_GUEST_SYSCALL_READ 2u
#define DDVM_GUEST_SYSCALL_BLOCK_READ 3u
#define DDVM_GUEST_SYSCALL_BLOCK_WRITE 4u
#define DDVM_GUEST_SYSCALL_FILE_READ 5u
#define DDVM_GUEST_SYSCALL_DIR_LIST 6u
#define DDVM_GUEST_SYSCALL_FILE_STAT 7u
#define DDVM_GUEST_SYSCALL_FILE_WRITE 8u
#define DDVM_GUEST_SYSCALL_FILE_CREATE 9u
#define DDVM_GUEST_SYSCALL_FILE_RENAME 10u
#define DDVM_GUEST_SYSCALL_FILE_DELETE 11u
#define DDVM_GUEST_SYSCALL_EXEC_ELF 12u
#define DDVM_GUEST_SYSCALL_EXEC_BIN 13u
#define DDVM_GUEST_SYSCALL_RETURN 14u
#define DDVM_GUEST_SYSCALL_DIR_CREATE 15u
#define DDVM_GUEST_SYSCALL_EXEC_PATH 16u
#define DDVM_GUEST_SYSCALL_HARDWARE_DIAGNOSTICS 17u
#define DDVM_GUEST_SYSCALL_CLOCK_MS 18u

#define DDVM_GUEST_DIAG_POST_RAM       UINT32_C(0x0001)
#define DDVM_GUEST_DIAG_POST_ROM       UINT32_C(0x0002)
#define DDVM_GUEST_DIAG_POST_UART      UINT32_C(0x0004)
#define DDVM_GUEST_DIAG_POST_GICV2     UINT32_C(0x0008)
#define DDVM_GUEST_DIAG_POST_TIMER     UINT32_C(0x0010)
#define DDVM_GUEST_DIAG_POST_ALL       UINT32_C(0x001f)
#define DDVM_GUEST_DIAG_POST_PASSED    UINT32_C(0x0020)
#define DDVM_GUEST_DIAG_NETWORK_ATTACHED UINT32_C(0x0040)
#define DDVM_GUEST_DIAG_NETWORK_PASSED UINT32_C(0x0080)
#define DDVM_GUEST_CONTEXT_DEPTH 8u
#define DDVM_GUEST_IO_MAX 4096u
#define DDVM_GUEST_BLOCK_MAX_SECTORS 8u

typedef bool (*ddvm_guest_write_fn)(void *context, uint32_t fd, const uint8_t *data, size_t length);

typedef struct {
    void *ram;
    size_t ram_size;
    bool vb1_firmware_enabled;
    void *bin_ram;
    size_t bin_ram_size;
    uint32_t bin_ram_base;
    void *exec_ram;
    size_t exec_ram_size;
    uint32_t exec_ram_base;
    void *block_storage;
    size_t block_storage_size;
    uint32_t block_sector_count;
    uint32_t root_partition_index;
    void *block_read_context;
    ddvm_block_read_fn block_read;
    uint32_t ram_base, timer_base, irqc_base, uart_base;
    uint32_t network_base;
    unsigned timer_irq, uart_irq, network_irq;
    void *uart_tx_context;
    ddvm_uart_tx_fn uart_tx;
    void *guest_io_context;
    ddvm_guest_write_fn guest_write;
} ddvm_machine_config;

typedef enum {
    DDVM_MACHINE_EXCEPTION_NONE = 0,
    DDVM_MACHINE_EXCEPTION_SVC,
    DDVM_MACHINE_EXCEPTION_UNDEFINED,
    DDVM_MACHINE_EXCEPTION_IRQ,
    DDVM_MACHINE_EXCEPTION_PREFETCH_ABORT,
    DDVM_MACHINE_EXCEPTION_DATA_ABORT
} ddvm_machine_exception;

typedef enum {
    DDVM_STOP_NONE = 0, DDVM_STOP_GUEST_EXIT, DDVM_STOP_INSTRUCTION_LIMIT,
    DDVM_STOP_GUEST_FAULT, DDVM_STOP_BAD_SYSCALL, DDVM_STOP_HOST_IO_ERROR,
    DDVM_STOP_REQUESTED
} ddvm_stop_reason;

typedef enum {
    DDVM_FIRMWARE_DISABLED = 0,
    DDVM_FIRMWARE_RESET,
    DDVM_FIRMWARE_EXECUTING,
    DDVM_FIRMWARE_HANDED_OFF,
    DDVM_FIRMWARE_FAILED
} ddvm_firmware_status;

typedef enum {
    DDVM_FIRMWARE_FAILURE_NONE = 0,
    DDVM_FIRMWARE_FAILURE_UNHANDLED_EXCEPTION = 1,
    DDVM_FIRMWARE_FAILURE_INVALID_HANDOFF = 2,
    DDVM_FIRMWARE_FAILURE_EXECUTION_FAULT = 3,
    DDVM_FIRMWARE_FAILURE_REPORTED = 4,
    DDVM_FIRMWARE_FAILURE_BOOT_IMAGE_LOAD = 5
} ddvm_firmware_failure;

typedef enum {
    DDVM_FIRMWARE_POST_NOT_RUN = 0,
    DDVM_FIRMWARE_POST_PASSED,
    DDVM_FIRMWARE_POST_FAILED
} ddvm_firmware_post_status;

#define DDVM_FIRMWARE_POST_RAM       UINT32_C(0x01)
#define DDVM_FIRMWARE_POST_ROM       UINT32_C(0x02)
#define DDVM_FIRMWARE_POST_UART      UINT32_C(0x04)
#define DDVM_FIRMWARE_POST_GICV2     UINT32_C(0x08)
#define DDVM_FIRMWARE_POST_TIMER     UINT32_C(0x10)
#define DDVM_FIRMWARE_POST_ALL       UINT32_C(0x1f)

typedef enum {
    DDVM_FIRMWARE_POST_FAILURE_NONE = 0,
    DDVM_FIRMWARE_POST_FAILURE_RAM = 1,
    DDVM_FIRMWARE_POST_FAILURE_ROM = 2,
    DDVM_FIRMWARE_POST_FAILURE_UART = 3,
    DDVM_FIRMWARE_POST_FAILURE_GICV2 = 4,
    DDVM_FIRMWARE_POST_FAILURE_TIMER = 5
} ddvm_firmware_post_failure;

typedef enum {
    DDVM_FIRMWARE_BOOT_DEVICE_NOT_SCANNED = 0,
    DDVM_FIRMWARE_BOOT_DEVICE_NONE,
    DDVM_FIRMWARE_BOOT_DEVICE_INVALID,
    DDVM_FIRMWARE_BOOT_DEVICE_READY
} ddvm_firmware_boot_device_status;

typedef enum {
    DDVM_FIRMWARE_BOOT_PARTITION_NONE = 0,
    DDVM_FIRMWARE_BOOT_PARTITION_MBR,
    DDVM_FIRMWARE_BOOT_PARTITION_GPT
} ddvm_firmware_boot_partition_scheme;

typedef enum {
    DDVM_FIRMWARE_BOOT_TARGET_NONE = 0,
    DDVM_FIRMWARE_BOOT_TARGET_USB,
    DDVM_FIRMWARE_BOOT_TARGET_SETUP
} ddvm_firmware_boot_target;

typedef struct {
    ddvm_firmware_status status;
    ddvm_firmware_failure failure;
    ddvm_firmware_post_status post_status;
    uint32_t post_checks;
    uint32_t post_failure;
    uint32_t handoff_entry;
    uint32_t initial_stack;
    uint32_t boot_attempts;
    ddvm_firmware_boot_device_status boot_device_status;
    ddvm_firmware_boot_partition_scheme boot_partition_scheme;
    ddvm_firmware_boot_target boot_target;
    uint32_t boot_partition_first_sector;
    uint32_t boot_partition_sector_count;
    bool boot_image_loaded;
} ddvm_firmware_state;

typedef struct {
    uint32_t ram_base;
    uint32_t ram_size;
    uint32_t reset_entry;
    uint32_t uart_base;
    uint32_t gicd_base;
    uint32_t gicc_base;
} ddvm_firmware_board_info;

typedef struct {
    ddvm_firmware_status firmware_status;
    ddvm_firmware_failure firmware_failure;
    ddvm_firmware_post_status post_status;
    ddvm_firmware_post_failure post_failure;
    uint32_t post_checks;
    uint32_t boot_attempts;
    ddvm_firmware_boot_device_status boot_device_status;
    ddvm_firmware_boot_partition_scheme boot_partition_scheme;
    ddvm_firmware_boot_target boot_target;
    uint32_t boot_partition_first_sector;
    uint32_t boot_partition_sector_count;
} ddvm_firmware_diagnostics;

typedef struct {
    ddvm_arm32 cpu;
    ddvm_arm32_context caller_contexts[DDVM_GUEST_CONTEXT_DEPTH];
    uint32_t caller_context_depth;
    bool caller_context_exec[DDVM_GUEST_CONTEXT_DEPTH];
    bool exec_program_active;
    void *exec_ram;
    uint32_t exec_ram_base;
    uint32_t exec_ram_size;
    uint32_t exec_entry;
    ddvm_block_device block_device;
    ddvm_block_device partition_device;
    ddvm_ext2_fs ext2_fs;
    ddvm_ramfs ramfs;
    ddvm_irq_controller irqc;
    ddvm_gicv2 gicv2;
    ddvm_virtual_timer timer;
    ddvm_uart uart;
    ddvm_net_controller network;
    uint32_t reset_entry, elf_entry, timer_base, irqc_base, uart_base;
    uint32_t network_base;
    uint32_t image_load_address, image_size;
    uint32_t last_exception_address;
    /* Last guest SVC snapshot, retained for fault diagnostics. */
    uint32_t last_syscall_number, last_syscall_address;
    uint32_t last_syscall_cpsr, last_syscall_spsr, last_syscall_lr;
    uint32_t last_syscall_args[4];
    /* Last instruction/exception transition and syscall failure diagnostics. */
    uint32_t last_step_old_pc, last_step_old_cpsr;
    uint32_t last_step_new_pc, last_step_new_cpsr;
    uint32_t last_step_spsr_svc, last_step_lr_svc;
    ddvm_machine_exception last_step_exception;
    uint32_t last_step_exception_address;
    uint32_t last_syscall_failure_stage;
    uint32_t last_exception_return_target, last_exception_return_cpsr;
    uint32_t last_exception_return_spsr, last_exception_return_lr;
    uint32_t last_exception_return_mode;
    bool last_exception_return_succeeded;
    unsigned timer_irq, uart_irq, network_irq;
    void *uart_tx_context;
    ddvm_uart_tx_fn uart_tx;
    void *guest_io_context;
    ddvm_guest_write_fn guest_write;
    uint32_t exit_status;
    ddvm_stop_reason stop_reason;
    ddvm_machine_exception last_exception;
    bool filesystem_mounted;
    /* Fractional Generic Timer ticks: (nanoseconds * frequency) mod 1e9. */
    uint64_t generic_timer_fractional_numerator;
    bool initialized;
    bool running;
    bool vb1_firmware_enabled;
    ddvm_firmware_state firmware;
} ddvm_machine;

/* RAM storage is caller-owned and must outlive the machine. */
/* Initialize the canonical DDVM-VB1 board configuration (256 MiB RAM). */
#define DDVM_MACHINE_VB1_FIRMWARE_BASE UINT32_C(0x00000000)
#define DDVM_MACHINE_VB1_FIRMWARE_SIZE UINT32_C(0x00001000)
#define DDVM_MACHINE_VB1_RESET_ENTRY UINT32_C(0x00000000)
#define DDVM_MACHINE_VB1_FIRMWARE_RAM_ENTRY DDVM_MACHINE_VB1_RAM_BASE
#define DDVM_MACHINE_VB1_FIRMWARE_STACK_TOP (DDVM_MACHINE_VB1_RAM_BASE + DDVM_MACHINE_VB1_RAM_SIZE)

bool ddvm_machine_config_init_vb1(ddvm_machine_config *, void *ram, size_t ram_size);
bool ddvm_machine_init(ddvm_machine *, const ddvm_machine_config *, uint32_t reset_entry);
bool ddvm_machine_load_flat_image(ddvm_machine *, const void *image,
                                  size_t image_size, uint32_t load_address,
                                  uint32_t entry_offset);
bool ddvm_machine_load_bin32(ddvm_machine *, const void *image,
                             size_t image_size);
bool ddvm_machine_load_elf32(ddvm_machine *, const void *image, size_t image_size);
bool ddvm_machine_load_exec_elf32(ddvm_machine *, const void *image, size_t image_size);
bool ddvm_machine_start(ddvm_machine *);
void ddvm_machine_stop(ddvm_machine *);
void ddvm_machine_reset(ddvm_machine *);
bool ddvm_machine_firmware_get_board_info(const ddvm_machine *,
                                          ddvm_firmware_board_info *);
bool ddvm_machine_firmware_get_diagnostics(const ddvm_machine *,
                                           ddvm_firmware_diagnostics *);
bool ddvm_machine_firmware_run_post(ddvm_machine *);
/* Read-only discovery of the already attached boot block device. */
bool ddvm_machine_firmware_discover_boot_device(ddvm_machine *);
/* Load the discovered primary BIN atomically into VB1 RAM; source remains read-only. */
bool ddvm_machine_firmware_load_boot_image(ddvm_machine *);
bool ddvm_machine_firmware_report_failure(ddvm_machine *,
                                          ddvm_firmware_failure);
bool ddvm_machine_step(ddvm_machine *);
ddvm_stop_reason ddvm_machine_run(ddvm_machine *, uint64_t instruction_limit);
void ddvm_machine_tick(ddvm_machine *, uint32_t ticks);
/* Advance the architectural Generic Timer from elapsed virtual nanoseconds. */
void ddvm_machine_advance_time_ns(ddvm_machine *, uint64_t elapsed_ns);
bool ddvm_machine_uart_receive(ddvm_machine *, uint8_t value);
/* Host-side packet boundary for an attached virtual network controller. */
bool ddvm_machine_network_receive(ddvm_machine *, unsigned interface_id,
                                  const void *packet, size_t length);
bool ddvm_machine_network_dequeue_tx(ddvm_machine *, unsigned interface_id,
                                     void *packet, size_t capacity,
                                     size_t *length);
bool ddvm_machine_network_set_link(ddvm_machine *, unsigned interface_id,
                                   bool link_up);

#endif
