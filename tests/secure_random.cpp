// A missing/exhausted CPU source must never fall back to opaque-ID randomness.
#include <assert.h>
#include "kernel/random.hpp"

namespace {
bool available = false;
unsigned failures = 0;
unsigned calls = 0;
}
namespace platform::cpu { void relax() {} }
namespace platform::timer { uint64_t counter() { return 123; } }
namespace platform::entropy {
bool secure_available() { return available; }
bool random64(uint64_t& result) {
    ++calls;
    if (failures) { --failures; return false; }
    result = 0x0706050403020100ull;
    return true;
}
bool random32(uint32_t& result) { result = 42; return true; }
}
int main() {
    uint8_t buffer[11];
    for (auto& byte : buffer) byte = 0xcc;
    assert(!kernel_random::secure_fill(buffer, sizeof(buffer)));
    assert(calls == 0);
    for (auto byte : buffer) assert(byte == 0xcc);
    assert(kernel_random::opaque_id() != 0); // Its fallback is separate.
    assert(kernel_random::secure_fill(nullptr, 0));
    assert(!kernel_random::secure_fill(nullptr, 1));
    available = true;
    failures = 16;
    assert(!kernel_random::secure_fill(buffer, sizeof(buffer)));
    for (auto byte : buffer) assert(byte == 0xcc);
    failures = 2; // Recover from a transient failure, including a partial word.
    assert(kernel_random::secure_fill(buffer, sizeof(buffer)));
    for (unsigned i = 0; i < sizeof(buffer); ++i) assert(buffer[i] == i % 8);
}
