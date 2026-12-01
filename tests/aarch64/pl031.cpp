// Host checks for MMIO identity/enable validation without an ARM CPU.
#include <assert.h>
#include "platform/wall_clock.hpp"
#include "drivers/device.hpp"

namespace {
uint32_t registers[4096 / sizeof(uint32_t)]{};
bool mapped = true;
}
namespace driver {
volatile void* map_mmio(uint64_t physical, size_t length) {
    assert(physical == 0x09010000 && length == 4096);
    return mapped ? registers : nullptr;
}
uint32_t read_mmio32(const volatile void* address) {
    return *static_cast<const volatile uint32_t*>(address);
}
}
int main() {
    uint64_t result = 123;
    assert(!platform::wall_clock::read_unix_seconds(result));
    constexpr uint8_t id[] = {0x31, 0x10, 0x14, 0, 0x0d, 0xf0, 0x05, 0xb1};
    for (size_t i = 0; i < sizeof(id); ++i) registers[(0xfe0 + i * 4) / 4] = id[i];
    assert(!platform::wall_clock::read_unix_seconds(result)); // Disabled clock.
    registers[0x0c / 4] = 1;
    registers[0] = 1709251198;
    assert(platform::wall_clock::read_unix_seconds(result) && result == registers[0]);
    registers[0] = 0;
    assert(platform::wall_clock::read_unix_seconds(result) && result == 0);
    registers[0xfe0 / 4] = 0x11;
    assert(!platform::wall_clock::read_unix_seconds(result)); // Different device.
    mapped = false;
    assert(!platform::wall_clock::read_unix_seconds(result));
}
