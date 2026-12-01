#include "platform/entropy.hpp"

namespace {

bool rdrand_supported() {
    uint32_t eax = 1;
    uint32_t ebx = 0;
    uint32_t ecx = 0;
    uint32_t edx = 0;
    asm volatile("cpuid"
                 : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx));
    return (ecx & (1u << 30)) != 0;
}

}  // namespace

namespace platform::entropy {

bool secure_available() {
    return rdrand_supported();
}

bool random32(uint32_t& value) {
    unsigned char ok = 0;
    asm volatile("rdrand %0; setc %1" : "=r"(value), "=qm"(ok));
    return ok != 0;
}

bool random64(uint64_t& value) {
    unsigned char ok = 0;
    asm volatile("rdrand %0; setc %1" : "=r"(value), "=qm"(ok));
    return ok != 0;
}

}  // namespace platform::entropy
