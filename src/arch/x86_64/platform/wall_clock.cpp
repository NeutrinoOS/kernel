#include "platform/wall_clock.hpp"
#include "platform/io.hpp"
#include <uacpi/acpi.h>
#include <uacpi/tables.h>

namespace {
constexpr uint16_t kCmosAddressPort = 0x70;
constexpr uint16_t kCmosDataPort = 0x71;
constexpr uint8_t kRegisterSeconds = 0x00;
constexpr uint8_t kRegisterMinutes = 0x02;
constexpr uint8_t kRegisterHours = 0x04;
constexpr uint8_t kRegisterWeekday = 0x06;
constexpr uint8_t kRegisterDay = 0x07;
constexpr uint8_t kRegisterMonth = 0x08;
constexpr uint8_t kRegisterYear = 0x09;
constexpr uint8_t kRegisterStatusA = 0x0A;
constexpr uint8_t kRegisterStatusB = 0x0B;
struct RtcSample {
    uint8_t second;
    uint8_t minute;
    uint8_t hour;
    uint8_t weekday;
    uint8_t day;
    uint8_t month;
    uint8_t year;
    uint8_t century;
    uint8_t status_b;
};

uint8_t rtc_century_register() {
    acpi_fadt* fadt = nullptr;
    if (uacpi_table_fadt(&fadt) == UACPI_STATUS_OK && fadt != nullptr) {
        return fadt->century;
    }
    return 0;
}

uint8_t read_cmos(uint8_t reg) {
    platform::io::write8(kCmosAddressPort,
                         static_cast<uint8_t>(0x80u | reg));
    platform::io::wait();
    return platform::io::read8(kCmosDataPort);
}

bool update_in_progress() {
    return (read_cmos(kRegisterStatusA) & 0x80u) != 0;
}

void wait_for_rtc_update() {
    for (uint32_t spin = 0; spin < 100000u; ++spin) {
        if (!update_in_progress()) {
            return;
        }
    }
}

RtcSample read_rtc_sample(uint8_t century_register) {
    RtcSample sample{};
    sample.second = read_cmos(kRegisterSeconds);
    sample.minute = read_cmos(kRegisterMinutes);
    sample.hour = read_cmos(kRegisterHours);
    sample.weekday = read_cmos(kRegisterWeekday);
    sample.day = read_cmos(kRegisterDay);
    sample.month = read_cmos(kRegisterMonth);
    sample.year = read_cmos(kRegisterYear);
    sample.century = century_register != 0 ? read_cmos(century_register) : 0;
    sample.status_b = read_cmos(kRegisterStatusB);
    return sample;
}

bool samples_match(const RtcSample& lhs, const RtcSample& rhs) {
    return lhs.second == rhs.second &&
           lhs.minute == rhs.minute &&
           lhs.hour == rhs.hour &&
           lhs.weekday == rhs.weekday &&
           lhs.day == rhs.day &&
           lhs.month == rhs.month &&
           lhs.year == rhs.year &&
           lhs.century == rhs.century &&
           lhs.status_b == rhs.status_b;
}

uint8_t bcd_to_binary(uint8_t value) {
    return static_cast<uint8_t>(((value >> 4) & 0x0Fu) * 10u + (value & 0x0Fu));
}

bool normalize_sample(RtcSample& sample) {
    bool binary_mode = (sample.status_b & 0x04u) != 0;
    bool hour_24_mode = (sample.status_b & 0x02u) != 0;
    bool pm = (sample.hour & 0x80u) != 0;

    uint8_t hour = static_cast<uint8_t>(sample.hour & 0x7Fu);
    if (!binary_mode) {
        sample.second = bcd_to_binary(sample.second);
        sample.minute = bcd_to_binary(sample.minute);
        hour = bcd_to_binary(hour);
        sample.day = bcd_to_binary(sample.day);
        sample.month = bcd_to_binary(sample.month);
        sample.year = bcd_to_binary(sample.year);
        sample.century = sample.century != 0 ? bcd_to_binary(sample.century) : 0;
    }

    if (!hour_24_mode) {
        if (pm) {
            if (hour < 12) {
                hour = static_cast<uint8_t>(hour + 12);
            }
        } else if (hour == 12) {
            hour = 0;
        }
    }

    sample.hour = hour;

    if (sample.second > 59 || sample.minute > 59 || sample.hour > 23 ||
        sample.day == 0 || sample.day > 31 || sample.month == 0 ||
        sample.month > 12) {
        return false;
    }
    return true;
}

int64_t days_from_civil(int32_t year, uint32_t month, uint32_t day) {
    year -= month <= 2 ? 1 : 0;
    const int32_t era = (year >= 0 ? year : year - 399) / 400;
    const uint32_t yoe = static_cast<uint32_t>(year - era * 400);
    const int32_t month_index =
        static_cast<int32_t>(month) + (month > 2 ? -3 : 9);
    const uint32_t doy =
        (153u * static_cast<uint32_t>(month_index) + 2u) / 5u +
        day - 1u;
    const uint32_t doe =
        yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return static_cast<int64_t>(era) * 146097ll +
           static_cast<int64_t>(doe) - 719468ll;
}

bool sample_to_unix_seconds(const RtcSample& sample, uint64_t& unix_seconds) {
    int32_t full_year = 0;
    if (sample.century != 0) {
        full_year = static_cast<int32_t>(sample.century) * 100 +
                    static_cast<int32_t>(sample.year);
    } else {
        full_year = sample.year >= 70 ? 1900 + static_cast<int32_t>(sample.year)
                                      : 2000 + static_cast<int32_t>(sample.year);
    }

    const int64_t days =
        days_from_civil(full_year, sample.month, sample.day);
    if (days < 0) {
        return false;
    }

    unix_seconds = static_cast<uint64_t>(days) * 86400ull +
                   static_cast<uint64_t>(sample.hour) * 3600ull +
                   static_cast<uint64_t>(sample.minute) * 60ull +
                   static_cast<uint64_t>(sample.second);
    return true;
}

bool read_rtc_unix_time(uint64_t& unix_seconds) {
    uint8_t century_register = rtc_century_register();
    for (uint32_t attempt = 0; attempt < 8u; ++attempt) {
        wait_for_rtc_update();
        RtcSample first = read_rtc_sample(century_register);
        wait_for_rtc_update();
        RtcSample second = read_rtc_sample(century_register);
        if (!samples_match(first, second)) {
            continue;
        }
        if (!normalize_sample(second)) {
            return false;
        }
        return sample_to_unix_seconds(second, unix_seconds);
    }
    return false;
}

}  // namespace

namespace platform::wall_clock {
bool read_unix_seconds(uint64_t& unix_seconds) {
    return read_rtc_unix_time(unix_seconds);
}
}  // namespace platform::wall_clock
