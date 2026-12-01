#include "platform/memory_ops.hpp"

namespace platform::memory_ops {

void copy_forward(void* destination, const void* source, size_t bytes) {
    asm volatile("cld\n\trep movsb"
                 : "+D"(destination), "+S"(source), "+c"(bytes)
                 :
                 : "memory");
}

void copy_backward(void* destination, const void* source, size_t bytes) {
    auto* out = static_cast<uint8_t*>(destination) + bytes - 1;
    auto* in = static_cast<const uint8_t*>(source) + bytes - 1;
    asm volatile("std\n\trep movsb\n\tcld"
                 : "+D"(out), "+S"(in), "+c"(bytes)
                 :
                 : "memory");
}

void copy_simd_blocks(uint8_t*& destination,
                      const uint8_t*& source,
                      size_t block_count) {
    asm volatile(
        "1:\n"
        "movdqu 0(%[src]), %%xmm0\n"
        "movdqu 16(%[src]), %%xmm1\n"
        "movdqu 32(%[src]), %%xmm2\n"
        "movdqu 48(%[src]), %%xmm3\n"
        "movdqu %%xmm0, 0(%[dst])\n"
        "movdqu %%xmm1, 16(%[dst])\n"
        "movdqu %%xmm2, 32(%[dst])\n"
        "movdqu %%xmm3, 48(%[dst])\n"
        "add $64, %[src]\n"
        "add $64, %[dst]\n"
        "dec %[count]\n"
        "jnz 1b\n"
        : [dst] "+r"(destination), [src] "+r"(source),
          [count] "+r"(block_count)
        :
        : "memory");
}

}  // namespace platform::memory_ops
