#include "platform/segments.hpp"

#include "platform/percpu.hpp"

namespace platform::segments {

void set_kernel_stack(uint64_t stack_top) {
    percpu::Cpu* cpu = percpu::current_cpu();
    if (cpu != nullptr) {
        cpu->kernel_stack_top = stack_top;
    }
}

}  // namespace platform::segments
