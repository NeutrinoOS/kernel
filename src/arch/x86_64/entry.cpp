#include <stddef.h>
#include <stdint.h>

namespace {

constexpr size_t kBootstrapStackSize = 0x8000;
alignas(16) uint8_t g_bootstrap_stack[kBootstrapStackSize];

}  // namespace

extern "C" void kernel_core_main();

extern "C" void kernel_main() {
    uint8_t* stack_top = g_bootstrap_stack + kBootstrapStackSize;
    asm volatile(
        "mov %0, %%rsp\n"
        "xor %%rbp, %%rbp\n"
        :
        : "r"(stack_top)
        : "memory");
    kernel_core_main();

    // The core should never return. Keep the fallback here because returning
    // after replacing RSP would try to recover a return address from the new
    // bootstrap stack.
    asm volatile("cli" ::: "memory");
    for (;;) {
        asm volatile("hlt");
    }
}
