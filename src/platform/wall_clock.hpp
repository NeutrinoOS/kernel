#pragma once

#include <stdint.h>

namespace platform::wall_clock {

// Sample the platform RTC as UTC seconds since the Unix epoch at boot.
// Return false when no trustworthy RTC is available; never fabricate a date.
bool read_unix_seconds(uint64_t& unix_seconds);

}  // namespace platform::wall_clock
