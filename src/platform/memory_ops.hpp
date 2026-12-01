#pragma once

#include <stddef.h>
#include <stdint.h>

namespace platform::memory_ops {

void copy_forward(void* destination, const void* source, size_t bytes);
void copy_backward(void* destination, const void* source, size_t bytes);
void copy_simd_blocks(uint8_t*& destination,
                      const uint8_t*& source,
                      size_t block_count);

}  // namespace platform::memory_ops
