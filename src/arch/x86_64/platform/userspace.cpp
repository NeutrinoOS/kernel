#include "platform/userspace.hpp"

#include "arch/x86_64/gdt.hpp"

namespace platform::userspace {

extern "C" [[noreturn]] void userspace_enter_frame(
    const syscall::SyscallFrame* frame);

[[noreturn]] void enter(uint64_t entry, uint64_t user_stack) {
    constexpr uint64_t kUserFlags = 0x202;
    asm volatile(
        "pushq %[ds]\n"
        "pushq %[stack]\n"
        "pushq %[flags]\n"
        "pushq %[cs]\n"
        "pushq %[entry]\n"
        "iretq\n"
        :
        : [ds] "r"(static_cast<uint64_t>(USER_DS)),
          [stack] "r"(user_stack),
          [flags] "r"(kUserFlags),
          [cs] "r"(static_cast<uint64_t>(USER_CS)),
          [entry] "r"(entry)
        : "memory");
    __builtin_unreachable();
}

[[noreturn]] void enter_frame(const syscall::SyscallFrame& frame) {
    userspace_enter_frame(&frame);
}

}  // namespace platform::userspace
