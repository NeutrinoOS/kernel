#pragma once

#include <stdint.h>

namespace platform::cpu {

using InterruptState = uint64_t;

struct DiagnosticRegisters {
    uint64_t control0;
    uint64_t fault_address;
    uint64_t address_space;
    uint64_t control1;
};

// Architecture-neutral CPU primitives used by the kernel core.  The saved
// interrupt state is opaque to callers and must only be passed to restore().
InterruptState disable_interrupts();
void restore_interrupts(InterruptState state);
void enable_interrupts();
void relax();
uintptr_t stack_pointer();
void memory_barrier();
DiagnosticRegisters diagnostic_registers();

// Atomically enable interrupts and sleep until the next interrupt.
void wait_for_interrupt();
// As above, but return with interrupts disabled.
void wait_for_interrupt_disabled();
// Briefly allow pending interrupts to run while spinning, then disable them.
void relax_with_interrupts();

[[noreturn]] void halt();

}  // namespace platform::cpu
