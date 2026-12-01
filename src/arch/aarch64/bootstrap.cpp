#include <stdint.h>

#include "platform/interrupts.hpp"
#include "arch/aarch64/gic.hpp"
#include "arch/aarch64/mmu.hpp"
#include "arch/aarch64/ramfb.hpp"
#include "drivers/console/framebuffer_renderer.hpp"
#include "lib/font8x8_basic.hpp"

namespace {

constexpr uintptr_t kPl011Base = 0x09000000;
constexpr uintptr_t kPl011Data = kPl011Base;
constexpr uintptr_t kPl011Flags = kPl011Base + 0x18;
constexpr uint32_t kPl011TransmitFull = 1u << 5;
constexpr uint64_t kBreakpointImmediate = 0x4e55;
constexpr uint64_t kSyscallImmediate = 0x4e53;

volatile bool g_breakpoint_returned = false;
volatile bool g_breakpoint_registers_valid = false;
volatile bool g_timer_interrupt_returned = false;
volatile bool g_syscall_registers_valid = false;

alignas(4096) uint8_t g_mmu_backing_a[4096];
alignas(4096) uint8_t g_mmu_backing_b[4096];
aarch64::mmu::BootstrapAddressSpace g_mmu_address_space_a;
aarch64::mmu::BootstrapAddressSpace g_mmu_address_space_b;

extern "C" void aarch64_exception_round_trip_probe();
extern "C" uint64_t aarch64_svc_round_trip_probe(uint64_t user_stack);
alignas(16) uint8_t g_svc_user_stack[4096];

volatile uint32_t& mmio32(uintptr_t address) {
    return *reinterpret_cast<volatile uint32_t*>(address);
}

void put_character(char value) {
    while ((mmio32(kPl011Flags) & kPl011TransmitFull) != 0) {
        asm volatile("yield" ::: "memory");
    }
    mmio32(kPl011Data) = static_cast<uint32_t>(value);
}

void print(const char* text) {
    while (*text != '\0') {
        if (*text == '\n') {
            put_character('\r');
        }
        put_character(*text++);
    }
}

void print_hex(uint64_t value) {
    constexpr char kDigits[] = "0123456789abcdef";
    for (int shift = 60; shift >= 0; shift -= 4) {
        put_character(kDigits[(value >> shift) & 0xf]);
    }
}

bool render_boot_console() {
    Framebuffer framebuffer{};
    if (!aarch64::ramfb::initialize(framebuffer)) {
        return false;
    }

    constexpr uint32_t kBackground = 0x00101820;
    constexpr uint32_t kForeground = 0x00e8edf2;
    constexpr uint32_t kAccent = 0x0059c2ff;
    framebuffer_renderer::fill_rect(framebuffer,
                                    0,
                                    0,
                                    framebuffer.width,
                                    framebuffer.height,
                                    kBackground);
    framebuffer_renderer::fill_rect(
        framebuffer, 0, 0, framebuffer.width, 12, kAccent);

    const framebuffer_renderer::BitmapFont font{
        &font8x8_basic[0][0], 8, 8, 128, 1, false};
    const char* lines[] = {
        "Neutrino AArch64",
        "hello ramfb!",
        ":DDD",
    };
    for (size_t line = 0; line < sizeof(lines) / sizeof(lines[0]); ++line) {
        size_t x = 32;
        const size_t y = 40 + line * 28;
        for (const char* character = lines[line]; *character != '\0';
             ++character) {
            if (!framebuffer_renderer::draw_glyph(
                    framebuffer,
                    font,
                    static_cast<uint8_t>(*character),
                    x,
                    y,
                    2,
                    line == 0 ? kAccent : kForeground,
                    kBackground)) {
                return false;
            }
            x += 18;
        }
    }

    // Validate foreground output rather than accepting a successfully cleared
    // but otherwise blank surface as a renderer pass.
    const uint32_t packed_foreground = static_cast<uint32_t>(
        framebuffer_renderer::pack_color(framebuffer, kForeground));
    size_t foreground_pixels = 0;
    for (size_t y = 68; y < 124; ++y) {
        const auto* row = reinterpret_cast<const uint32_t*>(
            framebuffer.base + y * framebuffer.pitch);
        for (size_t x = 32; x < 600; ++x) {
            if (row[x] == packed_foreground) {
                ++foreground_pixels;
            }
        }
    }
    if (foreground_pixels == 0) {
        return false;
    }

    aarch64::ramfb::publish(framebuffer);
    return true;
}

[[noreturn]] void exit_emulator_success() {
    struct ExitParameters {
        uint64_t reason;
        uint64_t status;
    };
    constexpr uint64_t kSemihostingExitExtended = 0x20;
    constexpr uint64_t kApplicationExit = 0x20026;
    const ExitParameters parameters{kApplicationExit, 0};
    register uint64_t operation asm("x0") = kSemihostingExitExtended;
    register const ExitParameters* argument asm("x1") = &parameters;
    asm volatile("hlt #0xf000"
                 :
                 : "r"(operation), "r"(argument)
                 : "memory");

    // Semihosting is enabled by the bootstrap QEMU target. If another loader
    // resumes after HLT, remain stopped rather than running into unrelated
    // memory.
    for (;;) {
        asm volatile("wfi");
    }
}

}  // namespace

extern "C" void aarch64_exception_dispatch(InterruptFrame* frame) {
    constexpr uint64_t kExceptionClassBreakpoint = 0x3c;
    if (frame != nullptr &&
        frame->vector == Aarch64Vector::CurrentSpxSync &&
        (frame->syndrome >> 26) == kExceptionClassBreakpoint &&
        (frame->syndrome & 0xffffu) == kBreakpointImmediate) {
        bool registers_valid = true;
        for (uint64_t index = 0; index < 31; ++index) {
            if (frame->x[index] != 0x100 + index) {
                registers_valid = false;
            }
        }
        g_breakpoint_registers_valid = registers_valid;
        g_breakpoint_returned = true;
        frame->program_counter += 4;
        return;
    }

    constexpr uint64_t kExceptionClassSvcAarch64 = 0x15;
    if (frame != nullptr &&
        frame->vector == Aarch64Vector::LowerAarch64Sync &&
        (frame->syndrome >> 26) == kExceptionClassSvcAarch64 &&
        (frame->syndrome & 0xffffu) == kSyscallImmediate) {
        bool registers_valid = frame->x[8] == 0x55;
        for (uint64_t index = 0; index < 8; ++index) {
            if (frame->x[index] != 0x501 + index) {
                registers_valid = false;
            }
        }
        g_syscall_registers_valid = registers_valid;
        frame->x[0] = 0x5a5a;
        frame->program_counter = frame->x[30];
        frame->processor_state = 5;  // EL1h, interrupts unmasked.
        return;
    }

    if (frame != nullptr &&
        frame->vector == Aarch64Vector::CurrentSpxIrq) {
        const uint32_t interrupt_id = aarch64::gic::acknowledge();
        if (interrupt_id == aarch64::gic::kVirtualTimerInterrupt) {
            constexpr uint64_t kTimerDisabled = 0;
            asm volatile("msr cntv_ctl_el0, %0"
                         :
                         : "r"(kTimerDisabled)
                         : "memory");
            g_timer_interrupt_returned = true;
        }
        if (interrupt_id != aarch64::gic::kSpuriousInterrupt) {
            aarch64::gic::end_interrupt(interrupt_id);
        }
        return;
    }

    print("Exception vectors: unexpected exception\n");
    exit_emulator_success();
}

extern "C" [[noreturn]] void kernel_core_main() {
    uint64_t current_el = 0;
    uint64_t mpidr = 0;
    asm volatile("mrs %0, CurrentEL" : "=r"(current_el));
    asm volatile("mrs %0, mpidr_el1" : "=r"(mpidr));

    print("\nHello from Neutrino ARM64!\n");
    print("CurrentEL=0x");
    print_hex(current_el >> 2);
    print(" MPIDR=0x");
    print_hex(mpidr);
    print("\n");

    *reinterpret_cast<volatile uint64_t*>(g_mmu_backing_a) =
        0xaaaaaaaaaaaaaaaaull;
    *reinterpret_cast<volatile uint64_t*>(g_mmu_backing_b) =
        0xbbbbbbbbbbbbbbbbull;
    aarch64::mmu::prepare(
        g_mmu_address_space_a,
        reinterpret_cast<uint64_t>(g_mmu_backing_a));
    aarch64::mmu::prepare(
        g_mmu_address_space_b,
        reinterpret_cast<uint64_t>(g_mmu_backing_b));
    aarch64::mmu::enable(g_mmu_address_space_a, 1);
    auto* alias = reinterpret_cast<volatile uint64_t*>(
        aarch64::mmu::kBootstrapAlias);
    if (!aarch64::mmu::enabled() || *alias != 0xaaaaaaaaaaaaaaaaull) {
        print("MMU: initial translation failed\n");
        exit_emulator_success();
    }
    aarch64::mmu::switch_to(g_mmu_address_space_b, 2);
    if (*alias != 0xbbbbbbbbbbbbbbbbull) {
        print("MMU: address-space switch failed\n");
        exit_emulator_success();
    }
    aarch64::mmu::remap_alias(
        g_mmu_address_space_b,
        reinterpret_cast<uint64_t>(g_mmu_backing_a));
    if (*alias != 0xaaaaaaaaaaaaaaaaull) {
        print("MMU: targeted TLB invalidation failed\n");
        exit_emulator_success();
    }
    print("MMU: TTBR0/ASID/TLB round-trip ok\n");

    idt_install();
    aarch64_exception_round_trip_probe();
    if (!g_breakpoint_returned || !g_breakpoint_registers_valid) {
        print("Exception vectors: BRK context validation failed\n");
        exit_emulator_success();
    }
    print("Exception vectors: BRK round-trip ok\n");

    aarch64::mmu::map_user_probe(
        g_mmu_address_space_b,
        reinterpret_cast<uint64_t>(&aarch64_svc_round_trip_probe),
        reinterpret_cast<uint64_t>(g_svc_user_stack));
    using SvcProbe = uint64_t (*)(uint64_t);
    auto svc_probe = reinterpret_cast<SvcProbe>(
        aarch64::mmu::kBootstrapAlias + 0x1000);
    const uint64_t svc_result = svc_probe(
        aarch64::mmu::kBootstrapAlias + 0x3000);
    if (!g_syscall_registers_valid || svc_result != 0x5a5a) {
        print("Syscalls: EL0 SVC round-trip failed\n");
        exit_emulator_success();
    }
    print("Syscalls: EL0 SVC register/result round-trip ok\n");

    if (!aarch64::gic::initialize() ||
        !aarch64::gic::enable_private_interrupt(
            aarch64::gic::kVirtualTimerInterrupt)) {
        print("GICv3: initialization failed\n");
        exit_emulator_success();
    }
    uint64_t frequency = 0;
    asm volatile("mrs %0, cntfrq_el0" : "=r"(frequency));
    uint64_t delay = frequency / 1000;
    if (delay == 0) {
        delay = 1;
    }
    asm volatile("msr cntv_tval_el0, %0" : : "r"(delay) : "memory");
    constexpr uint64_t kTimerEnabled = 1;
    asm volatile("msr cntv_ctl_el0, %0\nisb"
                 :
                 : "r"(kTimerEnabled)
                 : "memory");
    asm volatile("msr daifclr, #2\nwfi\nmsr daifset, #2" ::: "memory");
    if (!g_timer_interrupt_returned) {
        print("GICv3: virtual timer interrupt failed\n");
        exit_emulator_success();
    }
    print("GICv3: virtual timer IRQ round-trip ok\n");

    if (!render_boot_console()) {
        print("Framebuffer: ramfb or renderer validation failed\n");
        exit_emulator_success();
    }
    print("Framebuffer: QEMU ramfb + generic renderer ok\n");
    print("Bootstrap: all checks passed\n");

    asm volatile("msr daifset, #0xf" ::: "memory");
    if (aarch64::ramfb::preview_requested()) {
        print("Framebuffer: preview active; close QEMU to stop\n");
        for (;;) {
            asm volatile("wfi");
        }
    }
    exit_emulator_success();
}
