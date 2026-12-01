#include <arch_contract/syscalls.hpp>

#include "kernel/process.hpp"
#include "kernel/scheduler.hpp"
#include "kernel/syscall_table.hpp"
#include "kernel/vm.hpp"

namespace syscall {

bool valid_user_return_state(uint64_t pc, uint64_t sp) {
    return vm::is_user_range(pc, 1) &&
           sp >= vm::kUserAddressSpaceBase &&
           sp <= vm::kUserAddressSpaceTop &&
           (sp & 0xfull) == 0;
}

void dispatch(SyscallFrame& frame) {
    const Result result = handle_syscall(frame);
    switch (result) {
        case Result::Continue:
            break;
        case Result::Reschedule:
            scheduler::reschedule(frame);
            break;
        case Result::Unschedule: {
            process::Task* task = process::current();
            if (task != nullptr) {
                process::terminate(
                    *task,
                    static_cast<uint16_t>(return_value(frame) & 0xffffu));
            }
            scheduler::reschedule(frame);
            break;
        }
    }

    if (!valid_user_return_state(frame.user_pc, frame.user_sp)) {
        process::Task* task = process::current();
        if (task != nullptr) {
            process::terminate(*task, 0x800du);
            scheduler::reschedule(frame);
        }
    }
    frame.user_pstate = sanitize_user_pstate(frame.user_pstate);
}

void init() {
    // AArch64 SVC exceptions use the normal VBAR_EL1 vector table installed
    // by idt_install(); unlike x86 SYSCALL, there are no entry MSRs to arm.
}

}  // namespace syscall
