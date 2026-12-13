#include <stdint.h>

#include "arch/aarch64/gic.hpp"
#include "drivers/log/logging.hpp"
#include "kernel/error.hpp"
#include "kernel/interrupts.hpp"
#include "kernel/process.hpp"
#include "kernel/scheduler.hpp"
#include "kernel/time.hpp"
#include "platform/timer.hpp"
#include "platform/interrupts.hpp"

namespace {

bool is_irq(Aarch64Vector vector) {
    return vector == Aarch64Vector::CurrentSp0Irq ||
           vector == Aarch64Vector::CurrentSpxIrq ||
           vector == Aarch64Vector::LowerAarch64Irq ||
           vector == Aarch64Vector::LowerAarch32Irq;
}

void handle_irq(InterruptFrame& frame) {
    const uint32_t interrupt_id = aarch64::gic::acknowledge();
    if (interrupt_id == aarch64::gic::kSpuriousInterrupt) {
        return;
    }

    if (interrupt_id == aarch64::gic::kVirtualTimerInterrupt) {
        const bool user_mode = interrupt_context::from_user(frame);
        const bool has_task = process::current() != nullptr;
        platform::timer::acknowledge_tick();
        percpu::record_tick(user_mode, has_task);
        if (has_task) process::record_tick(user_mode);
        const auto* cpu = percpu::current_cpu();
        if (cpu != nullptr && cpu->index == 0) timekeeping::tick();
        scheduler::tick(frame);
    } else if (interrupt_id == aarch64::gic::kSchedulerWakeInterrupt) {
        scheduler::reschedule_from_interrupt(frame);
    } else if (interrupt_id <= UINT8_MAX) {
        (void)interrupts::dispatch(static_cast<uint8_t>(interrupt_id));
    }

    aarch64::gic::end_interrupt(interrupt_id);
}

bool handle_syscall(InterruptFrame& frame) {
    constexpr uint64_t kExceptionClassMask = 0x3full;
    constexpr uint64_t kSvcFromAarch64 = 0x15ull;
    const uint64_t exception_class =
        (frame.syndrome >> 26) & kExceptionClassMask;
    if (frame.vector != Aarch64Vector::LowerAarch64Sync ||
        exception_class != kSvcFromAarch64) {
        return false;
    }

    syscall::SyscallFrame syscall_frame{};
    interrupt_context::capture(frame, syscall_frame);
    syscall::dispatch(syscall_frame);
    interrupt_context::apply(syscall_frame, frame);
    return true;
}

}  // namespace

extern "C" void aarch64_exception_dispatch(InterruptFrame* frame) {
    if (frame == nullptr) {
        error_screen::display("AArch64 exception", "missing saved context", nullptr);
    }
    if (is_irq(frame->vector)) {
        handle_irq(*frame);
        return;
    }
    if (handle_syscall(*frame)) {
        return;
    }

    const uint64_t exception_class = (frame->syndrome >> 26) & 0x3f;
    const bool instruction_abort = exception_class == 0x20;
    const bool data_abort = exception_class == 0x24;
    const uint64_t fault_status = frame->syndrome & 0x3f;
    const bool write = data_abort && (frame->syndrome & (1ull << 6)) != 0;
    const bool translation_fault = fault_status >= 4 && fault_status <= 7;
    const bool permission_fault = fault_status >= 13 && fault_status <= 15;
    const bool valid_fault_address = (frame->syndrome & (1ull << 10)) == 0;
    if (frame->vector == Aarch64Vector::LowerAarch64Sync &&
        (instruction_abort || data_abort) && valid_fault_address &&
        (translation_fault || (write && permission_fault)) &&
        process::handle_user_page_fault(frame->fault_address, write,
                                         instruction_abort, frame->stack_pointer)) {
        return;
    }

    log_message(LogLevel::Error,
                "AArch64 exception vector=%u ESR=%016llx FAR=%016llx",
                static_cast<unsigned int>(frame->vector),
                static_cast<unsigned long long>(frame->syndrome),
                static_cast<unsigned long long>(frame->fault_address));
    log_message(LogLevel::Error,
                "AArch64 exception PC=%016llx SP=%016llx LR=%016llx",
                static_cast<unsigned long long>(frame->program_counter),
                static_cast<unsigned long long>(frame->stack_pointer),
                static_cast<unsigned long long>(frame->x[30]));
    error_screen::display("AArch64 exception",
                          "unhandled synchronous exception",
                          frame);
}
