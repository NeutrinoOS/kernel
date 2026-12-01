#pragma once

#include <stdint.h>

namespace platform::cache {

// AArch64 memory types are selected by page-table MAIR indices. There is no
// PAT/MTRR-style global setup or physical-range register to program.
inline bool initialize_write_combining() {
    return true;
}

inline bool configure_physical_write_combining(uint64_t, uint64_t) {
    return true;
}

}  // namespace platform::cache
