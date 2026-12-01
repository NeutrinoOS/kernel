#pragma once

#include <stdint.h>

namespace platform::timer {

// Configure the scheduler tick after the local interrupt controller is ready.
bool start_periodic(uint32_t frequency_hz);
// Rearm/acknowledge the architecture timer before scheduling from its IRQ.
void acknowledge_tick();

// Returns a monotonically increasing architecture counter.
uint64_t counter();
// Returns its frequency in hertz, or zero when unavailable.
uint64_t counter_frequency();

}  // namespace platform::timer
