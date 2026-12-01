#include "platform/cpu.hpp"

namespace platform::cpu {

InterruptState disable_interrupts() {
    InterruptState flags;
    asm volatile("pushfq; popq %0; cli" : "=r"(flags) :: "memory");
    return flags;
}

void restore_interrupts(InterruptState state) {
    if ((state & (1ull << 9)) != 0) {
        asm volatile("sti" ::: "memory");
    }
}

void enable_interrupts() {
    asm volatile("sti" ::: "memory");
}

void relax() {
    asm volatile("pause");
}

uintptr_t stack_pointer() {
    uintptr_t value;
    asm volatile("mov %%rsp, %0" : "=r"(value));
    return value;
}

void memory_barrier() {
    asm volatile("mfence" ::: "memory");
}

DiagnosticRegisters diagnostic_registers() {
    DiagnosticRegisters registers{};
    asm volatile("mov %%cr0, %0" : "=r"(registers.control0));
    asm volatile("mov %%cr2, %0" : "=r"(registers.fault_address));
    asm volatile("mov %%cr3, %0" : "=r"(registers.address_space));
    asm volatile("mov %%cr4, %0" : "=r"(registers.control1));
    return registers;
}

void wait_for_interrupt() {
    asm volatile("sti; hlt" ::: "memory");
}

void wait_for_interrupt_disabled() {
    asm volatile("sti; hlt; cli" ::: "memory");
}

void relax_with_interrupts() {
    asm volatile("sti; pause; cli" ::: "memory");
}

[[noreturn]] void halt() {
    asm volatile("cli" ::: "memory");
    for (;;) {
        asm volatile("hlt");
    }
}

}  // namespace platform::cpu
