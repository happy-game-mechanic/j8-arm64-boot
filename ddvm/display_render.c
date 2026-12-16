#include "display_render.h"

static uint8_t expand5(uint32_t value) {
    return (uint8_t)((value * 255u + 15u) / 31u);
}

static uint8_t expand6(uint32_t value) {
    return (uint8_t)((value * 255u + 31u) / 63u);
}

bool ddvm_display_render_argb(const ddvm_display *display,
                              const void *framebuffer,
                              size_t framebuffer_size,
                              uint32_t *pixels,
                              size_t pixel_capacity) {
    const uint8_t *source = framebuffer;
    size_t pixel_count;
    uint32_t bytes_per_pixel;
    uint64_t required_bytes;
    if (!display || !framebuffer || !pixels ||
        (display->control & DDVM_DISPLAY_CONTROL_ENABLE) == 0u ||
        display->status != DDVM_DISPLAY_STATUS_ACTIVE ||
        !ddvm_display_mode_valid(display))
        return false;
    if (display->format == DDVM_DISPLAY_FORMAT_RGB565)
        bytes_per_pixel = 2u;
    else if (display->format == DDVM_DISPLAY_FORMAT_XRGB8888)
        bytes_per_pixel = 4u;
    else
        return false;
    pixel_count = (size_t)display->width * display->height;
    required_bytes = (uint64_t)display->stride * display->height;
    if (required_bytes > framebuffer_size || pixel_count > pixel_capacity)
        return false;

    for (uint32_t y = 0u; y < display->height; ++y) {
        const uint8_t *row = source + (size_t)y * display->stride;
        for (uint32_t x = 0u; x < display->width; ++x) {
            uint32_t argb;
            if (bytes_per_pixel == 2u) {
                const size_t offset = (size_t)x * 2u;
                const uint32_t value = (uint32_t)row[offset] |
                    ((uint32_t)row[offset + 1u] << 8);
                const uint32_t red = expand5((value >> 11) & 0x1fu);
                const uint32_t green = expand6((value >> 5) & 0x3fu);
                const uint32_t blue = expand5(value & 0x1fu);
                argb = UINT32_C(0xff000000) | (red << 16) |
                       (green << 8) | blue;
            } else {
                const size_t offset = (size_t)x * 4u;
                const uint32_t value = (uint32_t)row[offset] |
                    ((uint32_t)row[offset + 1u] << 8) |
                    ((uint32_t)row[offset + 2u] << 16) |
                    ((uint32_t)row[offset + 3u] << 24);
                argb = UINT32_C(0xff000000) | (value & UINT32_C(0x00ffffff));
            }
            pixels[(size_t)y * display->width + x] = argb;
        }
    }
    return true;
}
