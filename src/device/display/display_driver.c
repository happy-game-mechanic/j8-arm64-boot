#include "display_driver.h"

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
#define DISPLAY_FORMAT_RGB565   UINT32_C(1)
#define DISPLAY_WIDTH           640u
#define DISPLAY_HEIGHT          480u
#define DISPLAY_STRIDE          (DISPLAY_WIDTH * 2u)
#define DISPLAY_FRAME_BYTES     (DISPLAY_STRIDE * DISPLAY_HEIGHT)

static uint16_t test_pattern_pixel(uint32_t x, uint32_t y)
{
    if (x < 8u || y < 8u || x >= DISPLAY_WIDTH - 8u ||
        y >= DISPLAY_HEIGHT - 8u)
        return UINT16_C(0xffff);
    if (x < 80u) return UINT16_C(0xf800);
    if (x < 160u) return UINT16_C(0x07e0);
    if (x < 240u) return UINT16_C(0x001f);
    if (x < 320u) return UINT16_C(0xffff);
    if (x < 400u) return UINT16_C(0xffe0);
    if (x < 480u) return UINT16_C(0xf81f);
    if (x < 560u) return UINT16_C(0x07ff);
    return UINT16_C(0x0000);
}

int ddvm_builtin_display_initialize(void)
{
    volatile uint32_t *registers =
        (volatile uint32_t *)DDVM_BUILTIN_DISPLAY_MMIO_BASE;
    volatile uint16_t *framebuffer;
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

    /*
     * Paint a 640x120 diagnostic band. The rest of the zeroed framebuffer
     * remains black. Incrementing a row pointer avoids compiler-generated
     * multiply/carry sequences unsupported by the current ARM32 interpreter.
     */
    framebuffer = (volatile uint16_t *)framebuffer_address;
    for (uint32_t y = 0u; y < 120u; ++y) {
        for (uint32_t x = 0u; x < DISPLAY_WIDTH; ++x)
            framebuffer[x] = test_pattern_pixel(x, y);
        framebuffer += DISPLAY_WIDTH;
    }

    registers[DISPLAY_REG_CONTROL] = DISPLAY_CONTROL_ENABLE;
    return registers[DISPLAY_REG_STATUS] == DISPLAY_STATUS_ACTIVE;
}
