#include "display_render.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>

int main(void) {
    ddvm_display display;
    uint8_t framebuffer[16] = {0};
    uint32_t pixels[4] = {0};

    ddvm_display_init(&display);
    display.width = 2u;
    display.height = 2u;
    display.stride = 4u;
    display.framebuffer_address = UINT32_C(0x82000000);
    display.framebuffer_size = sizeof(framebuffer);
    display.control = DDVM_DISPLAY_CONTROL_ENABLE;
    display.status = DDVM_DISPLAY_STATUS_ACTIVE;

    /* RGB565: red, green, blue, white. */
    framebuffer[0] = 0x00u; framebuffer[1] = 0xf8u;
    framebuffer[2] = 0xe0u; framebuffer[3] = 0x07u;
    framebuffer[4] = 0x1fu; framebuffer[5] = 0x00u;
    framebuffer[6] = 0xffu; framebuffer[7] = 0xffu;
    assert(ddvm_display_render_argb(&display, framebuffer, sizeof(framebuffer),
                                    pixels, 4u));
    assert(pixels[0] == UINT32_C(0xffff0000));
    assert(pixels[1] == UINT32_C(0xff00ff00));
    assert(pixels[2] == UINT32_C(0xff0000ff));
    assert(pixels[3] == UINT32_C(0xffffffff));
    assert(!ddvm_display_render_argb(&display, framebuffer, sizeof(framebuffer),
                                     pixels, 3u));
    assert(!ddvm_display_render_argb(&display, framebuffer, 7u, pixels, 4u));

    display.format = DDVM_DISPLAY_FORMAT_XRGB8888;
    display.stride = 8u;
    display.framebuffer_size = 16u;
    framebuffer[0] = 0x33u; framebuffer[1] = 0x22u;
    framebuffer[2] = 0x11u; framebuffer[3] = 0x00u;
    assert(ddvm_display_render_argb(&display, framebuffer, sizeof(framebuffer),
                                    pixels, 4u));
    assert(pixels[0] == UINT32_C(0xff112233));

    display.status = DDVM_DISPLAY_STATUS_INVALID_MODE;
    assert(!ddvm_display_render_argb(&display, framebuffer, sizeof(framebuffer),
                                     pixels, 4u));
    puts("DDVM display renderer tests: PASS");
    return 0;
}
