#pragma once

#include <stdint.h>

// Architecture-neutral local interrupt-controller operations. Processor IDs
// are opaque hardware routing IDs; the OS core must not interpret them.
namespace platform::interrupt_controller {

uint32_t current_processor_id();
void initialize(uint64_t direct_map_offset);
void wake(uint32_t processor_id);

}  // namespace platform::interrupt_controller
