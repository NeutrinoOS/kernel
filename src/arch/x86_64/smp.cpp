#include "smp.hpp"

#include <stdint.h>

#include "arch/x86_64/cpu_features.hpp"
#include "arch/x86_64/gdt.hpp"
#include "arch/x86_64/idt.hpp"
#include "arch/x86_64/percpu.hpp"
#include "arch/x86_64/memory/paging.hpp"
#include "arch/x86_64/lapic.hpp"
#include "arch/x86_64/syscall.hpp"
#include "kernel/scheduler.hpp"
#include "drivers/limine/limine_requests.hpp"
#include "drivers/log/logging.hpp"

namespace smp {
namespace {

static size_t g_online_cpus = 1;
static size_t g_cpu_count = 1;
static bool g_aps_released = false;

}  // namespace

extern "C" [[noreturn]] void smp_ap_run(struct LIMINE_MP(info)* info,
                                         percpu::Cpu* cpu) {
    // Limine may enter an AP with interrupts enabled and without an IDT that
    // remains valid in the kernel page tables. smp_ap_entry disables them
    // before changing either the stack or CR3.
    uint64_t cr3 = paging_kernel_address_space();
    if (cr3 != 0) {
        asm volatile("mov %0, %%cr3" : : "r"(cr3) : "memory");
    }
    percpu::set_current_cpu(cpu);
    percpu::setup_cpu_tss(*cpu);
    percpu::setup_cpu_gdt(*cpu);

    cpu::init_current_cpu_features();

    idt_install();
    syscall::init();

    // The APIC enable bit is local to each processor.  Initializing it only on
    // the BSP leaves APs unable to receive fixed IPIs such as TLB shootdowns.
    lapic::init(paging_hhdm_offset());
    __atomic_fetch_add(&g_online_cpus, 1, __ATOMIC_SEQ_CST);
    log_message(LogLevel::Info,
                "SMP: secondary CPU online (processor ID=%u hardware ID=%u)",
                info->processor_id,
                info->lapic_id);

    // The BSP starts APs before the physical allocator so Limine's low-memory
    // trampoline can be reclaimed safely.  At this point process and scheduler
    // globals do not exist yet.  Keep interrupts enabled so this CPU can still
    // acknowledge TLB-shootdown IPIs, but do not start its timer or scheduler
    // until the BSP explicitly releases it at the end of boot setup.
    asm volatile("sti" ::: "memory");
    while (!__atomic_load_n(&g_aps_released, __ATOMIC_ACQUIRE)) {
        asm volatile("pause");
    }
    asm volatile("cli" ::: "memory");
    lapic::setup_timer(0x40, 10'000'000);
    scheduler::run_cpu();
}

extern "C" [[noreturn]] void smp_ap_switch_stack(
    uint8_t* stack_top,
    struct LIMINE_MP(info)* info,
    percpu::Cpu* cpu);

extern "C" [[noreturn]] void smp_ap_entry(struct LIMINE_MP(info)* info) {
    asm volatile("cli" ::: "memory");

    auto* cpu = info == nullptr
                    ? nullptr
                    : reinterpret_cast<percpu::Cpu*>(info->extra_argument);
    if (cpu == nullptr) {
        for (;;) {
            asm volatile("hlt");
        }
    }

    uint8_t* stack_top = cpu->bootstrap_stack + percpu::kBootstrapStackSize;
    smp_ap_switch_stack(stack_top, info, cpu);
}

void init() {
    log_message(LogLevel::Info, "SMP: probing Limine CPU topology");
    auto* response = smp_request.response;
    if (response == nullptr || response->cpu_count == 0) {
        log_message(LogLevel::Warn,
                    "SMP: Limine CPU topology unavailable, continuing "
                    "single-core");
        if (!paging_finish_smp_bootstrap()) {
            log_message(LogLevel::Warn,
                        "SMP: failed to restore NX on the boot trampoline");
        }
        return;
    }

    g_cpu_count = response->cpu_count;
    log_message(LogLevel::Info, "SMP: preparing %u CPU(s)",
                static_cast<unsigned int>(response->cpu_count));

    percpu::Cpu* bsp_cpu = percpu::find_by_lapic(response->bsp_lapic_id);
    size_t ap_slots = 0;
    for (size_t i = 0; i < response->cpu_count; ++i) {
        auto* cpu = response->cpus[i];
        if (cpu == nullptr) {
            continue;
        }
        bool is_bsp = cpu->lapic_id == response->bsp_lapic_id;
        if (is_bsp) {
            if (bsp_cpu == nullptr) {
                bsp_cpu =
                    percpu::register_cpu(cpu->lapic_id, cpu->processor_id);
            }
            continue;
        }
        percpu::Cpu* ap_cpu =
            percpu::register_cpu(cpu->lapic_id, cpu->processor_id);
        if (ap_cpu == nullptr) {
            log_message(LogLevel::Warn,
                        "SMP: ignoring secondary CPU with hardware ID %u (limit %zu)",
                        cpu->lapic_id,
                        static_cast<size_t>(percpu::kMaxCpus));
            continue;
        }
        scheduler::register_cpu(ap_cpu);
        log_message(LogLevel::Debug,
                    "SMP: starting secondary CPU (processor ID=%u hardware ID=%u)",
                    cpu->processor_id, cpu->lapic_id);
        cpu->extra_argument = reinterpret_cast<uint64_t>(ap_cpu);
        cpu->goto_address = smp_ap_entry;
        ++ap_slots;
    }

    if (bsp_cpu == nullptr) {
        bsp_cpu = percpu::register_cpu(response->bsp_lapic_id, 0);
    }
    percpu::set_current_cpu(bsp_cpu);
    percpu::setup_cpu_tss(*bsp_cpu);
    percpu::setup_cpu_gdt(*bsp_cpu);
    scheduler::register_cpu(bsp_cpu);

    log_message(LogLevel::Info,
                "SMP: boot CPU hardware ID=%u, CPUs detected: %u, starting %u secondary CPU(s)",
                response->bsp_lapic_id,
                static_cast<unsigned int>(response->cpu_count),
                static_cast<unsigned int>(ap_slots));

    if (ap_slots == 0) {
        log_message(LogLevel::Info, "SMP: no secondary CPUs to start");
    } else {
        const size_t expected_online = ap_slots + 1;
        while (__atomic_load_n(&g_online_cpus, __ATOMIC_ACQUIRE) <
               expected_online) {
            asm volatile("pause");
        }
    }

    if (!paging_finish_smp_bootstrap()) {
        log_message(LogLevel::Warn,
                    "SMP: failed to restore NX on the boot trampoline");
    }

    log_message(LogLevel::Info,
                "SMP: scheduler sees %u CPU(s)",
                static_cast<unsigned int>(scheduler::cpu_total()));
}

void release_aps() {
    __atomic_store_n(&g_aps_released, true, __ATOMIC_RELEASE);
}

size_t cpu_count() {
    return __atomic_load_n(&g_cpu_count, __ATOMIC_RELAXED);
}

size_t online_cpus() {
    return __atomic_load_n(&g_online_cpus, __ATOMIC_RELAXED);
}

}  // namespace smp
