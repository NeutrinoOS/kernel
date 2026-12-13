ARCH_PORT_COMPLETE := 0

ARCH_CROSS := aarch64-linux-gnu-
ARCH_AS := $(ARCH_CROSS)as
ARCH_GDB := $(ARCH_CROSS)gdb

ARCH_CXXFLAGS := -mgeneral-regs-only -mno-outline-atomics -mcmodel=large -fno-pic -fno-pie
ARCH_CFLAGS := -mgeneral-regs-only -mno-outline-atomics -mcmodel=large -fno-pic -fno-pie
ARCH_ASFLAGS :=
ARCH_LDFLAGS := -m aarch64linux
ARCH_LINKER_SCRIPT := src/arch/aarch64/linker.ld

ARCH_QEMU := qemu-system-aarch64
ARCH_QEMU_BIOS :=
ARCH_QEMU_BASE_ARGS := -machine virt -cpu cortex-a72 -m 1G -serial stdio

ARCH_BOOTSTRAP_CPP := \
	src/arch/aarch64/bootstrap.cpp \
	src/arch/aarch64/gic.cpp \
	src/arch/aarch64/mmu.cpp \
	src/arch/aarch64/ramfb.cpp \
	src/drivers/console/framebuffer_renderer.cpp \
	src/arch/aarch64/platform/interrupts.cpp
ARCH_BOOTSTRAP_ASM := \
	src/arch/aarch64/entry.S \
	src/arch/aarch64/vectors.S
ARCH_BOOTSTRAP_LINKER_SCRIPT := src/arch/aarch64/bootstrap.ld
ARCH_BOOTSTRAP_QEMU_ARGS := -machine virt,gic-version=3 -cpu cortex-a72 -m 256M \
	-display none -monitor none -serial stdio -semihosting-config enable=on \
	-device ramfb
ARCH_BOOTSTRAP_PREVIEW_QEMU_ARGS := -machine virt,gic-version=3 -cpu cortex-a72 \
	-m 256M -monitor none -serial stdio -semihosting-config enable=on \
	-device ramfb -fw_cfg name=opt/neutrino/ramfb-preview,string=1
ARCH_BOOTSTRAP_SUCCESS := Bootstrap: all checks passed

# These sources are intentionally limited to primitives that are already
# correct in isolation. The production kernel boots through root selection,
# but remains gated by ARCH_PORT_COMPLETE until userspace and storage are
# validated end to end.
ARCH_LAYER_CPP := \
	src/arch/aarch64/platform/device.cpp \
	src/arch/aarch64/cpu_features.cpp \
	src/arch/aarch64/exceptions.cpp \
	src/arch/aarch64/gic.cpp \
	src/arch/aarch64/mmu.cpp \
	src/arch/aarch64/memory/paging.cpp \
	src/arch/aarch64/serial.cpp \
	src/arch/aarch64/syscall.cpp \
	src/arch/aarch64/platform/cpu.cpp \
	src/arch/aarch64/platform/entropy.cpp \
	src/arch/aarch64/platform/io.cpp \
	src/arch/aarch64/platform/interrupt_controller.cpp \
	src/arch/aarch64/platform/interrupts.cpp \
	src/arch/aarch64/platform/memory_ops.cpp \
	src/arch/aarch64/platform/multiprocessing.cpp \
	src/arch/aarch64/platform/percpu.cpp \
	src/arch/aarch64/platform/segments.cpp \
	src/arch/aarch64/platform/timer.cpp \
	src/arch/aarch64/platform/wall_clock.cpp \
	src/arch/aarch64/platform/userspace.cpp
ARCH_LAYER_ASM := \
	src/arch/aarch64/smp_entry.S \
	src/arch/aarch64/entry.S \
	src/arch/aarch64/fpu.S \
	src/arch/aarch64/tosh_sat_font.S \
	src/arch/aarch64/userspace.S \
	src/arch/aarch64/vectors.S

# Legacy PC hardware is not part of an AArch64 virt-machine port.
ARCH_EXCLUDED_COMMON_CPP := \
	src/drivers/interrupts/ioapic.cpp \
	src/drivers/interrupts/pic.cpp \
	src/drivers/serial/serial.cpp \
	src/drivers/storage/ide.cpp \
	src/drivers/storage/ide_provider.cpp \
	src/drivers/timer/pit.cpp \
	src/drivers/sensors/it87.cpp
ARCH_EXCLUDED_COMMON_ASM := src/kernel/tosh_sat_font.S

# Bootstrap-only sources have their own entry point and fixed test page tables;
# they must never be linked into the production kernel image.
ARCH_EXCLUDED_ARCH_CPP := \
	src/arch/aarch64/bootstrap.cpp \
	src/arch/aarch64/mmu.cpp \
	src/arch/aarch64/ramfb.cpp
