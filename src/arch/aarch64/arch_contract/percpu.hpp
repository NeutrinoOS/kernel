#pragma once

#include <stddef.h>
#include <stdint.h>

#include "descriptors.hpp"

namespace process {
struct Task;
}  // namespace process

namespace percpu {

constexpr size_t kMaxCpus = 16;
constexpr size_t kBootstrapStackSize = 0x4000;

struct Cpu {
    // lapic_id is retained until the common scheduler's hardware-ID field is
    // renamed. On AArch64 it contains a packed MPIDR affinity value.
    uint32_t lapic_id;
    uint32_t processor_id;
    uint32_t index;
    bool registered;
    uint8_t reserved0[3];
    uint64_t kernel_stack_top;
    alignas(16) uint8_t bootstrap_stack[kBootstrapStackSize];
    process::Task* current_task;
    uint64_t user_ticks;
    uint64_t kernel_ticks;
    uint64_t idle_ticks;
    uint64_t irq_ticks;
    uint32_t kernel_fpu_depth;
    uint32_t kernel_fpu_reserved;
    uint64_t kernel_fpu_interrupt_state;
    process::Task* kernel_fpu_task;
};

void init_bsp(uint32_t hardware_id, uint32_t processor_id);
Cpu* register_cpu(uint32_t hardware_id, uint32_t processor_id);
Cpu* cpu_from_index(size_t index);
Cpu* current_cpu();
Cpu* find_by_lapic(uint32_t hardware_id);
Cpu* find_by_processor_id(uint32_t processor_id);
uint32_t hardware_id(const Cpu& cpu);
size_t cpu_count();
void set_current_cpu(Cpu* cpu);
void initialize_cpu(Cpu& cpu);
void prepare_user_entry();
void set_current_task(process::Task* proc);
process::Task* get_current_task();
void record_tick(bool user_mode, bool has_task);
void record_irq();
size_t usage_snapshot(descriptor_defs::CpuUsage* out, size_t max_entries);

}  // namespace percpu
