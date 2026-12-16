#include "display.h"
#include <string.h>

static uint32_t bytes_per_pixel(uint32_t format) {
    if (format == DDVM_DISPLAY_FORMAT_RGB565) return 2u;
    if (format == DDVM_DISPLAY_FORMAT_XRGB8888) return 4u;
    return 0u;
}

bool ddvm_display_mode_valid(const ddvm_display *display) {
    uint32_t pixel_bytes;
    uint64_t minimum_stride, required_size, framebuffer_end;
    if (!display || display->width == 0u || display->height == 0u ||
        display->width > DDVM_DISPLAY_MAX_WIDTH ||
        display->height > DDVM_DISPLAY_MAX_HEIGHT ||
        display->framebuffer_address == 0u ||
        display->framebuffer_size == 0u ||
        display->framebuffer_size > DDVM_DISPLAY_MAX_FRAMEBUFFER_SIZE)
        return false;
    pixel_bytes = bytes_per_pixel(display->format);
    if (pixel_bytes == 0u) return false;
    minimum_stride = (uint64_t)display->width * pixel_bytes;
    if (display->stride < minimum_stride || (display->stride & 3u) != 0u)
        return false;
    required_size = (uint64_t)display->stride * display->height;
    framebuffer_end = (uint64_t)display->framebuffer_address +
                      display->framebuffer_size;
    return required_size <= display->framebuffer_size &&
           framebuffer_end <= UINT64_C(0x100000000);
}

static void update_status(ddvm_display *display) {
    if (!display) return;
    display->status = 0u;
    if ((display->control & DDVM_DISPLAY_CONTROL_ENABLE) == 0u) return;
    if (ddvm_display_mode_valid(display))
        display->status = DDVM_DISPLAY_STATUS_ACTIVE;
    else
        display->status = DDVM_DISPLAY_STATUS_INVALID_MODE;
}

void ddvm_display_init(ddvm_display *display) {
    if (!display) return;
    memset(display, 0, sizeof(*display));
    display->width = DDVM_DISPLAY_DEFAULT_WIDTH;
    display->height = DDVM_DISPLAY_DEFAULT_HEIGHT;
    display->stride = DDVM_DISPLAY_DEFAULT_WIDTH * 2u;
    display->format = DDVM_DISPLAY_FORMAT_RGB565;
    display->framebuffer_size = display->stride * display->height;
}

static bool display_read(void *context, uint32_t offset, unsigned width,
                         uint32_t *value) {
    ddvm_display *display = context;
    if (!display || !value || width != 4u || (offset & 3u)) return false;
    switch (offset) {
    case DDVM_DISPLAY_REG_ID: *value = DDVM_DISPLAY_ID; return true;
    case DDVM_DISPLAY_REG_CONTROL: *value = display->control; return true;
    case DDVM_DISPLAY_REG_STATUS: *value = display->status; return true;
    case DDVM_DISPLAY_REG_WIDTH: *value = display->width; return true;
    case DDVM_DISPLAY_REG_HEIGHT: *value = display->height; return true;
    case DDVM_DISPLAY_REG_STRIDE: *value = display->stride; return true;
    case DDVM_DISPLAY_REG_FORMAT: *value = display->format; return true;
    case DDVM_DISPLAY_REG_FB_ADDRESS: *value = display->framebuffer_address; return true;
    case DDVM_DISPLAY_REG_FB_SIZE: *value = display->framebuffer_size; return true;
    default: return false;
    }
}

static bool display_write(void *context, uint32_t offset, unsigned width,
                          uint32_t value) {
    ddvm_display *display = context;
    if (!display || width != 4u || (offset & 3u)) return false;
    switch (offset) {
    case DDVM_DISPLAY_REG_CONTROL:
        display->control = value & DDVM_DISPLAY_CONTROL_ENABLE;
        break;
    case DDVM_DISPLAY_REG_WIDTH: display->width = value; break;
    case DDVM_DISPLAY_REG_HEIGHT: display->height = value; break;
    case DDVM_DISPLAY_REG_STRIDE: display->stride = value; break;
    case DDVM_DISPLAY_REG_FORMAT: display->format = value; break;
    case DDVM_DISPLAY_REG_FB_ADDRESS: display->framebuffer_address = value; break;
    case DDVM_DISPLAY_REG_FB_SIZE: display->framebuffer_size = value; break;
    default: return false;
    }
    update_status(display);
    return true;
}

bool ddvm_display_map(ddvm_memory_bus *bus, ddvm_display *display,
                      uint32_t base) {
    if (!bus || !display || base == 0u ||
        (uint64_t)base + DDVM_DISPLAY_MMIO_SIZE > UINT64_C(0x100000000))
        return false;
    return ddvm_bus_map_mmio(bus, base, DDVM_DISPLAY_MMIO_SIZE,
        DDVM_MEM_READ | DDVM_MEM_WRITE, display, display_read, display_write);
}
