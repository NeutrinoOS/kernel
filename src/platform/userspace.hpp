#pragma once

#include <stdint.h>

#include "platform/syscalls.hpp"

namespace platform::userspace {

[[noreturn]] void enter(uint64_t entry, uint64_t user_stack);
[[noreturn]] void enter_frame(const syscall::SyscallFrame& frame);

}  // namespace platform::userspace
