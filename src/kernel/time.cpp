#include "time.hpp"

#include "platform/wall_clock.hpp"
#include "platform/timer.hpp"
#include "../drivers/log/logging.hpp"

namespace {

constexpr uint64_t kNanosecondsPerSecond = 1000000000ull;

uint32_t g_time_seq = 0;
uint64_t g_unix_seconds = 0;
uint32_t g_nanoseconds = 0;
uint32_t g_tick_hz = 100;
uint32_t g_tick_remainder = 0;
uint32_t g_tick_nanos_floor = 10000000;
uint32_t g_tick_nanos_remainder = 0;
uint64_t g_tick_count = 0;
uint64_t g_uptime_nanoseconds = 0;
bool g_initialized = false;
uint64_t g_tsc_base = 0;
uint64_t g_tsc_frequency_hz = 0;
uint64_t g_last_monotonic_nanoseconds = 0;

bool clock_available() {
    return __atomic_load_n(&g_initialized, __ATOMIC_ACQUIRE);
}

void civil_from_days(int64_t days,
                     uint16_t& year,
                     uint8_t& month,
                     uint8_t& day) {
    days += 719468ll;
    const int64_t era = (days >= 0 ? days : days - 146096ll) / 146097ll;
    const uint32_t doe = static_cast<uint32_t>(days - era * 146097ll);
    const uint32_t yoe =
        (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    int32_t y = static_cast<int32_t>(yoe) + static_cast<int32_t>(era) * 400;
    const uint32_t doy =
        doe - (365u * yoe + yoe / 4u - yoe / 100u);
    const uint32_t mp = (5u * doy + 2u) / 153u;
    const uint32_t d = doy - (153u * mp + 2u) / 5u + 1u;
    const int32_t month_index =
        static_cast<int32_t>(mp) + (mp < 10u ? 3 : -9);
    y += month_index <= 2 ? 1 : 0;

    year = static_cast<uint16_t>(y);
    month = static_cast<uint8_t>(month_index);
    day = static_cast<uint8_t>(d);
}

void begin_write() {
    __atomic_fetch_add(&g_time_seq, 1u, __ATOMIC_RELEASE);
}

void end_write() {
    __atomic_fetch_add(&g_time_seq, 1u, __ATOMIC_RELEASE);
}

}  // namespace

namespace timekeeping {

void init_monotonic(uint32_t tick_frequency_hz) {
    if (tick_frequency_hz == 0) {
        tick_frequency_hz = 100;
    }

    begin_write();
    g_tick_hz = tick_frequency_hz;
    g_tick_remainder = 0;
    g_tick_nanos_floor =
        static_cast<uint32_t>(kNanosecondsPerSecond / tick_frequency_hz);
    g_tick_nanos_remainder =
        static_cast<uint32_t>(kNanosecondsPerSecond % tick_frequency_hz);
    g_tick_count = 0;
    g_uptime_nanoseconds = 0;
    g_tsc_frequency_hz = platform::timer::counter_frequency();
    g_tsc_base =
        g_tsc_frequency_hz != 0 ? platform::timer::counter() : 0;
    g_last_monotonic_nanoseconds = 0;
    end_write();

    if (g_tsc_frequency_hz != 0) {
        log_message(LogLevel::Info,
                    "Time: monotonic counter frequency %llu Hz",
                    static_cast<unsigned long long>(g_tsc_frequency_hz));
    } else {
        log_message(LogLevel::Warn,
                    "Time: counter unavailable, using tick-resolution monotonic clock");
    }
}

bool init_from_rtc(uint32_t tick_frequency_hz) {
    // The monotonic clock drives scheduler deadlines and firmware timeouts,
    // so it must remain available even when the wall-clock RTC is invalid.
    init_monotonic(tick_frequency_hz);

    uint64_t unix_seconds = 0;
    if (!platform::wall_clock::read_unix_seconds(unix_seconds)) {
        log_message(LogLevel::Warn, "Time: platform RTC unavailable");
        return false;
    }

    begin_write();
    g_unix_seconds = unix_seconds;
    g_nanoseconds = 0;
    end_write();
    __atomic_store_n(&g_initialized, true, __ATOMIC_RELEASE);

    log_message(LogLevel::Info,
                "Time: initialized from platform RTC at %llu",
                static_cast<unsigned long long>(unix_seconds));
    return true;
}

void tick() {
    begin_write();
    uint32_t remainder = g_tick_remainder + g_tick_nanos_remainder;
    bool carried = false;
    if (remainder >= g_tick_hz) {
        remainder -= g_tick_hz;
        carried = true;
    }
    if (clock_available()) {
        uint64_t nanoseconds =
            static_cast<uint64_t>(g_nanoseconds) + g_tick_nanos_floor;
        if (carried) {
            ++nanoseconds;
        }
        while (nanoseconds >= kNanosecondsPerSecond) {
            nanoseconds -= kNanosecondsPerSecond;
            ++g_unix_seconds;
        }
        g_nanoseconds = static_cast<uint32_t>(nanoseconds);
    }
    g_tick_remainder = remainder;
    ++g_tick_count;
    g_uptime_nanoseconds += g_tick_nanos_floor;
    if (carried) ++g_uptime_nanoseconds;
    end_write();
}

bool snapshot(NeutrinoWallTime& out_time) {
    if (!clock_available()) {
        return false;
    }

    uint64_t unix_seconds = 0;
    uint32_t nanoseconds = 0;
    for (;;) {
        uint32_t seq_before = __atomic_load_n(&g_time_seq, __ATOMIC_ACQUIRE);
        if ((seq_before & 1u) != 0) {
            continue;
        }
        unix_seconds = __atomic_load_n(&g_unix_seconds, __ATOMIC_RELAXED);
        nanoseconds = __atomic_load_n(&g_nanoseconds, __ATOMIC_RELAXED);
        uint32_t seq_after = __atomic_load_n(&g_time_seq, __ATOMIC_ACQUIRE);
        if (seq_before == seq_after) {
            break;
        }
    }

    const uint64_t seconds_of_day = unix_seconds % 86400ull;
    const int64_t days = static_cast<int64_t>(unix_seconds / 86400ull);

    out_time.unix_seconds = unix_seconds;
    out_time.nanoseconds = nanoseconds;
    civil_from_days(days, out_time.year, out_time.month, out_time.day);
    out_time.hour = static_cast<uint8_t>(seconds_of_day / 3600ull);
    out_time.minute =
        static_cast<uint8_t>((seconds_of_day % 3600ull) / 60ull);
    out_time.second = static_cast<uint8_t>(seconds_of_day % 60ull);
    out_time.weekday =
        static_cast<uint8_t>((days + 4ll + 7ll) % 7ll);
    out_time.reserved[0] = 0;
    out_time.reserved[1] = 0;
    out_time.reserved[2] = 0;
    return true;
}

uint64_t tick_count() {
    uint64_t ticks = 0;
    for (;;) {
        uint32_t seq_before = __atomic_load_n(&g_time_seq, __ATOMIC_ACQUIRE);
        if ((seq_before & 1u) != 0) {
            continue;
        }
        ticks = __atomic_load_n(&g_tick_count, __ATOMIC_RELAXED);
        uint32_t seq_after = __atomic_load_n(&g_time_seq, __ATOMIC_ACQUIRE);
        if (seq_before == seq_after) {
            return ticks;
        }
    }
}

uint64_t nanoseconds_since_boot() {
    uint64_t candidate = 0;
    const uint64_t frequency_hz =
        __atomic_load_n(&g_tsc_frequency_hz, __ATOMIC_ACQUIRE);
    if (frequency_hz != 0) {
        const uint64_t elapsed_cycles =
            platform::timer::counter() -
            __atomic_load_n(&g_tsc_base, __ATOMIC_RELAXED);
        const uint64_t whole_seconds = elapsed_cycles / frequency_hz;
        const uint64_t remaining_cycles = elapsed_cycles % frequency_hz;
        if (whole_seconds <= UINT64_MAX / kNanosecondsPerSecond) {
            candidate = whole_seconds * kNanosecondsPerSecond +
                        (remaining_cycles * kNanosecondsPerSecond) /
                        frequency_hz;
        } else {
            candidate = UINT64_MAX;
        }
    } else {
        candidate =
            __atomic_load_n(&g_uptime_nanoseconds, __ATOMIC_ACQUIRE);
    }

    // The uACPI contract requires a strictly monotonic value. Keep that
    // promise across sub-nanosecond TSC reads, unsynchronized CPUs, and the
    // coarse PIT fallback used when no invariant TSC frequency is available.
    uint64_t previous =
        __atomic_load_n(&g_last_monotonic_nanoseconds, __ATOMIC_RELAXED);
    for (;;) {
        uint64_t next = candidate > previous ? candidate : previous + 1;
        if (previous == UINT64_MAX) return UINT64_MAX;
        if (__atomic_compare_exchange_n(&g_last_monotonic_nanoseconds,
                                        &previous, next, false,
                                        __ATOMIC_SEQ_CST, __ATOMIC_RELAXED)) {
            return next;
        }
    }
}

uint64_t ticks_for_duration_ns(uint64_t duration_ns) {
    if (duration_ns == 0) {
        return 0;
    }

    uint32_t tick_hz = 0;
    for (;;) {
        uint32_t seq_before = __atomic_load_n(&g_time_seq, __ATOMIC_ACQUIRE);
        if ((seq_before & 1u) != 0) {
            continue;
        }
        tick_hz = __atomic_load_n(&g_tick_hz, __ATOMIC_RELAXED);
        uint32_t seq_after = __atomic_load_n(&g_time_seq, __ATOMIC_ACQUIRE);
        if (seq_before == seq_after) {
            break;
        }
    }

    if (tick_hz == 0) {
        return 0;
    }

    uint64_t whole_seconds = duration_ns / kNanosecondsPerSecond;
    uint64_t remainder_ns = duration_ns % kNanosecondsPerSecond;
    if (whole_seconds >
        UINT64_MAX / static_cast<uint64_t>(tick_hz)) {
        return UINT64_MAX;
    }
    uint64_t ticks = whole_seconds * static_cast<uint64_t>(tick_hz);
    if (remainder_ns != 0) {
        ticks += (remainder_ns * static_cast<uint64_t>(tick_hz) +
                  kNanosecondsPerSecond - 1u) /
                 kNanosecondsPerSecond;
    }
    return ticks == 0 ? 1 : ticks;
}

}  // namespace timekeeping
