#pragma once

#include <stdint.h>

namespace aarch64::gic {

constexpr uint32_t kSchedulerWakeInterrupt = 1;
constexpr uint32_t kVirtualTimerInterrupt = 27;
constexpr uint32_t kSpuriousInterrupt = 1023;

// Initialize the GICv3 distributor, the boot CPU redistributor, and the EL1
// system-register CPU interface used by QEMU's virt platform.
bool initialize(uint64_t mmio_offset = 0);
// Initialize only the calling CPU; the distributor must already be enabled.
bool initialize_cpu();
bool enable_private_interrupt(uint32_t interrupt_id, uint8_t priority = 0x80);
uint32_t acknowledge();
void end_interrupt(uint32_t interrupt_id);
void send_sgi(uint32_t processor_id, uint8_t interrupt_id);

}  // namespace aarch64::gic
