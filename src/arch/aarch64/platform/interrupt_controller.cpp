#include "platform/interrupt_controller.hpp"

#include "arch/aarch64/gic.hpp"

namespace platform::interrupt_controller {

uint32_t current_processor_id() {
    uint64_t mpidr = 0;
    asm volatile("mrs %0, mpidr_el1" : "=r"(mpidr));
    return static_cast<uint32_t>(mpidr & 0x00ffffffu) |
           static_cast<uint32_t>((mpidr >> 8) & 0xff000000u);
}

void initialize(uint64_t direct_map_offset) {
    (void)aarch64::gic::initialize(direct_map_offset);
}

void wake(uint32_t processor_id) {
    constexpr uint8_t kSchedulerWakeSgi = 1;
    aarch64::gic::send_sgi(processor_id, kSchedulerWakeSgi);
}

}  // namespace platform::interrupt_controller
