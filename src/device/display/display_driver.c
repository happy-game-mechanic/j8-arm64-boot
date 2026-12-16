#include "display_driver.h"
#include "display_graphics.h"

#define DISPLAY_REG_ID          0u
#define DISPLAY_REG_CONTROL     1u
#define DISPLAY_REG_STATUS      2u
#define DISPLAY_REG_WIDTH       3u
#define DISPLAY_REG_HEIGHT      4u
#define DISPLAY_REG_STRIDE      5u
#define DISPLAY_REG_FORMAT      6u
#define DISPLAY_REG_FB_ADDRESS  7u
#define DISPLAY_REG_FB_SIZE     8u

#define DISPLAY_ID              UINT32_C(0x44445644)
#define DISPLAY_CONTROL_ENABLE  UINT32_C(1)
#define DISPLAY_STATUS_ACTIVE   UINT32_C(1)
#define DISPLAY_FORMAT_RGB565   DDVM_GRAPHICS_FORMAT_RGB565
#define DISPLAY_WIDTH           640u
#define DISPLAY_HEIGHT          480u
#define DISPLAY_STRIDE          (DISPLAY_WIDTH * 2u)
#define DISPLAY_FRAME_BYTES     (DISPLAY_STRIDE * DISPLAY_HEIGHT)

static int draw_startup_screen(ddvm_graphics *graphics)
{
    static const uint32_t bar_colors[8] = {
        UINT32_C(0xffff0000), UINT32_C(0xff00ff00),
        UINT32_C(0xff0000ff), UINT32_C(0xffffff00),
        UINT32_C(0xff00ffff), UINT32_C(0xffff00ff),
        UINT32_C(0xffffffff), UINT32_C(0xff808080)
    };

    /* The machine supplies a zeroed framebuffer at BIN startup. Draw only
       the visible UI elements so startup does not waste guest CPU time
       clearing pixels that are already black. */
    if (!ddvm_graphics_fill_rect(graphics, 0, 0, DISPLAY_WIDTH, 64,
                                 UINT32_C(0xff202c3a)) ||
        !ddvm_graphics_draw_text(graphics, 24, 16, "DROIDDIAG",
                                 UINT32_C(0xffffffff), 4u) ||
        !ddvm_graphics_draw_text(graphics, 26, 78, "VIRTUAL DISPLAY",
                                 UINT32_C(0xffb8c7d9), 2u))
        return 0;

    for (uint32_t i = 0u; i < 8u; ++i) {
        if (!ddvm_graphics_fill_rect(graphics, (int32_t)(i * 80u), 140,
                                     80u, 160u, bar_colors[i]))
            return 0;
    }

    if (!ddvm_graphics_draw_text(graphics, 24, 356, "GUEST GRAPHICS READY",
                                 UINT32_C(0xffe6edf5), 2u) ||
        !ddvm_graphics_draw_text(graphics, 24, 390, "RGB565 640X480",
                                 UINT32_C(0xff8fa6bd), 2u))
        return 0;
    return 1;
}

int ddvm_builtin_display_initialize(void)
{
    volatile uint32_t *registers =
        (volatile uint32_t *)DDVM_BUILTIN_DISPLAY_MMIO_BASE;
    ddvm_graphics graphics;
    uint32_t framebuffer_address;
    uint32_t framebuffer_size;

    if (registers[DISPLAY_REG_ID] != DISPLAY_ID)
        return 0;

    framebuffer_address = registers[DISPLAY_REG_FB_ADDRESS];
    framebuffer_size = registers[DISPLAY_REG_FB_SIZE];
    if (framebuffer_address != DDVM_BUILTIN_DISPLAY_FB_BASE ||
        framebuffer_size < DISPLAY_FRAME_BYTES)
        return 0;

    registers[DISPLAY_REG_CONTROL] = 0u;
    registers[DISPLAY_REG_WIDTH] = DISPLAY_WIDTH;
    registers[DISPLAY_REG_HEIGHT] = DISPLAY_HEIGHT;
    registers[DISPLAY_REG_STRIDE] = DISPLAY_STRIDE;
    registers[DISPLAY_REG_FORMAT] = DISPLAY_FORMAT_RGB565;

    if (!ddvm_graphics_init(&graphics, (volatile void *)framebuffer_address,
                            framebuffer_size, DISPLAY_WIDTH, DISPLAY_HEIGHT,
                            DISPLAY_STRIDE, DISPLAY_FORMAT_RGB565) ||
        !draw_startup_screen(&graphics))
        return 0;

    registers[DISPLAY_REG_CONTROL] = DISPLAY_CONTROL_ENABLE;
    return registers[DISPLAY_REG_STATUS] == DISPLAY_STATUS_ACTIVE;
}
