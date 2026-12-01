#pragma once

#include <stddef.h>
#include <stdint.h>

struct Framebuffer {
    uint8_t* base;
    size_t width;
    size_t height;
    size_t pitch;
    uint16_t bpp;
    uint8_t memory_model;
    uint8_t red_mask_size;
    uint8_t red_mask_shift;
    uint8_t green_mask_size;
    uint8_t green_mask_shift;
    uint8_t blue_mask_size;
    uint8_t blue_mask_shift;
};
