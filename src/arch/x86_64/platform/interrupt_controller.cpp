#include "platform/interrupt_controller.hpp"

#include "arch/x86_64/lapic.hpp"

namespace platform::interrupt_controller {

uint32_t current_processor_id() {
    return lapic::id();
}

void initialize(uint64_t direct_map_offset) {
    lapic::init(direct_map_offset);
}

void wake(uint32_t processor_id) {
    lapic::send_ipi(processor_id, lapic::kSchedulerWakeVector);
}

}  // namespace platform::interrupt_controller
