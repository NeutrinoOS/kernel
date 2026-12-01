#include "platform/timer.hpp"

#include "platform/cpu.hpp"
#include "platform/io.hpp"
#include "drivers/timer/pit.hpp"

namespace {

constexpr uint32_t kPitInputFrequency = 1193182u;
constexpr uint16_t kPitCalibrationCount = 0xFFFFu;
constexpr uint16_t kPitChannel2Port = 0x42;
constexpr uint16_t kPitCommandPort = 0x43;
constexpr uint16_t kPitSpeakerPort = 0x61;

struct CpuidResult {
    uint32_t eax;
    uint32_t ebx;
    uint32_t ecx;
    uint32_t edx;
};

CpuidResult cpuid(uint32_t leaf) {
    CpuidResult result{};
    asm volatile("cpuid"
                 : "=a"(result.eax), "=b"(result.ebx),
                   "=c"(result.ecx), "=d"(result.edx)
                 : "a"(leaf), "c"(0));
    return result;
}

uint64_t read_tsc() {
    uint32_t low = 0;
    uint32_t high = 0;
    asm volatile("lfence\n"
                 "rdtsc"
                 : "=a"(low), "=d"(high)
                 :
                 : "memory");
    return (static_cast<uint64_t>(high) << 32) | low;
}

uint64_t calibrate_with_pit() {
    const uint8_t original_speaker = platform::io::read8(kPitSpeakerPort);
    platform::io::write8(
        kPitSpeakerPort, static_cast<uint8_t>(original_speaker & ~0x03u));
    platform::io::write8(kPitCommandPort, 0xB0u);
    platform::io::write8(
        kPitChannel2Port, static_cast<uint8_t>(kPitCalibrationCount & 0xFFu));
    platform::io::write8(
        kPitChannel2Port, static_cast<uint8_t>(kPitCalibrationCount >> 8));

    const uint64_t start = read_tsc();
    platform::io::write8(
        kPitSpeakerPort,
        static_cast<uint8_t>((original_speaker & ~0x02u) | 0x01u));

    bool elapsed = false;
    for (uint32_t spin = 0; spin < 10000000u; ++spin) {
        if ((platform::io::read8(kPitSpeakerPort) & 0x20u) != 0) {
            elapsed = true;
            break;
        }
        platform::cpu::relax();
    }
    const uint64_t end = read_tsc();
    platform::io::write8(kPitSpeakerPort, original_speaker);
    if (!elapsed || end <= start) {
        return 0;
    }
    return ((end - start) * kPitInputFrequency +
            kPitCalibrationCount / 2u) /
           kPitCalibrationCount;
}

}  // namespace

namespace platform::timer {

bool start_periodic(uint32_t frequency_hz) {
    pit::init(frequency_hz);
    return true;
}

void acknowledge_tick() {}

uint64_t counter() {
    return read_tsc();
}

uint64_t counter_frequency() {
    constexpr uint64_t kMaximumPlausibleFrequency = 10000000000ull;
    const CpuidResult max_basic = cpuid(0);
    if (max_basic.eax < 1u || (cpuid(1u).edx & (1u << 4)) == 0) {
        return 0;
    }
    if (max_basic.eax >= 0x15u) {
        const CpuidResult ratio = cpuid(0x15u);
        if (ratio.eax != 0 && ratio.ebx != 0 && ratio.ecx != 0) {
            const uint64_t frequency =
                (static_cast<uint64_t>(ratio.ecx) * ratio.ebx) / ratio.eax;
            if (frequency <= kMaximumPlausibleFrequency) {
                return frequency;
            }
        }
    }
    if (max_basic.eax >= 0x16u) {
        const uint64_t frequency =
            static_cast<uint64_t>(cpuid(0x16u).eax & 0xFFFFu) * 1000000ull;
        if (frequency != 0 && frequency <= kMaximumPlausibleFrequency) {
            return frequency;
        }
    }
    const uint64_t calibrated = calibrate_with_pit();
    return calibrated <= kMaximumPlausibleFrequency ? calibrated : 0;
}

}  // namespace platform::timer
