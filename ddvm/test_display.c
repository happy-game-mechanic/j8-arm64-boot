#include "display.h"
#include <assert.h>
#include <stdint.h>

int main(void) {
    ddvm_display display;
    ddvm_memory_bus bus;
    uint32_t value = 0u;
    const uint32_t base = UINT32_C(0x10000300);

    ddvm_display_init(&display);
    assert(display.width == 640u && display.height == 480u);
    assert(display.format == DDVM_DISPLAY_FORMAT_RGB565);
    assert(display.stride == 1280u);
    assert(!ddvm_display_mode_valid(&display)); /* No framebuffer assigned. */
    assert(ddvm_bus_init(&bus));
    assert(ddvm_display_map(&bus, &display, base));
    assert(ddvm_bus_read(&bus, base + DDVM_DISPLAY_REG_ID, 4u,
                         DDVM_ACCESS_READ, &value));
    assert(value == DDVM_DISPLAY_ID);

    assert(ddvm_bus_write(&bus, base + DDVM_DISPLAY_REG_FB_ADDRESS, 4u,
                          UINT32_C(0x82000000)));
    assert(ddvm_bus_write(&bus, base + DDVM_DISPLAY_REG_FB_SIZE, 4u, 614400u));
    assert(ddvm_bus_write(&bus, base + DDVM_DISPLAY_REG_CONTROL, 4u,
                          DDVM_DISPLAY_CONTROL_ENABLE));
    assert(ddvm_bus_read(&bus, base + DDVM_DISPLAY_REG_STATUS, 4u,
                         DDVM_ACCESS_READ, &value));
    assert(value == DDVM_DISPLAY_STATUS_ACTIVE);

    /* XRGB8888 requires a four-byte pixel stride and a larger buffer. */
    assert(ddvm_bus_write(&bus, base + DDVM_DISPLAY_REG_FORMAT, 4u,
                          DDVM_DISPLAY_FORMAT_XRGB8888));
    assert(ddvm_bus_read(&bus, base + DDVM_DISPLAY_REG_STATUS, 4u,
                         DDVM_ACCESS_READ, &value));
    assert(value == DDVM_DISPLAY_STATUS_INVALID_MODE);
    assert(ddvm_bus_write(&bus, base + DDVM_DISPLAY_REG_STRIDE, 4u, 2560u));
    assert(ddvm_bus_write(&bus, base + DDVM_DISPLAY_REG_FB_SIZE, 4u, 1228800u));
    assert(ddvm_bus_read(&bus, base + DDVM_DISPLAY_REG_STATUS, 4u,
                         DDVM_ACCESS_READ, &value));
    assert(value == DDVM_DISPLAY_STATUS_ACTIVE);

    /* Reject framebuffer address overflow and out-of-range dimensions. */
    assert(ddvm_bus_write(&bus, base + DDVM_DISPLAY_REG_FB_ADDRESS, 4u,
                          UINT32_C(0xfffff000)));
    assert(ddvm_bus_read(&bus, base + DDVM_DISPLAY_REG_STATUS, 4u,
                         DDVM_ACCESS_READ, &value));
    assert(value == DDVM_DISPLAY_STATUS_INVALID_MODE);
    assert(ddvm_bus_write(&bus, base + DDVM_DISPLAY_REG_FB_ADDRESS, 4u,
                          UINT32_C(0x82000000)));
    assert(ddvm_bus_write(&bus, base + DDVM_DISPLAY_REG_FORMAT, 4u,
                          DDVM_DISPLAY_FORMAT_RGB565));
    assert(ddvm_bus_write(&bus, base + DDVM_DISPLAY_REG_STRIDE, 4u, 1280u));
    assert(ddvm_bus_write(&bus, base + DDVM_DISPLAY_REG_FB_SIZE, 4u, 614400u));
    assert(ddvm_bus_write(&bus, base + DDVM_DISPLAY_REG_WIDTH, 4u, 2000u));
    assert(ddvm_bus_read(&bus, base + DDVM_DISPLAY_REG_STATUS, 4u,
                         DDVM_ACCESS_READ, &value));
    assert(value == DDVM_DISPLAY_STATUS_INVALID_MODE);
    assert(!ddvm_display_map(&bus, &display, base));
    assert(!ddvm_bus_read(&bus, base + 1u, 4u, DDVM_ACCESS_READ, &value));
    return 0;
}
