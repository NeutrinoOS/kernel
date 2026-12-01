#pragma once

#include <stdint.h>

namespace platform::segments {

// Records the exception stack to install before returning to EL0.
void set_kernel_stack(uint64_t stack_top);

}  // namespace platform::segments
