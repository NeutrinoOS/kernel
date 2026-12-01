#include "platform/userspace.hpp"

namespace {

extern "C" [[noreturn]] void aarch64_userspace_enter_frame(
    const syscall::SyscallFrame* frame);

}  // namespace

namespace platform::userspace {

[[noreturn]] void enter(uint64_t entry, uint64_t user_stack) {
    syscall::SyscallFrame frame{};
    syscall::initialize_user_frame(frame, entry, user_stack);
    aarch64_userspace_enter_frame(&frame);
}

[[noreturn]] void enter_frame(const syscall::SyscallFrame& frame) {
    aarch64_userspace_enter_frame(&frame);
}

}  // namespace platform::userspace
