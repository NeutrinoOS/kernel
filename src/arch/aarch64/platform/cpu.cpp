#include "platform/cpu.hpp"

namespace platform::cpu {

InterruptState disable_interrupts() {
    uint64_t state = 0;
    asm volatile("mrs %0, daif\nmsr daifset, #2"
                 : "=r"(state)
                 :
                 : "memory");
    return state;
}

void restore_interrupts(InterruptState state) {
    asm volatile("msr daif, %0" : : "r"(state) : "memory");
}

void enable_interrupts() {
    asm volatile("msr daifclr, #2" ::: "memory");
}

void relax() {
    asm volatile("yield" ::: "memory");
}

uintptr_t stack_pointer() {
    uintptr_t value = 0;
    asm volatile("mov %0, sp" : "=r"(value));
    return value;
}

void memory_barrier() {
    asm volatile("dmb sy" ::: "memory");
}

DiagnosticRegisters diagnostic_registers() {
    DiagnosticRegisters registers{};
    asm volatile("mrs %0, sctlr_el1" : "=r"(registers.control0));
    asm volatile("mrs %0, far_el1" : "=r"(registers.fault_address));
    asm volatile("mrs %0, ttbr0_el1" : "=r"(registers.address_space));
    asm volatile("mrs %0, tcr_el1" : "=r"(registers.control1));
    return registers;
}

void wait_for_interrupt() {
    enable_interrupts();
    asm volatile("wfi" ::: "memory");
}

void wait_for_interrupt_disabled() {
    enable_interrupts();
    asm volatile("wfi\nmsr daifset, #2" ::: "memory");
}

void relax_with_interrupts() {
    enable_interrupts();
    asm volatile("yield\nmsr daifset, #2" ::: "memory");
}

[[noreturn]] void halt() {
    asm volatile("msr daifset, #0xf" ::: "memory");
    for (;;) {
        asm volatile("wfi");
    }
}

}  // namespace platform::cpu
