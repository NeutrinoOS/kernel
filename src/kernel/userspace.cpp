#include "userspace.hpp"

#include "platform/features.hpp"
#include "platform/segments.hpp"
#include "platform/percpu.hpp"
#include "platform/userspace.hpp"
#include "process.hpp"

namespace userspace {

[[noreturn]] void enter_task(process::Task& proc) {
    platform::segments::set_kernel_stack(proc.kernel_stack_top);
    cpu::restore_fpu_state(proc.fpu_state);
    // enter_task() is a direct IRET path rather than the paired return in
    // syscall_entry, so it must not inherit whichever SWAPGS orientation led
    // the scheduler into its run loop.
    percpu::prepare_user_entry();
    // The idle run loop can resume a task directly, without the interrupt
    // reschedule path that normally applies a blocked syscall's wake result.
    int64_t wait_result = 0;
    if (process::consume_wait_result(proc, wait_result)) {
        syscall::set_return_value(proc.context, static_cast<uint64_t>(wait_result));
    }
    if (proc.has_context) {
        platform::userspace::enter_frame(proc.context);
    }
    uint64_t entry = proc.user_ip;
    uint64_t user_stack = proc.user_sp & ~0xFull;
    platform::userspace::enter(entry, user_stack);
}

}  // namespace userspace
