#pragma once

#include <stdint.h>

namespace cpu {

// TPIDR_EL0 is the userspace thread-pointer register. EL0 may read it, while
// the kernel owns writes during a task switch.
inline uint64_t read_fs_base() {
    uint64_t value = 0;
    asm volatile("mrs %0, tpidr_el0" : "=r"(value));
    return value;
}

inline void write_fs_base(uint64_t value) {
    asm volatile("msr tpidr_el0, %0" : : "r"(value) : "memory");
}

}  // namespace cpu
