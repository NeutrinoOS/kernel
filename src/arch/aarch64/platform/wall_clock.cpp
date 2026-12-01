#include "platform/wall_clock.hpp"
#include "drivers/device.hpp"

namespace platform::wall_clock {

bool read_unix_seconds(uint64_t& unix_seconds) {
    // Current AArch64 platform is QEMU virt, as with its PL011 and GIC maps.
    // QEMU hw/arm/virt.c places PL031 here; its RTCDR contains Unix seconds.
    // https://github.com/qemu/qemu/blob/master/hw/rtc/pl031.c
    constexpr uint64_t kRtcPhysical = 0x09010000;
    auto* registers = static_cast<volatile uint8_t*>(driver::map_mmio(kRtcPhysical, 4096));
    if (registers == nullptr) return false;
    auto read = [registers](size_t offset) {
        return driver::read_mmio32(registers + offset);
    };
    // Verify the PrimeCell peripheral and cell IDs before trusting its counter.
    // The upper PID2 nibble is the hardware revision and may vary.
    constexpr uint8_t identity[] = {0x31, 0x10, 0x04, 0x00, 0x0d, 0xf0, 0x05, 0xb1};
    for (size_t index = 0; index < sizeof(identity); ++index) {
        const uint32_t mask = index == 2 ? 0x0f : 0xff;
        if ((read(0xfe0 + index * 4) & mask) != identity[index]) return false;
    }
    if ((read(0x0c) & 1u) == 0) return false;
    unix_seconds = read(0x00);
    return true;
}

}  // namespace platform::wall_clock
