#pragma once

#include "arch/x86_64/idt.hpp"
#include "arch/x86_64/isr.hpp"
#include "arch/x86_64/gdt.hpp"
#include "arch/x86_64/syscall.hpp"

namespace interrupt_context {

constexpr uint16_t kElfMachine = 62;

struct CoreRegisters {
    uint64_t values[27];
};

inline bool from_user(const InterruptFrame& frame) {
    return (frame.cs & 0x3) != 0;
}

inline InterruptDiagnostic diagnostic(const InterruptFrame& frame) {
    InterruptDiagnostic out{};
    const uint64_t values[] = {
        frame.rax, frame.rbx, frame.rcx, frame.rdx, frame.rsi,
        frame.rdi, frame.rbp, frame.r8,  frame.r9,  frame.r10,
        frame.r11, frame.r12, frame.r13, frame.r14, frame.r15,
    };
    out.general_count = sizeof(values) / sizeof(values[0]);
    for (size_t index = 0; index < out.general_count; ++index) {
        out.general[index] = values[index];
    }
    out.vector = frame.exception;
    out.error = frame.error_code;
    out.instruction_pointer = frame.rip;
    out.stack_pointer = frame.rsp;
    out.state = frame.rflags;
    return out;
}

inline CoreRegisters core_registers(const InterruptFrame& frame) {
    CoreRegisters out{};
    out.values[0] = frame.r15;
    out.values[1] = frame.r14;
    out.values[2] = frame.r13;
    out.values[3] = frame.r12;
    out.values[4] = frame.rbp;
    out.values[5] = frame.rbx;
    out.values[6] = frame.r11;
    out.values[7] = frame.r10;
    out.values[8] = frame.r9;
    out.values[9] = frame.r8;
    out.values[10] = frame.rax;
    out.values[11] = frame.rcx;
    out.values[12] = frame.rdx;
    out.values[13] = frame.rsi;
    out.values[14] = frame.rdi;
    out.values[15] = UINT64_MAX;
    out.values[16] = frame.rip;
    out.values[17] = frame.cs;
    out.values[18] = frame.rflags;
    out.values[19] = frame.rsp;
    out.values[20] = frame.ss;
    return out;
}

inline int core_signal(const InterruptFrame& frame) {
    switch (frame.exception) {
        case 0:
        case 16:
        case 19: return 8;
        case 1:
        case 3: return 5;
        case 6: return 4;
        case 17: return 7;
        default: return 11;
    }
}

inline void capture(const InterruptFrame& in, syscall::SyscallFrame& out) {
    out.rax = in.rax;
    out.rbx = in.rbx;
    out.rcx = in.rcx;
    out.rdx = in.rdx;
    out.rsi = in.rsi;
    out.rdi = in.rdi;
    out.rbp = in.rbp;
    out.r8 = in.r8;
    out.r9 = in.r9;
    out.r10 = in.r10;
    out.r11 = in.r11;
    out.r12 = in.r12;
    out.r13 = in.r13;
    out.r14 = in.r14;
    out.r15 = in.r15;
    out.user_rip = in.rip;
    out.user_rsp = in.rsp;
    out.user_rflags = in.rflags;
}

inline void apply(const syscall::SyscallFrame& in, InterruptFrame& out) {
    out.rax = in.rax;
    out.rbx = in.rbx;
    out.rcx = in.rcx;
    out.rdx = in.rdx;
    out.rsi = in.rsi;
    out.rdi = in.rdi;
    out.rbp = in.rbp;
    out.r8 = in.r8;
    out.r9 = in.r9;
    out.r10 = in.r10;
    out.r11 = in.r11;
    out.r12 = in.r12;
    out.r13 = in.r13;
    out.r14 = in.r14;
    out.r15 = in.r15;
    out.rip = in.user_rip;
    out.rsp = in.user_rsp;
    out.rflags = syscall::sanitize_user_rflags(in.user_rflags);
    out.cs = USER_CS;
    out.ss = USER_DS;
}

}  // namespace interrupt_context
