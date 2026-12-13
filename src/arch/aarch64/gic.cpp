#include "gic.hpp"

#include <stddef.h>
#include <stdint.h>

namespace {

constexpr uintptr_t kDistributorPhysical = 0x08000000;
constexpr uintptr_t kRedistributorPhysical = 0x080a0000;
constexpr uintptr_t kRedistributorSgiOffset = 0x10000;

constexpr size_t kGicdControl = 0x0000;
constexpr size_t kGicrControl = 0x0000;
constexpr size_t kGicrTyper = 0x0008;
constexpr size_t kGicrWaker = 0x0014;
constexpr size_t kGicrGroup0 = kRedistributorSgiOffset + 0x0080;
constexpr size_t kGicrEnableSet0 = kRedistributorSgiOffset + 0x0100;
constexpr size_t kGicrEnableClear0 = kRedistributorSgiOffset + 0x0180;
constexpr size_t kGicrPriority = kRedistributorSgiOffset + 0x0400;
constexpr size_t kGicrConfig1 = kRedistributorSgiOffset + 0x0c04;

constexpr uint32_t kGicdEnableGroup1Nonsecure = 1u << 1;
constexpr uint32_t kGicdAffinityRoutingNonsecure = 1u << 4;
constexpr uint32_t kGicdRegisterWritePending = 1u << 31;
constexpr uint32_t kGicrProcessorSleep = 1u << 1;
constexpr uint32_t kGicrChildrenAsleep = 1u << 2;
constexpr uint32_t kGicrRegisterWritePending = 1u << 3;

uintptr_t g_distributor = kDistributorPhysical;
uintptr_t g_redistributor = kRedistributorPhysical;

volatile uint32_t& register32(uintptr_t base, size_t offset) {
    return *reinterpret_cast<volatile uint32_t*>(base + offset);
}

volatile uint8_t& register8(uintptr_t base, size_t offset) {
    return *reinterpret_cast<volatile uint8_t*>(base + offset);
}

// QEMU virt reserves two 64 KiB frames per redistributor (no VLPI frame).
// Locate by affinity rather than assuming CPU indices match frame order.
uintptr_t current_redistributor() {
    uint64_t mpidr = 0;
    asm volatile("mrs %0, mpidr_el1" : "=r"(mpidr));
    const uint32_t affinity = static_cast<uint32_t>(mpidr & 0xffffffu) |
                              static_cast<uint32_t>((mpidr >> 8) & 0xff000000u);
    for (size_t i = 0; i < 16; ++i) {
        const uintptr_t base = g_redistributor + i * 0x20000;
        const uint64_t typer = *reinterpret_cast<volatile uint64_t*>(base + kGicrTyper);
        if (static_cast<uint32_t>(typer >> 32) == affinity) return base;
        if ((typer & (1ull << 4)) != 0) break;  // Last redistributor.
    }
    return 0;
}

bool wait_clear(volatile uint32_t& value, uint32_t mask) {
    constexpr size_t kMaximumPolls = 1000000;
    for (size_t poll = 0; poll < kMaximumPolls; ++poll) {
        if ((value & mask) == 0) {
            return true;
        }
        asm volatile("yield" ::: "memory");
    }
    return false;
}

}  // namespace

namespace aarch64::gic {

bool initialize(uint64_t mmio_offset) {
    g_distributor = kDistributorPhysical + mmio_offset;
    g_redistributor = kRedistributorPhysical + mmio_offset;

    register32(g_distributor, kGicdControl) = 0;
    if (!wait_clear(register32(g_distributor, kGicdControl),
                    kGicdRegisterWritePending)) {
        return false;
    }

    register32(g_distributor, kGicdControl) =
        kGicdEnableGroup1Nonsecure | kGicdAffinityRoutingNonsecure;
    if (!wait_clear(register32(g_distributor, kGicdControl),
                    kGicdRegisterWritePending)) {
        return false;
    }

    return initialize_cpu();
}

bool initialize_cpu() {
    const uintptr_t redistributor = current_redistributor();
    if (redistributor == 0) return false;
    uint32_t waker = register32(redistributor, kGicrWaker);
    waker &= ~kGicrProcessorSleep;
    register32(redistributor, kGicrWaker) = waker;
    if (!wait_clear(register32(redistributor, kGicrWaker),
                    kGicrChildrenAsleep)) {
        return false;
    }

    register32(redistributor, kGicrEnableClear0) = 0xffffffffu;
    register32(redistributor, kGicrGroup0) = 0xffffffffu;
    if (!wait_clear(register32(redistributor, kGicrControl),
                    kGicrRegisterWritePending)) return false;

    uint64_t sre = 0;
    asm volatile("mrs %0, icc_sre_el1" : "=r"(sre));
    sre |= 1u;
    asm volatile("msr icc_sre_el1, %0\nisb" : : "r"(sre) : "memory");
    asm volatile("mrs %0, icc_sre_el1" : "=r"(sre));
    if ((sre & 1u) == 0) {
        return false;
    }

    constexpr uint64_t kPriorityMask = 0xff;
    asm volatile("msr icc_pmr_el1, %0" : : "r"(kPriorityMask) : "memory");
    asm volatile("msr icc_bpr1_el1, xzr" ::: "memory");
    constexpr uint64_t kEnable = 1;
    asm volatile("msr icc_igrpen1_el1, %0\nisb"
                 :
                 : "r"(kEnable)
                 : "memory");
    return enable_private_interrupt(kSchedulerWakeInterrupt);
}

bool enable_private_interrupt(uint32_t interrupt_id, uint8_t priority) {
    if (interrupt_id >= 32) {
        return false;
    }
    const uintptr_t redistributor = current_redistributor();
    if (redistributor == 0) return false;
    register8(redistributor, kGicrPriority + interrupt_id) = priority;
    if (interrupt_id >= 16) {
        const uint32_t shift = (interrupt_id - 16) * 2;
        uint32_t config = register32(redistributor, kGicrConfig1);
        config &= ~(3u << shift);  // Level-sensitive.
        register32(redistributor, kGicrConfig1) = config;
    }
    register32(redistributor, kGicrEnableSet0) = 1u << interrupt_id;
    return wait_clear(register32(redistributor, kGicrControl),
                      kGicrRegisterWritePending);
}

uint32_t acknowledge() {
    uint64_t value = 0;
    asm volatile("mrs %0, icc_iar1_el1" : "=r"(value));
    return static_cast<uint32_t>(value & 0x00ffffffu);
}

void end_interrupt(uint32_t interrupt_id) {
    asm volatile("msr icc_eoir1_el1, %0\nisb"
                 :
                 : "r"(static_cast<uint64_t>(interrupt_id))
                 : "memory");
}

void send_sgi(uint32_t processor_id, uint8_t interrupt_id) {
    if (interrupt_id >= 16) {
        return;
    }
    const uint64_t affinity0 = processor_id & 0xffu;
    if (affinity0 >= 16) {
        return;
    }
    const uint64_t affinity1 = (processor_id >> 8) & 0xffu;
    const uint64_t affinity2 = (processor_id >> 16) & 0xffu;
    const uint64_t affinity3 = (processor_id >> 24) & 0xffu;
    const uint64_t value =
        (affinity3 << 48) | (affinity2 << 32) |
        (static_cast<uint64_t>(interrupt_id) << 24) |
        (affinity1 << 16) | (1ull << affinity0);
    asm volatile("dsb ishst\nmsr icc_sgi1r_el1, %0\nisb"
                 :
                 : "r"(value)
                 : "memory");
}

}  // namespace aarch64::gic
