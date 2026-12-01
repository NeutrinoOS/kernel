#pragma once

#include "arch/x86_64/gdt.hpp"
#include "arch/x86_64/tss.hpp"

namespace platform::segments {

inline void set_kernel_stack(uint64_t stack_top) {
    set_rsp0(stack_top);
}

}  // namespace platform::segments
