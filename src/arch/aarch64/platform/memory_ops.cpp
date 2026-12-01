#include "platform/memory_ops.hpp"

namespace platform::memory_ops {

void copy_forward(void* destination, const void* source, size_t bytes) {
    auto* out = static_cast<uint8_t*>(destination);
    const auto* in = static_cast<const uint8_t*>(source);
    for (size_t i = 0; i < bytes; ++i) {
        out[i] = in[i];
    }
}

void copy_backward(void* destination, const void* source, size_t bytes) {
    auto* out = static_cast<uint8_t*>(destination);
    const auto* in = static_cast<const uint8_t*>(source);
    while (bytes != 0) {
        --bytes;
        out[bytes] = in[bytes];
    }
}

void copy_simd_blocks(uint8_t*& destination,
                      const uint8_t*& source,
                      size_t block_count) {
    constexpr size_t kBlockSize = 16;
    const size_t bytes = block_count * kBlockSize;
    copy_forward(destination, source, bytes);
    destination += bytes;
    source += bytes;
}

}  // namespace platform::memory_ops
