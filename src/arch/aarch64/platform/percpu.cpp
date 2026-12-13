#include "platform/percpu.hpp"

namespace {

percpu::Cpu g_cpus[percpu::kMaxCpus];
size_t g_cpu_count = 0;

}  // namespace

namespace percpu {

Cpu* register_cpu(uint32_t hardware_id, uint32_t processor_id) {
    if (g_cpu_count >= kMaxCpus) {
        return nullptr;
    }

    Cpu& cpu = g_cpus[g_cpu_count];
    cpu.lapic_id = hardware_id;
    cpu.processor_id = processor_id;
    cpu.index = static_cast<uint32_t>(g_cpu_count);
    cpu.registered = false;
    cpu.reserved0[0] = 0;
    cpu.reserved0[1] = 0;
    cpu.reserved0[2] = 0;
    cpu.kernel_stack_top = 0;
    cpu.current_task = nullptr;
    cpu.user_ticks = 0;
    cpu.kernel_ticks = 0;
    cpu.idle_ticks = 0;
    cpu.irq_ticks = 0;
    cpu.kernel_fpu_depth = 0;
    cpu.kernel_fpu_reserved = 0;
    cpu.kernel_fpu_interrupt_state = 0;
    cpu.kernel_fpu_task = nullptr;
    ++g_cpu_count;
    return &cpu;
}

Cpu* cpu_from_index(size_t index) {
    return index < g_cpu_count ? &g_cpus[index] : nullptr;
}

Cpu* current_cpu() {
    uint64_t value = 0;
    asm volatile("mrs %0, tpidr_el1" : "=r"(value));
    return reinterpret_cast<Cpu*>(value);
}

Cpu* find_by_lapic(uint32_t hardware_id) {
    for (size_t i = 0; i < g_cpu_count; ++i) {
        if (g_cpus[i].lapic_id == hardware_id) {
            return &g_cpus[i];
        }
    }
    return nullptr;
}

Cpu* find_by_processor_id(uint32_t processor_id) {
    for (size_t i = 0; i < g_cpu_count; ++i) {
        if (g_cpus[i].processor_id == processor_id) {
            return &g_cpus[i];
        }
    }
    return nullptr;
}

uint32_t hardware_id(const Cpu& cpu) {
    return cpu.lapic_id;
}

size_t cpu_count() {
    return g_cpu_count;
}

void set_current_cpu(Cpu* cpu) {
    asm volatile("msr tpidr_el1, %0"
                 :
                 : "r"(reinterpret_cast<uint64_t>(cpu))
                 : "memory");
}

void initialize_cpu(Cpu&) {}

void prepare_user_entry() {
    // TPIDR_EL1 is an EL1-only per-CPU anchor and does not need the swap used
    // by x86 GS bases when crossing into userspace.
}

void init_bsp(uint32_t hardware_id, uint32_t processor_id) {
    Cpu* cpu = register_cpu(hardware_id, processor_id);
    if (cpu == nullptr) {
        return;
    }
    set_current_cpu(cpu);
    initialize_cpu(*cpu);
}

void set_current_task(process::Task* proc) {
    Cpu* cpu = current_cpu();
    if (cpu != nullptr) {
        cpu->current_task = proc;
    }
}

process::Task* get_current_task() {
    Cpu* cpu = current_cpu();
    return cpu != nullptr ? cpu->current_task : nullptr;
}

void record_tick(bool user_mode, bool has_task) {
    Cpu* cpu = current_cpu();
    if (cpu == nullptr) {
        return;
    }
    if (!has_task) {
        __atomic_fetch_add(&cpu->idle_ticks, uint64_t{1}, __ATOMIC_RELAXED);
    } else if (user_mode) {
        __atomic_fetch_add(&cpu->user_ticks, uint64_t{1}, __ATOMIC_RELAXED);
    } else {
        __atomic_fetch_add(&cpu->kernel_ticks, uint64_t{1}, __ATOMIC_RELAXED);
    }
}

void record_irq() {
    Cpu* cpu = current_cpu();
    if (cpu != nullptr) {
        __atomic_fetch_add(&cpu->irq_ticks, uint64_t{1}, __ATOMIC_RELAXED);
    }
}

size_t usage_snapshot(descriptor_defs::CpuUsage* out, size_t max_entries) {
    if (out == nullptr || max_entries == 0) {
        return 0;
    }
    size_t count = g_cpu_count < max_entries ? g_cpu_count : max_entries;
    for (size_t i = 0; i < count; ++i) {
        const Cpu& cpu = g_cpus[i];
        out[i].cpu_index = static_cast<uint32_t>(i);
        out[i].reserved = 0;
        out[i].user_ticks = __atomic_load_n(&cpu.user_ticks, __ATOMIC_RELAXED);
        out[i].kernel_ticks = __atomic_load_n(&cpu.kernel_ticks, __ATOMIC_RELAXED);
        out[i].idle_ticks = __atomic_load_n(&cpu.idle_ticks, __ATOMIC_RELAXED);
        out[i].irq_ticks = __atomic_load_n(&cpu.irq_ticks, __ATOMIC_RELAXED);
    }
    return count;
}

}  // namespace percpu
