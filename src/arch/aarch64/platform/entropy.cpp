#include "platform/entropy.hpp"

#include "platform/features.hpp"

namespace {

bool read_rndr(uint64_t& value) {
    uint32_t success = 0;
    // Use the architectural encoding so the bootstrap toolchain does not
    // need to be globally raised from its ARMv8-A baseline just because RNDR
    // is detected and used conditionally at runtime.
    asm volatile("mrs %0, s3_3_c2_c4_0\ncset %w1, ne"
                 : "=r"(value), "=r"(success)
                 :
                 : "cc");
    return success != 0;
}

}  // namespace

namespace platform::entropy {

bool secure_available() {
    return cpu::feature_state().rng;
}

bool random32(uint32_t& value) {
    uint64_t wide = 0;
    if (!random64(wide)) {
        return false;
    }
    value = static_cast<uint32_t>(wide);
    return true;
}

bool random64(uint64_t& value) {
    if (!secure_available()) {
        return false;
    }

    // The architecture permits transient failure and recommends retrying.
    // A bounded loop keeps callers from hanging if the entropy source stays
    // unavailable.
    for (unsigned int attempt = 0; attempt < 10; ++attempt) {
        if (read_rndr(value)) {
            return true;
        }
    }
    return false;
}

}  // namespace platform::entropy
