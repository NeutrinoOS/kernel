// Host checks for the core's RTC-independent behavior and calendar conversion.
#include <assert.h>
#include "kernel/time.hpp"
#include "drivers/log/logging.hpp"

namespace {
bool rtc_available = false;
uint64_t rtc_seconds = 1709251198; // 2024-02-29 23:59:58 UTC.
uint64_t counter = 0;
unsigned messages = 0;
}
void log_message(LogLevel, const char*, ...) { ++messages; }
namespace platform::timer {
uint64_t counter_frequency() { return 1000000000; }
uint64_t counter() { return ::counter; }
}
namespace platform::wall_clock {
bool read_unix_seconds(uint64_t& result) {
    if (!rtc_available) return false;
    result = rtc_seconds;
    return true;
}
}
int main() {
    NeutrinoWallTime wall{};
    assert(!timekeeping::init_from_rtc(1000));
    unsigned boot_messages = messages;
    for (unsigned i = 0; i < 4096; ++i) assert(!timekeeping::snapshot(wall));
    assert(messages == boot_messages); // Unavailable clocks must not flood logs.
    counter = 1000000;
    assert(timekeeping::nanoseconds_since_boot() >= counter);

    rtc_available = true;
    assert(timekeeping::init_from_rtc(1000));
    assert(timekeeping::snapshot(wall));
    assert(wall.year == 2024 && wall.month == 2 && wall.day == 29);
    assert(wall.hour == 23 && wall.minute == 59 && wall.second == 58);
    for (unsigned i = 0; i < 2000; ++i) timekeeping::tick();
    assert(timekeeping::snapshot(wall));
    assert(wall.unix_seconds == rtc_seconds + 2 && wall.nanoseconds == 0);
    assert(wall.year == 2024 && wall.month == 3 && wall.day == 1);
    assert(wall.hour == 0 && wall.minute == 0 && wall.second == 0 && wall.weekday == 5);

    rtc_seconds = 0; // The Unix epoch is valid when provided by a real RTC.
    assert(timekeeping::init_from_rtc(3));
    for (unsigned i = 0; i < 3; ++i) timekeeping::tick();
    assert(timekeeping::snapshot(wall));
    assert(wall.unix_seconds == 1 && wall.nanoseconds == 0);
    assert(wall.year == 1970 && wall.month == 1 && wall.day == 1);
}
