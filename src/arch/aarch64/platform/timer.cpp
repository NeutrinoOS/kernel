#include "platform/timer.hpp"

#include "arch/aarch64/gic.hpp"

namespace {
uint64_t g_tick_interval = 0;
}


namespace platform::timer {

void acknowledge_tick() {
    const uint64_t interval = __atomic_load_n(&g_tick_interval, __ATOMIC_RELAXED);
    if (interval == 0) return;
    const uint64_t deadline = counter() + interval;
    asm volatile("msr cntv_cval_el0, %0\nisb" : : "r"(deadline) : "memory");
}

bool start_periodic(uint32_t frequency_hz) {
    const uint64_t frequency = counter_frequency();
    if (frequency_hz == 0 || frequency < frequency_hz) return false;
    if (!aarch64::gic::enable_private_interrupt(
            aarch64::gic::kVirtualTimerInterrupt, 0x80)) return false;
    __atomic_store_n(&g_tick_interval, frequency / frequency_hz, __ATOMIC_RELAXED);
    acknowledge_tick();
    constexpr uint64_t enable = 1;
    asm volatile("msr cntv_ctl_el0, %0\nisb" : : "r"(enable) : "memory");
    return true;
}

uint64_t counter() {
    uint64_t value = 0;
    asm volatile("isb\nmrs %0, cntvct_el0" : "=r"(value));
    return value;
}

uint64_t counter_frequency() {
    uint64_t value = 0;
    asm volatile("mrs %0, cntfrq_el0" : "=r"(value));
    return value;
}

}  // namespace platform::timer
