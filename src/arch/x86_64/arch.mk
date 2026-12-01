ARCH_CROSS := x86_64-elf-
ARCH_PORT_COMPLETE := 1
ARCH_AS := nasm -f elf64
ARCH_CXXFLAGS := -m64 -mno-red-zone -mno-sse -mno-mmx -mno-avx \
	-mno-avx512f -mno-sse2 -mcmodel=kernel
ARCH_CFLAGS := $(ARCH_CXXFLAGS)
ARCH_NO_SIMD_CFLAGS := -mno-mmx -mno-sse -mno-sse2
ARCH_SIMD_CFLAGS := -mmmx -msse -msse2
ARCH_LINKER_SCRIPT := src/arch/x86_64/linker.ld
ARCH_QEMU := qemu-system-x86_64
ARCH_QEMU_BIOS := /usr/share/edk2/x64/OVMF.4m.fd
ARCH_QEMU_BASE_ARGS = -m 4G -serial stdio \
	-smp 2 -bios $(QEMU_BIOS) \
	$(QEMU_STORAGE_ARGS) \
	-enable-kvm -display sdl \
	-machine pc -cpu max \
	$(QEMU_USB_ARGS) \
	$(QEMU_AUDIO_ARGS) \
	$(QEMU_NET_ARGS)
ARCH_LAYER_CPP = $(shell find src/arch/x86_64 -type f -name '*.cpp')
ARCH_LAYER_ASM = $(shell find src/arch/x86_64 -type f -name '*.S')
