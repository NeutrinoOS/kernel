#include "platform/interrupts.hpp"

namespace {

extern "C" char aarch64_exception_vectors[];

}  // namespace

extern "C" void idt_install() {
    const uintptr_t vectors =
        reinterpret_cast<uintptr_t>(aarch64_exception_vectors);
    // VBAR_EL1 requires bits [10:0] to be zero.
    if ((vectors & 0x7ffu) != 0) {
        __builtin_trap();
    }
    asm volatile("msr vbar_el1, %0\nisb" : : "r"(vectors) : "memory");
}
