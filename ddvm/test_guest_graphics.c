#include "../src/device/display/display_graphics.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static uint16_t read_rgb565(const uint8_t *framebuffer, uint32_t stride,
                            uint32_t x, uint32_t y)
{
    const size_t offset = (size_t)y * stride + (size_t)x * 2u;
    return (uint16_t)((uint16_t)framebuffer[offset] |
                      ((uint16_t)framebuffer[offset + 1u] << 8));
}

int main(void)
{
    uint8_t rgb565[16u * 12u * 2u];
    uint8_t xrgb8888[4u * 2u * 4u];
    ddvm_graphics graphics;

    memset(rgb565, 0, sizeof(rgb565));
    assert(ddvm_graphics_init(&graphics, rgb565, sizeof(rgb565),
                              16u, 12u, 32u,
                              DDVM_GRAPHICS_FORMAT_RGB565));
    assert(ddvm_graphics_clear(&graphics, UINT32_C(0xffff0000)));
    assert(read_rgb565(rgb565, 32u, 0u, 0u) == UINT16_C(0xf800));
    assert(read_rgb565(rgb565, 32u, 15u, 11u) == UINT16_C(0xf800));

    assert(ddvm_graphics_draw_pixel(&graphics, 3, 4, UINT32_C(0xff0000ff)));
    assert(read_rgb565(rgb565, 32u, 3u, 4u) == UINT16_C(0x001f));
    assert(!ddvm_graphics_draw_pixel(&graphics, -1, 0, UINT32_C(0xffffffff)));
    assert(!ddvm_graphics_draw_pixel(&graphics, 16, 0, UINT32_C(0xffffffff)));
    assert(!ddvm_graphics_draw_pixel(&graphics, 0, 12, UINT32_C(0xffffffff)));

    /* Rectangles clip to the framebuffer rather than wrapping or overrunning. */
    assert(ddvm_graphics_fill_rect(&graphics, -2, -1, 4u, 3u,
                                   UINT32_C(0xff00ff00)));
    assert(read_rgb565(rgb565, 32u, 0u, 0u) == UINT16_C(0x07e0));
    assert(read_rgb565(rgb565, 32u, 1u, 1u) == UINT16_C(0x07e0));
    assert(read_rgb565(rgb565, 32u, 2u, 1u) == UINT16_C(0xf800));
    assert(ddvm_graphics_fill_rect(&graphics, 100, 100, 20u, 20u,
                                   UINT32_C(0xffffffff)));

    /* The built-in 5x7 font draws uppercase glyphs and supports lowercase. */
    assert(ddvm_graphics_clear(&graphics, UINT32_C(0xff000000)));
    assert(ddvm_graphics_draw_char(&graphics, 2, 2, 'a',
                                   UINT32_C(0xffffffff), 1u));
    assert(read_rgb565(rgb565, 32u, 2u, 2u) == 0u);
    assert(read_rgb565(rgb565, 32u, 2u, 3u) == UINT16_C(0xffff));
    assert(ddvm_graphics_draw_char(&graphics, 8, 2, '!', 
                                   UINT32_C(0xffffffff), 2u));
    assert(ddvm_graphics_draw_text(&graphics, 0, 0, "A1!",
                                   UINT32_C(0xffffffff), 1u) == 18);
    assert(!ddvm_graphics_draw_char(&graphics, 0, 0, 'A',
                                    UINT32_C(0xffffffff), 0u));
    assert(!ddvm_graphics_draw_char(&graphics, 0, 0, 'A',
                                    UINT32_C(0xffffffff), 9u));

    memset(xrgb8888, 0, sizeof(xrgb8888));
    assert(ddvm_graphics_init(&graphics, xrgb8888, sizeof(xrgb8888),
                              4u, 2u, 16u,
                              DDVM_GRAPHICS_FORMAT_XRGB8888));
    assert(ddvm_graphics_draw_pixel(&graphics, 1, 1,
                                    UINT32_C(0xff123456)));
    {
        const size_t offset = 16u + 4u;
        assert(xrgb8888[offset] == 0x56u);
        assert(xrgb8888[offset + 1u] == 0x34u);
        assert(xrgb8888[offset + 2u] == 0x12u);
        assert(xrgb8888[offset + 3u] == 0u);
    }
    assert(ddvm_graphics_clear(&graphics, UINT32_C(0xffabcdef)));
    assert(xrgb8888[0] == 0xefu && xrgb8888[1] == 0xcdu &&
           xrgb8888[2] == 0xabu && xrgb8888[3] == 0u);

    assert(!ddvm_graphics_init(&graphics, rgb565, sizeof(rgb565),
                               16u, 12u, 16u,
                               DDVM_GRAPHICS_FORMAT_RGB565));
    assert(!ddvm_graphics_init(&graphics, rgb565, sizeof(rgb565),
                               16u, 12u, 32u, 99u));
    assert(!ddvm_graphics_init(&graphics, rgb565, 8u,
                               16u, 12u, 32u,
                               DDVM_GRAPHICS_FORMAT_RGB565));
    assert(!ddvm_graphics_init(&graphics, NULL, sizeof(rgb565),
                               16u, 12u, 32u,
                               DDVM_GRAPHICS_FORMAT_RGB565));

    puts("DDVM guest graphics API RGB565/XRGB8888, clipping, primitives and bitmap text: PASS");
    return 0;
}
