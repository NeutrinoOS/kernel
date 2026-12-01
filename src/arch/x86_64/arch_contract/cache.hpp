#pragma once

#include "arch/x86_64/mtrr.hpp"
#include "arch/x86_64/pat.hpp"

namespace platform::cache {

inline bool initialize_write_combining() {
    return cpu::configure_pat_write_combining();
}

inline bool configure_physical_write_combining(uint64_t base,
                                                uint64_t length) {
    return cpu::configure_write_combining(base, length);
}

}  // namespace platform::cache
