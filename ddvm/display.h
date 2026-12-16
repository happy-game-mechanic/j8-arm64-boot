#ifndef DDVM_DISPLAY_H
#define DDVM_DISPLAY_H

#include "arm32.h"
#include <stdbool.h>
#include <stdint.h>

#define DDVM_DISPLAY_MMIO_SIZE UINT32_C(0x100)
#define DDVM_DISPLAY_REG_ID UINT32_C(0x00)
#define DDVM_DISPLAY_REG_CONTROL UINT32_C(0x04)
#define DDVM_DISPLAY_REG_STATUS UINT32_C(0x08)
#define DDVM_DISPLAY_REG_WIDTH UINT32_C(0x0c)
#define DDVM_DISPLAY_REG_HEIGHT UINT32_C(0x10)
#define DDVM_DISPLAY_REG_STRIDE UINT32_C(0x14)
#define DDVM_DISPLAY_REG_FORMAT UINT32_C(0x18)
#define DDVM_DISPLAY_REG_FB_ADDRESS UINT32_C(0x1c)
#define DDVM_DISPLAY_REG_FB_SIZE UINT32_C(0x20)

#define DDVM_DISPLAY_ID UINT32_C(0x44445644) /* "DDVD" */
#define DDVM_DISPLAY_CONTROL_ENABLE UINT32_C(1)
#define DDVM_DISPLAY_STATUS_ACTIVE UINT32_C(1)
#define DDVM_DISPLAY_STATUS_INVALID_MODE UINT32_C(2)

#define DDVM_DISPLAY_FORMAT_RGB565 UINT32_C(1)
#define DDVM_DISPLAY_FORMAT_XRGB8888 UINT32_C(2)
#define DDVM_DISPLAY_DEFAULT_WIDTH UINT32_C(640)
#define DDVM_DISPLAY_DEFAULT_HEIGHT UINT32_C(480)
#define DDVM_DISPLAY_MAX_WIDTH UINT32_C(1920)
#define DDVM_DISPLAY_MAX_HEIGHT UINT32_C(1080)
#define DDVM_DISPLAY_MAX_FRAMEBUFFER_SIZE UINT32_C(8294400)

typedef struct {
    uint32_t control;
    uint32_t status;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t format;
    uint32_t framebuffer_address;
    uint32_t framebuffer_size;
} ddvm_display;

void ddvm_display_init(ddvm_display *display);
bool ddvm_display_mode_valid(const ddvm_display *display);
bool ddvm_display_map(ddvm_memory_bus *bus, ddvm_display *display,
                      uint32_t base);

#endif
