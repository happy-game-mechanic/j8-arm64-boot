#include "display_graphics.h"


#define DDVM_GRAPHICS_MAX_WIDTH UINT32_C(1920)
#define DDVM_GRAPHICS_MAX_HEIGHT UINT32_C(1080)

static uint32_t bytes_per_pixel(uint32_t format)
{
    if (format == DDVM_GRAPHICS_FORMAT_RGB565) return 2u;
    if (format == DDVM_GRAPHICS_FORMAT_XRGB8888) return 4u;
    return 0u;
}

bool ddvm_graphics_init(ddvm_graphics *graphics, volatile void *framebuffer,
                        size_t framebuffer_size, uint32_t width,
                        uint32_t height, uint32_t stride, uint32_t format)
{
    const uint32_t pixel_bytes = bytes_per_pixel(format);
    const uint64_t required = (uint64_t)stride * height;
    if (!graphics || !framebuffer || pixel_bytes == 0u ||
        width == 0u || height == 0u ||
        width > DDVM_GRAPHICS_MAX_WIDTH || height > DDVM_GRAPHICS_MAX_HEIGHT ||
        stride < width * pixel_bytes || (stride & 3u) != 0u ||
        required > framebuffer_size)
        return false;

    graphics->framebuffer = (volatile uint8_t *)framebuffer;
    graphics->framebuffer_size = framebuffer_size;
    graphics->width = width;
    graphics->height = height;
    graphics->stride = stride;
    graphics->format = format;
    return true;
}

static uint16_t pack_rgb565(uint32_t argb)
{
    const uint32_t red = (argb >> 16) & 0xffu;
    const uint32_t green = (argb >> 8) & 0xffu;
    const uint32_t blue = argb & 0xffu;
    return (uint16_t)(((red >> 3) << 11) |
                      ((green >> 2) << 5) | (blue >> 3));
}

static uint32_t pack_xrgb8888(uint32_t argb)
{
    return argb & UINT32_C(0x00ffffff);
}

static bool graphics_valid(const ddvm_graphics *graphics)
{
    const uint32_t pixel_bytes = graphics
        ? bytes_per_pixel(graphics->format) : 0u;
    if (!graphics || !graphics->framebuffer || pixel_bytes == 0u ||
        graphics->width == 0u || graphics->height == 0u ||
        graphics->width > DDVM_GRAPHICS_MAX_WIDTH ||
        graphics->height > DDVM_GRAPHICS_MAX_HEIGHT ||
        graphics->stride < graphics->width * pixel_bytes ||
        (graphics->stride & 3u) != 0u)
        return false;
    return (uint64_t)graphics->stride * graphics->height <=
           graphics->framebuffer_size;
}

static bool write_pixel(ddvm_graphics *graphics, uint32_t x, uint32_t y,
                        uint32_t argb)
{
    const uint32_t pixel_bytes = bytes_per_pixel(graphics->format);
    const size_t offset = (size_t)y * graphics->stride +
                          (size_t)x * pixel_bytes;
    if (offset > graphics->framebuffer_size ||
        pixel_bytes > graphics->framebuffer_size - offset)
        return false;

    if (pixel_bytes == 2u) {
        const uint16_t value = pack_rgb565(argb);
        graphics->framebuffer[offset] = (uint8_t)value;
        graphics->framebuffer[offset + 1u] = (uint8_t)(value >> 8);
    } else {
        const uint32_t value = pack_xrgb8888(argb);
        graphics->framebuffer[offset] = (uint8_t)value;
        graphics->framebuffer[offset + 1u] = (uint8_t)(value >> 8);
        graphics->framebuffer[offset + 2u] = (uint8_t)(value >> 16);
        graphics->framebuffer[offset + 3u] = 0u;
    }
    return true;
}

bool ddvm_graphics_draw_pixel(ddvm_graphics *graphics, int32_t x, int32_t y,
                              uint32_t argb)
{
    if (!graphics_valid(graphics) || x < 0 || y < 0 ||
        (uint32_t)x >= graphics->width || (uint32_t)y >= graphics->height)
        return false;
    return write_pixel(graphics, (uint32_t)x, (uint32_t)y, argb);
}

bool ddvm_graphics_clear(ddvm_graphics *graphics, uint32_t argb)
{
    if (!graphics_valid(graphics)) return false;
    if (graphics->format == DDVM_GRAPHICS_FORMAT_RGB565) {
        const uint16_t value = pack_rgb565(argb);
        for (uint32_t y = 0u; y < graphics->height; ++y) {
            volatile uint16_t *row = (volatile uint16_t *)
                (graphics->framebuffer + (size_t)y * graphics->stride);
            for (uint32_t x = 0u; x < graphics->width; ++x)
                row[x] = value;
        }
    } else {
        const uint32_t value = pack_xrgb8888(argb);
        for (uint32_t y = 0u; y < graphics->height; ++y) {
            volatile uint32_t *row = (volatile uint32_t *)
                (graphics->framebuffer + (size_t)y * graphics->stride);
            for (uint32_t x = 0u; x < graphics->width; ++x)
                row[x] = value;
        }
    }
    return true;
}

bool ddvm_graphics_fill_rect(ddvm_graphics *graphics, int32_t x, int32_t y,
                             uint32_t width, uint32_t height, uint32_t argb)
{
    int64_t left, top, right, bottom;
    if (!graphics_valid(graphics)) return false;
    if (width == 0u || height == 0u) return true;

    left = x;
    top = y;
    right = left + (int64_t)width;
    bottom = top + (int64_t)height;
    if (right <= 0 || bottom <= 0 || left >= graphics->width ||
        top >= graphics->height)
        return true;
    if (left < 0) left = 0;
    if (top < 0) top = 0;
    if (right > graphics->width) right = graphics->width;
    if (bottom > graphics->height) bottom = graphics->height;

    if (graphics->format == DDVM_GRAPHICS_FORMAT_RGB565) {
        const uint16_t value = pack_rgb565(argb);
        for (int64_t row_index = top; row_index < bottom; ++row_index) {
            volatile uint16_t *row = (volatile uint16_t *)
                (graphics->framebuffer +
                 (size_t)row_index * graphics->stride);
            for (int64_t column = left; column < right; ++column)
                row[column] = value;
        }
    } else {
        const uint32_t value = pack_xrgb8888(argb);
        for (int64_t row_index = top; row_index < bottom; ++row_index) {
            volatile uint32_t *row = (volatile uint32_t *)
                (graphics->framebuffer +
                 (size_t)row_index * graphics->stride);
            for (int64_t column = left; column < right; ++column)
                row[column] = value;
        }
    }
    return true;
}

/* Each byte stores one 7-bit vertical column, least-significant bit at top. */
static void glyph_columns(char character, uint8_t columns[5])
{
    static const uint8_t blank[5] = {0, 0, 0, 0, 0};
    const char c = (character >= 'a' && character <= 'z')
                       ? (char)(character - 'a' + 'A') : character;
    const uint8_t *glyph = blank;
    switch (c) {
    case 'A': { static const uint8_t g[5]={0x7e,0x11,0x11,0x11,0x7e}; glyph=g; break; }
    case 'B': { static const uint8_t g[5]={0x7f,0x49,0x49,0x49,0x36}; glyph=g; break; }
    case 'C': { static const uint8_t g[5]={0x3e,0x41,0x41,0x41,0x22}; glyph=g; break; }
    case 'D': { static const uint8_t g[5]={0x7f,0x41,0x41,0x22,0x1c}; glyph=g; break; }
    case 'E': { static const uint8_t g[5]={0x7f,0x49,0x49,0x49,0x41}; glyph=g; break; }
    case 'F': { static const uint8_t g[5]={0x7f,0x09,0x09,0x09,0x01}; glyph=g; break; }
    case 'G': { static const uint8_t g[5]={0x3e,0x41,0x49,0x49,0x7a}; glyph=g; break; }
    case 'H': { static const uint8_t g[5]={0x7f,0x08,0x08,0x08,0x7f}; glyph=g; break; }
    case 'I': { static const uint8_t g[5]={0x00,0x41,0x7f,0x41,0x00}; glyph=g; break; }
    case 'J': { static const uint8_t g[5]={0x20,0x40,0x41,0x3f,0x01}; glyph=g; break; }
    case 'K': { static const uint8_t g[5]={0x7f,0x08,0x14,0x22,0x41}; glyph=g; break; }
    case 'L': { static const uint8_t g[5]={0x7f,0x40,0x40,0x40,0x40}; glyph=g; break; }
    case 'M': { static const uint8_t g[5]={0x7f,0x02,0x0c,0x02,0x7f}; glyph=g; break; }
    case 'N': { static const uint8_t g[5]={0x7f,0x04,0x08,0x10,0x7f}; glyph=g; break; }
    case 'O': { static const uint8_t g[5]={0x3e,0x41,0x41,0x41,0x3e}; glyph=g; break; }
    case 'P': { static const uint8_t g[5]={0x7f,0x09,0x09,0x09,0x06}; glyph=g; break; }
    case 'Q': { static const uint8_t g[5]={0x3e,0x41,0x51,0x21,0x5e}; glyph=g; break; }
    case 'R': { static const uint8_t g[5]={0x7f,0x09,0x19,0x29,0x46}; glyph=g; break; }
    case 'S': { static const uint8_t g[5]={0x46,0x49,0x49,0x49,0x31}; glyph=g; break; }
    case 'T': { static const uint8_t g[5]={0x01,0x01,0x7f,0x01,0x01}; glyph=g; break; }
    case 'U': { static const uint8_t g[5]={0x3f,0x40,0x40,0x40,0x3f}; glyph=g; break; }
    case 'V': { static const uint8_t g[5]={0x1f,0x20,0x40,0x20,0x1f}; glyph=g; break; }
    case 'W': { static const uint8_t g[5]={0x3f,0x40,0x38,0x40,0x3f}; glyph=g; break; }
    case 'X': { static const uint8_t g[5]={0x63,0x14,0x08,0x14,0x63}; glyph=g; break; }
    case 'Y': { static const uint8_t g[5]={0x07,0x08,0x70,0x08,0x07}; glyph=g; break; }
    case 'Z': { static const uint8_t g[5]={0x61,0x51,0x49,0x45,0x43}; glyph=g; break; }
    case '0': { static const uint8_t g[5]={0x3e,0x51,0x49,0x45,0x3e}; glyph=g; break; }
    case '1': { static const uint8_t g[5]={0x00,0x42,0x7f,0x40,0x00}; glyph=g; break; }
    case '2': { static const uint8_t g[5]={0x62,0x51,0x49,0x49,0x46}; glyph=g; break; }
    case '3': { static const uint8_t g[5]={0x22,0x41,0x49,0x49,0x36}; glyph=g; break; }
    case '4': { static const uint8_t g[5]={0x18,0x14,0x12,0x7f,0x10}; glyph=g; break; }
    case '5': { static const uint8_t g[5]={0x2f,0x49,0x49,0x49,0x31}; glyph=g; break; }
    case '6': { static const uint8_t g[5]={0x3e,0x49,0x49,0x49,0x32}; glyph=g; break; }
    case '7': { static const uint8_t g[5]={0x01,0x71,0x09,0x05,0x03}; glyph=g; break; }
    case '8': { static const uint8_t g[5]={0x36,0x49,0x49,0x49,0x36}; glyph=g; break; }
    case '9': { static const uint8_t g[5]={0x26,0x49,0x49,0x49,0x3e}; glyph=g; break; }
    case '.': { static const uint8_t g[5]={0x00,0x60,0x60,0x00,0x00}; glyph=g; break; }
    case ':': { static const uint8_t g[5]={0x00,0x36,0x36,0x00,0x00}; glyph=g; break; }
    case '-': { static const uint8_t g[5]={0x08,0x08,0x08,0x08,0x08}; glyph=g; break; }
    case '/': { static const uint8_t g[5]={0x20,0x10,0x08,0x04,0x02}; glyph=g; break; }
    case '!': { static const uint8_t g[5]={0x00,0x00,0x5f,0x00,0x00}; glyph=g; break; }
    case '?': { static const uint8_t g[5]={0x02,0x01,0x51,0x09,0x06}; glyph=g; break; }
    default: glyph = blank; break;
    }
    for (uint32_t i = 0u; i < 5u; ++i) columns[i] = glyph[i];
}

bool ddvm_graphics_draw_char(ddvm_graphics *graphics, int32_t x, int32_t y,
                             char character, uint32_t argb, uint32_t scale)
{
    uint8_t columns[5];
    if (!graphics || !graphics->framebuffer || scale == 0u || scale > 8u)
        return false;
    glyph_columns(character, columns);
    for (uint32_t column = 0u; column < 5u; ++column) {
        for (uint32_t row = 0u; row < 7u; ++row) {
            if ((columns[column] & (uint8_t)(1u << row)) != 0u) {
                const int64_t px = (int64_t)x + (int64_t)column * scale;
                const int64_t py = (int64_t)y + (int64_t)row * scale;
                if (px >= INT32_MIN && px <= INT32_MAX &&
                    py >= INT32_MIN && py <= INT32_MAX) {
                    if (!ddvm_graphics_fill_rect(graphics, (int32_t)px,
                            (int32_t)py, scale, scale, argb))
                        return false;
                }
            }
        }
    }
    return true;
}

int32_t ddvm_graphics_draw_text(ddvm_graphics *graphics, int32_t x, int32_t y,
                                const char *text, uint32_t argb,
                                uint32_t scale)
{
    int64_t cursor = x;
    if (!graphics || !graphics->framebuffer || !text || scale == 0u ||
        scale > 8u)
        return x;
    while (*text) {
        if (cursor > INT32_MAX || cursor < INT32_MIN) break;
        if (!ddvm_graphics_draw_char(graphics, (int32_t)cursor, y, *text,
                                     argb, scale))
            break;
        cursor += (int64_t)6u * scale;
        ++text;
    }
    if (cursor > INT32_MAX) return INT32_MAX;
    if (cursor < INT32_MIN) return INT32_MIN;
    return (int32_t)cursor;
}
