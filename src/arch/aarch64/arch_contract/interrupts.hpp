#pragma once

#include <stddef.h>
#include <stdint.h>

#include <arch_contract/syscalls.hpp>

enum class Aarch64Vector : uint64_t {
    CurrentSp0Sync = 0,
    CurrentSp0Irq = 1,
    CurrentSp0Fiq = 2,
    CurrentSp0SError = 3,
    CurrentSpxSync = 4,
    CurrentSpxIrq = 5,
    CurrentSpxFiq = 6,
    CurrentSpxSError = 7,
    LowerAarch64Sync = 8,
    LowerAarch64Irq = 9,
    LowerAarch64Fiq = 10,
    LowerAarch64SError = 11,
    LowerAarch32Sync = 12,
    LowerAarch32Irq = 13,
    LowerAarch32Fiq = 14,
    LowerAarch32SError = 15,
};

struct InterruptFrame {
    uint64_t x[31];
    uint64_t stack_pointer;
    uint64_t program_counter;
    uint64_t processor_state;
    uint64_t syndrome;
    uint64_t fault_address;
    Aarch64Vector vector;
};

static_assert(offsetof(InterruptFrame, stack_pointer) == 248);
static_assert(offsetof(InterruptFrame, program_counter) == 256);
static_assert(offsetof(InterruptFrame, processor_state) == 264);
static_assert(offsetof(InterruptFrame, syndrome) == 272);
static_assert(offsetof(InterruptFrame, fault_address) == 280);
static_assert(offsetof(InterruptFrame, vector) == 288);
static_assert(sizeof(InterruptFrame) == 296);

extern "C" void idt_install();
extern "C" void aarch64_exception_dispatch(InterruptFrame* frame);

namespace interrupt_context {

constexpr uint16_t kElfMachine = 183;

struct CoreRegisters {
    uint64_t values[34];
};

inline bool from_user(const InterruptFrame& frame) {
    return frame.vector == Aarch64Vector::LowerAarch64Sync ||
           frame.vector == Aarch64Vector::LowerAarch64Irq ||
           frame.vector == Aarch64Vector::LowerAarch64Fiq ||
           frame.vector == Aarch64Vector::LowerAarch64SError;
}

inline InterruptDiagnostic diagnostic(const InterruptFrame& frame) {
    InterruptDiagnostic out{};
    out.general_count = 31;
    for (size_t index = 0; index < out.general_count; ++index) {
        out.general[index] = frame.x[index];
    }
    out.vector = static_cast<uint64_t>(frame.vector);
    out.error = frame.syndrome;
    out.instruction_pointer = frame.program_counter;
    out.stack_pointer = frame.stack_pointer;
    out.state = frame.processor_state;
    return out;
}

inline CoreRegisters core_registers(const InterruptFrame& frame) {
    CoreRegisters out{};
    for (size_t index = 0; index < 31; ++index) {
        out.values[index] = frame.x[index];
    }
    out.values[31] = frame.stack_pointer;
    out.values[32] = frame.program_counter;
    out.values[33] = frame.processor_state;
    return out;
}

inline int core_signal(const InterruptFrame& frame) {
    const uint64_t exception_class = frame.syndrome >> 26;
    if (exception_class == 0x3c) {
        return 5;  // SIGTRAP for BRK.
    }
    if (exception_class == 0x00 || exception_class == 0x0e) {
        return 4;  // SIGILL for unknown instructions.
    }
    if (exception_class == 0x22 || exception_class == 0x26) {
        return 7;  // SIGBUS for alignment faults.
    }
    return 11;
}

inline void capture(const InterruptFrame& in, syscall::SyscallFrame& out) {
    for (size_t index = 0; index < 31; ++index) {
        out.x[index] = in.x[index];
    }
    out.user_sp = in.stack_pointer;
    out.user_pc = in.program_counter;
    out.user_pstate = syscall::sanitize_user_pstate(in.processor_state);
}

inline void apply(const syscall::SyscallFrame& in, InterruptFrame& out) {
    for (size_t index = 0; index < 31; ++index) {
        out.x[index] = in.x[index];
    }
    out.stack_pointer = in.user_sp;
    out.program_counter = in.user_pc;
    out.processor_state = syscall::sanitize_user_pstate(in.user_pstate);
}

}  // namespace interrupt_context
