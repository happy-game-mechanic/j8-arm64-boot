#ifndef DDVM_DISPLAY_GRAPHICS_H
#define DDVM_DISPLAY_GRAPHICS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Pixel formats match the DDVM virtual display controller register values. */
#define DDVM_GRAPHICS_FORMAT_RGB565 UINT32_C(1)
#define DDVM_GRAPHICS_FORMAT_XRGB8888 UINT32_C(2)

typedef struct {
    volatile uint8_t *framebuffer;
    size_t framebuffer_size;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t format;
} ddvm_graphics;

/*
 * Initialize a bounded drawing context over the guest framebuffer.
 * Colors accepted by drawing functions are 0xAARRGGBB; alpha is ignored.
 */
bool ddvm_graphics_init(ddvm_graphics *graphics, volatile void *framebuffer,
                        size_t framebuffer_size, uint32_t width,
                        uint32_t height, uint32_t stride, uint32_t format);

bool ddvm_graphics_clear(ddvm_graphics *graphics, uint32_t argb);
bool ddvm_graphics_draw_pixel(ddvm_graphics *graphics, int32_t x, int32_t y,
                              uint32_t argb);
bool ddvm_graphics_fill_rect(ddvm_graphics *graphics, int32_t x, int32_t y,
                             uint32_t width, uint32_t height, uint32_t argb);

/* Built-in 5x7 bitmap font; lowercase ASCII is rendered as uppercase. */
bool ddvm_graphics_draw_char(ddvm_graphics *graphics, int32_t x, int32_t y,
                             char character, uint32_t argb, uint32_t scale);
/* Returns the x coordinate immediately after the final character. */
int32_t ddvm_graphics_draw_text(ddvm_graphics *graphics, int32_t x, int32_t y,
                                const char *text, uint32_t argb,
                                uint32_t scale);

#endif
