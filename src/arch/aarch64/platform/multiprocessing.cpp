#include "platform/multiprocessing.hpp"

#include "arch/aarch64/gic.hpp"
#include "drivers/limine/limine_requests.hpp"
#include "drivers/log/logging.hpp"
#include "kernel/error.hpp"
#include "kernel/scheduler.hpp"
#include "platform/cpu.hpp"
#include "platform/features.hpp"
#include "platform/interrupts.hpp"
#include "platform/memory.hpp"
#include "platform/percpu.hpp"
#include "platform/timer.hpp"

namespace {
size_t g_online_cpus = 1;
size_t g_cpu_count = 1;
bool g_aps_released = false;

uint32_t affinity(uint64_t mpidr) {
    return static_cast<uint32_t>(mpidr & 0xffffffu) |
           static_cast<uint32_t>((mpidr >> 8) & 0xff000000u);
}
}

// Keep the assembly handoff offsets checked against the actual structures.
static_assert(offsetof(struct LIMINE_MP(info), extra_argument) == 32);
static_assert(offsetof(percpu::Cpu, bootstrap_stack) == 32);
static_assert(percpu::kBootstrapStackSize == 0x4000);
extern "C" [[noreturn]] void aarch64_smp_entry(struct LIMINE_MP(info)*);
extern "C" void aarch64_install_ap_tables();

extern "C" [[noreturn]] void aarch64_smp_run(percpu::Cpu* cpu) {
    // The assembly entry already owns a kernel stack in the mapping shared by
    // Limine and our TTBR1, so no bootloader stack survives this transition.
    aarch64_install_ap_tables();
    percpu::set_current_cpu(cpu);
    percpu::initialize_cpu(*cpu);
    idt_install();
    cpu::init_current_cpu_features();
    if (!aarch64::gic::initialize_cpu()) {
        error_screen::display("SMP_GIC_INIT_FAILED", nullptr, nullptr);
    }
    __atomic_fetch_add(&g_online_cpus, 1, __ATOMIC_RELEASE);
    // Do not retain or dereference Limine data after publishing online: the
    // BSP may now reclaim the bootloader's memory.
    while (!__atomic_load_n(&g_aps_released, __ATOMIC_ACQUIRE)) {
        platform::cpu::relax();
    }
    if (!platform::timer::start_periodic(1000)) {
        error_screen::display("SMP_TIMER_INIT_FAILED", nullptr, nullptr);
    }
    scheduler::run_cpu();
}

namespace smp {

void init() {
    auto* response = smp_request.response;
    if (response == nullptr || response->cpu_count == 0) {
        log_message(LogLevel::Warn, "SMP: Limine MP unavailable, continuing single-core");
        return;
    }
    // Unstarted Limine CPUs would keep running from reclaimable memory. Fail
    // closed rather than reclaim their code when topology exceeds our limit.
    if (response->cpus == nullptr || response->cpu_count > percpu::kMaxCpus) {
        error_screen::display("SMP_UNSUPPORTED_TOPOLOGY", nullptr, nullptr);
    }
    g_cpu_count = response->cpu_count;
    for (size_t i = 0; i < response->cpu_count; ++i) {
        auto* info = response->cpus[i];
        if (info == nullptr) {
            error_screen::display("SMP_INVALID_TOPOLOGY", nullptr, nullptr);
        }
        const uint32_t hardware_id = affinity(info->mpidr);
        if (hardware_id == affinity(response->bsp_mpidr)) continue;
        if (percpu::find_by_lapic(hardware_id) != nullptr) {
            error_screen::display("SMP_DUPLICATE_CPU", nullptr, nullptr);
        }
        auto* cpu = percpu::register_cpu(hardware_id, info->processor_id);
        if (cpu == nullptr) {
            error_screen::display("SMP_CPU_LIMIT", nullptr, nullptr);
        }
        scheduler::register_cpu(cpu);
        info->extra_argument = reinterpret_cast<uint64_t>(cpu);
        __atomic_store_n(&info->goto_address, &aarch64_smp_entry, __ATOMIC_RELEASE);
    }
    const uint64_t start = platform::timer::counter();
    const uint64_t timeout = platform::timer::counter_frequency() * 10;
    while (__atomic_load_n(&g_online_cpus, __ATOMIC_ACQUIRE) < g_cpu_count) {
        if (platform::timer::counter() - start > timeout) {
            error_screen::display("SMP_STARTUP_TIMEOUT", nullptr, nullptr);
        }
        platform::cpu::relax();
    }
    log_message(LogLevel::Info, "SMP: %u/%u CPUs online",
                static_cast<unsigned>(online_cpus()),
                static_cast<unsigned>(cpu_count()));
}

void release_aps() {
    __atomic_store_n(&g_aps_released, true, __ATOMIC_RELEASE);
}

size_t cpu_count() { return g_cpu_count; }
size_t online_cpus() {
    return __atomic_load_n(&g_online_cpus, __ATOMIC_ACQUIRE);
}

}  // namespace smp
