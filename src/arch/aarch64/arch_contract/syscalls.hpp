#pragma once

#include <stddef.h>
#include <stdint.h>

namespace syscall {

struct SyscallFrame {
    uint64_t x[31];
    uint64_t user_sp;
    uint64_t user_pc;
    uint64_t user_pstate;
};

static_assert(offsetof(SyscallFrame, user_sp) == 248);
static_assert(offsetof(SyscallFrame, user_pc) == 256);
static_assert(offsetof(SyscallFrame, user_pstate) == 264);
static_assert(sizeof(SyscallFrame) == 272);

// Neutrino's AArch64 syscall ABI follows the platform convention: x8 carries
// the call number, x0-x5 carry arguments, and x0 carries the result. x6/x7
// carry the optional capability-handle vector used by privileged calls.
inline uint64_t syscall_number(const SyscallFrame& frame) {
    return frame.x[8];
}

inline uint64_t& result_register(SyscallFrame& frame) {
    return frame.x[0];
}

inline uint64_t argument(const SyscallFrame& frame, size_t index) {
    return index < 6 ? frame.x[index] : 0;
}

inline void set_argument(SyscallFrame& frame, size_t index, uint64_t value) {
    if (index < 6) frame.x[index] = value;
}

inline uint64_t capability_handles(const SyscallFrame& frame) {
    return frame.x[6];
}

inline uint64_t capability_handle_count(const SyscallFrame& frame) {
    return frame.x[7];
}

inline uint64_t return_value(const SyscallFrame& frame) {
    return frame.x[0];
}

inline void set_return_value(SyscallFrame& frame, uint64_t value) {
    frame.x[0] = value;
}

inline uint64_t instruction_pointer(const SyscallFrame& frame) {
    return frame.user_pc;
}

inline uint64_t stack_pointer(const SyscallFrame& frame) {
    return frame.user_sp;
}

inline uint64_t user_state(const SyscallFrame& frame) {
    return frame.user_pstate;
}

inline uint64_t sanitize_user_pstate(uint64_t value) {
    // EL0t with interrupts unmasked. Preserve only the condition flags.
    return value & 0xf0000000ull;
}

inline void set_user_state(SyscallFrame& frame, uint64_t value) {
    frame.user_pstate = sanitize_user_pstate(value);
}

inline void initialize_user_frame(SyscallFrame& frame,
                                  uint64_t entry,
                                  uint64_t stack,
                                  uint64_t first_argument = 0) {
    frame = {};
    frame.x[0] = first_argument;
    frame.user_sp = stack & ~0xfull;
    frame.user_pc = entry;
    frame.user_pstate = 0;
}

inline uint64_t initial_user_stack(uint64_t stack_top) {
    return stack_top & ~0xfull;
}

bool valid_user_return_state(uint64_t pc, uint64_t sp);
void dispatch(SyscallFrame& frame);
void init();

enum class Result {
    Continue,
    Reschedule,
    Unschedule,
};

}  // namespace syscall
