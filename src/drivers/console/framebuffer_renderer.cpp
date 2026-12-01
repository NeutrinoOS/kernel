#include "drivers/console/framebuffer_renderer.hpp"

namespace {

constexpr uint8_t kMemoryModelRgb = 1;

uint32_t scale_component(uint8_t value, uint8_t bits) {
    if (bits == 0) {
        return 0;
    }
    if (bits >= 8) {
        return static_cast<uint32_t>(value) << (bits - 8);
    }
    const uint32_t maximum = (1u << bits) - 1u;
    return (static_cast<uint32_t>(value) * maximum + 127u) / 255u;
}

void store_pixel(uint8_t* destination,
                 size_t bytes_per_pixel,
                 uint64_t color) {
    for (size_t index = 0; index < bytes_per_pixel; ++index) {
        destination[index] =
            static_cast<uint8_t>((color >> (index * 8)) & 0xffu);
    }
}

void fill_span(uint8_t* destination,
               size_t pixel_count,
               size_t bytes_per_pixel,
               uint64_t color) {
    if (destination == nullptr || pixel_count == 0 || bytes_per_pixel == 0) {
        return;
    }
    store_pixel(destination, bytes_per_pixel, color);
    const size_t total_bytes = pixel_count * bytes_per_pixel;
    size_t filled = bytes_per_pixel;
    while (filled < total_bytes) {
        size_t copy = filled;
        if (copy > total_bytes - filled) {
            copy = total_bytes - filled;
        }
        for (size_t index = 0; index < copy; ++index) {
            destination[filled + index] = destination[index];
        }
        filled += copy;
    }
}

bool font_pixel(const framebuffer_renderer::BitmapFont& font,
                uint16_t glyph,
                size_t x,
                size_t y) {
    if (font.data == nullptr || glyph >= font.glyph_count ||
        x >= font.width || y >= font.height || font.bytes_per_row == 0) {
        return false;
    }
    const size_t glyph_bytes =
        static_cast<size_t>(font.height) * font.bytes_per_row;
    const size_t offset = static_cast<size_t>(glyph) * glyph_bytes +
                          y * font.bytes_per_row + x / 8;
    size_t bit = x % 8;
    if (font.msb_first) {
        bit = 7 - bit;
    }
    return (font.data[offset] & (1u << bit)) != 0;
}

}  // namespace

namespace framebuffer_renderer {

size_t bytes_per_pixel(const Framebuffer& framebuffer) {
    return framebuffer.bpp == 0
               ? 0
               : static_cast<size_t>((framebuffer.bpp + 7) / 8);
}

bool valid(const Framebuffer& framebuffer) {
    const size_t pixel_bytes = bytes_per_pixel(framebuffer);
    if (framebuffer.base == nullptr || framebuffer.width == 0 ||
        framebuffer.height == 0 || pixel_bytes == 0 || pixel_bytes > 8 ||
        framebuffer.width > static_cast<size_t>(-1) / pixel_bytes ||
        framebuffer.pitch < framebuffer.width * pixel_bytes ||
        framebuffer.height > static_cast<size_t>(-1) / framebuffer.pitch) {
        return false;
    }
    if (framebuffer.memory_model != kMemoryModelRgb) {
        return true;
    }
    const size_t storage_bits = pixel_bytes * 8;
    return framebuffer.red_mask_size <= 32 &&
           framebuffer.green_mask_size <= 32 &&
           framebuffer.blue_mask_size <= 32 &&
           framebuffer.red_mask_shift < storage_bits &&
           framebuffer.green_mask_shift < storage_bits &&
           framebuffer.blue_mask_shift < storage_bits &&
           static_cast<size_t>(framebuffer.red_mask_shift) +
                   framebuffer.red_mask_size <= storage_bits &&
           static_cast<size_t>(framebuffer.green_mask_shift) +
                   framebuffer.green_mask_size <= storage_bits &&
           static_cast<size_t>(framebuffer.blue_mask_shift) +
                   framebuffer.blue_mask_size <= storage_bits;
}

uint64_t pack_color(const Framebuffer& framebuffer, uint32_t argb) {
    if (!valid(framebuffer)) {
        return 0;
    }
    if (framebuffer.memory_model != kMemoryModelRgb) {
        return argb;
    }

    const uint8_t red = static_cast<uint8_t>((argb >> 16) & 0xff);
    const uint8_t green = static_cast<uint8_t>((argb >> 8) & 0xff);
    const uint8_t blue = static_cast<uint8_t>(argb & 0xff);
    return (static_cast<uint64_t>(
                scale_component(red, framebuffer.red_mask_size))
            << framebuffer.red_mask_shift) |
           (static_cast<uint64_t>(
                scale_component(green, framebuffer.green_mask_size))
            << framebuffer.green_mask_shift) |
           (static_cast<uint64_t>(
                scale_component(blue, framebuffer.blue_mask_size))
            << framebuffer.blue_mask_shift);
}

void fill_rect(Framebuffer& framebuffer,
               size_t x,
               size_t y,
               size_t width,
               size_t height,
               uint32_t color) {
    if (!valid(framebuffer) || width == 0 || height == 0 ||
        x >= framebuffer.width || y >= framebuffer.height) {
        return;
    }

    if (width > framebuffer.width - x) {
        width = framebuffer.width - x;
    }
    if (height > framebuffer.height - y) {
        height = framebuffer.height - y;
    }

    const size_t pixel_bytes = bytes_per_pixel(framebuffer);
    const uint64_t packed = pack_color(framebuffer, color);
    for (size_t row = 0; row < height; ++row) {
        uint8_t* destination = framebuffer.base +
                               (y + row) * framebuffer.pitch +
                               x * pixel_bytes;
        fill_span(destination, width, pixel_bytes, packed);
    }
}

bool draw_glyph(Framebuffer& framebuffer,
                const BitmapFont& font,
                uint16_t glyph,
                size_t x,
                size_t y,
                uint32_t scale,
                uint32_t foreground,
                uint32_t background) {
    if (!valid(framebuffer) || font.data == nullptr || scale == 0 ||
        glyph >= font.glyph_count || font.width == 0 || font.height == 0 ||
        font.bytes_per_row != (font.width + 7u) / 8u ||
        x >= framebuffer.width || y >= framebuffer.height) {
        return false;
    }

    const size_t pixel_bytes = bytes_per_pixel(framebuffer);
    const uint64_t packed_foreground = pack_color(framebuffer, foreground);
    const uint64_t packed_background = pack_color(framebuffer, background);
    for (size_t row = 0; row < font.height; ++row) {
        for (uint32_t vertical = 0; vertical < scale; ++vertical) {
            const size_t py = y + row * scale + vertical;
            if (py >= framebuffer.height) {
                break;
            }
            for (size_t column = 0; column < font.width; ++column) {
                const uint64_t color = font_pixel(font, glyph, column, row)
                                           ? packed_foreground
                                           : packed_background;
                for (uint32_t horizontal = 0; horizontal < scale;
                     ++horizontal) {
                    const size_t px = x + column * scale + horizontal;
                    if (px >= framebuffer.width) {
                        break;
                    }
                    store_pixel(framebuffer.base + py * framebuffer.pitch +
                                    px * pixel_bytes,
                                pixel_bytes,
                                color);
                }
            }
        }
    }
    return true;
}

}  // namespace framebuffer_renderer
