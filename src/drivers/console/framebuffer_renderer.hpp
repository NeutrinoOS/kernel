#pragma once

#include <stddef.h>
#include <stdint.h>

#include "drivers/console/framebuffer.hpp"

namespace framebuffer_renderer {

struct BitmapFont {
    const uint8_t* data;
    uint16_t width;
    uint16_t height;
    uint16_t glyph_count;
    uint16_t bytes_per_row;
    bool msb_first;
};

size_t bytes_per_pixel(const Framebuffer& framebuffer);
bool valid(const Framebuffer& framebuffer);
uint64_t pack_color(const Framebuffer& framebuffer, uint32_t argb);
void fill_rect(Framebuffer& framebuffer,
               size_t x,
               size_t y,
               size_t width,
               size_t height,
               uint32_t color);
bool draw_glyph(Framebuffer& framebuffer,
                const BitmapFont& font,
                uint16_t glyph,
                size_t x,
                size_t y,
                uint32_t scale,
                uint32_t foreground,
                uint32_t background);

}  // namespace framebuffer_renderer
