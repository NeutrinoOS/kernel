#pragma once

#include <stddef.h>
#include <stdint.h>

namespace syscall {

struct SyscallFrame {
    uint64_t rax;
    uint64_t rbx;
    uint64_t rcx;
    uint64_t rdx;
    uint64_t rsi;
    uint64_t rdi;
    uint64_t rbp;
    uint64_t r8;
    uint64_t r9;
    uint64_t r10;
    uint64_t r11;
    uint64_t r12;
    uint64_t r13;
    uint64_t r14;
    uint64_t r15;
    uint64_t user_rsp;
    uint64_t user_rip;
    uint64_t user_rflags;
};

inline uint64_t syscall_number(const SyscallFrame& frame) {
    return frame.rax;
}

inline uint64_t& result_register(SyscallFrame& frame) {
    return frame.rax;
}

inline uint64_t argument(const SyscallFrame& frame, size_t index) {
    const uint64_t arguments[] = {
        frame.rdi, frame.rsi, frame.rdx, frame.r10, frame.r8, frame.r9,
    };
    return index < sizeof(arguments) / sizeof(arguments[0])
               ? arguments[index]
               : 0;
}

inline void set_argument(SyscallFrame& frame, size_t index, uint64_t value) {
    switch (index) {
        case 0: frame.rdi = value; break;
        case 1: frame.rsi = value; break;
        case 2: frame.rdx = value; break;
        case 3: frame.r10 = value; break;
        case 4: frame.r8 = value; break;
        case 5: frame.r9 = value; break;
        default: break;
    }
}

inline uint64_t capability_handles(const SyscallFrame& frame) {
    return frame.r12;
}

inline uint64_t capability_handle_count(const SyscallFrame& frame) {
    return frame.r13;
}

bool valid_user_return_state(uint64_t rip, uint64_t rsp);
uint64_t sanitize_user_rflags(uint64_t rflags);

inline uint64_t return_value(const SyscallFrame& frame) {
    return frame.rax;
}

inline void set_return_value(SyscallFrame& frame, uint64_t value) {
    frame.rax = value;
}

inline uint64_t instruction_pointer(const SyscallFrame& frame) {
    return frame.user_rip;
}

inline uint64_t stack_pointer(const SyscallFrame& frame) {
    return frame.user_rsp;
}

inline uint64_t user_state(const SyscallFrame& frame) {
    return frame.user_rflags;
}

inline void set_user_state(SyscallFrame& frame, uint64_t value) {
    frame.user_rflags = sanitize_user_rflags(value);
    frame.r11 = frame.user_rflags;
}

inline void initialize_user_frame(SyscallFrame& frame,
                                  uint64_t entry,
                                  uint64_t stack,
                                  uint64_t first_argument = 0) {
    frame = {};
    frame.user_rip = entry;
    frame.user_rsp = stack;
    frame.user_rflags = 0x202;
    frame.r11 = frame.user_rflags;
    frame.rdi = first_argument;
}

inline uint64_t initial_user_stack(uint64_t stack_top) {
    // Direct entry emulates an AMD64 call's return-address push.
    return ((stack_top - 16ull) & ~0xFull) - sizeof(uint64_t);
}

void init();
enum class Result {
    Continue,
    Reschedule,
    Unschedule
};

}  // namespace syscall
