#ifndef DDVM_DISPLAY_RENDER_H
#define DDVM_DISPLAY_RENDER_H

#include "display.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Convert an enabled guest framebuffer into opaque ARGB8888 host pixels. */
bool ddvm_display_render_argb(const ddvm_display *display,
                              const void *framebuffer,
                              size_t framebuffer_size,
                              uint32_t *pixels,
                              size_t pixel_capacity);

#endif
