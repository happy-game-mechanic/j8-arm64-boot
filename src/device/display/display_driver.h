#ifndef DDVM_BUILTIN_DISPLAY_DRIVER_H
#define DDVM_BUILTIN_DISPLAY_DRIVER_H

#include <stdint.h>

/*
 * Trusted BIN-resident driver for the DDVM virtual display device.
 * The guest /device tree remains non-executable; this code is linked into
 * the primary BIN firmware and initialized through the device MMIO contract.
 */
#define DDVM_BUILTIN_DISPLAY_MMIO_BASE UINT32_C(0x10000300)
#define DDVM_BUILTIN_DISPLAY_FB_BASE UINT32_C(0x82000000)

int ddvm_builtin_display_initialize(void);

#endif
