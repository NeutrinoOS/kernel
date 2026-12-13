# === Build configuration ===
SHELL      := /bin/bash
.DEFAULT_GOAL := help
ifeq ($(origin TARGET),undefined)
TARGET := $(if $(strip $(ARCH)),$(ARCH),x86_64)
endif
SELECTED_TARGET := $(if $(filter arm64,$(TARGET)),aarch64,$(TARGET))
ARCH ?= $(SELECTED_TARGET)
ifneq ($(ARCH),$(SELECTED_TARGET))
$(error TARGET=$(TARGET) conflicts with ARCH=$(ARCH); select one architecture)
endif

# Public package selector, with the original spelling retained for scripts.
ifneq ($(origin PACKAGES),undefined)
ifneq ($(origin LIVE_PACKAGES),undefined)
ifneq ($(strip $(PACKAGES)),$(strip $(LIVE_PACKAGES)))
$(error PACKAGES conflicts with LIVE_PACKAGES; use one package selector)
endif
endif
LIVE_PACKAGES := $(PACKAGES)
export NEUTRINO_LIVE_PACKAGES := $(PACKAGES)
else ifneq ($(origin LIVE_PACKAGES),undefined)
export NEUTRINO_LIVE_PACKAGES := $(LIVE_PACKAGES)
endif
# ARM live display mode is selected in the generated boot configuration.
ifneq ($(origin RESOLUTION),undefined)
ifeq ($(ARCH),aarch64)
export AARCH64_RESOLUTION := $(RESOLUTION)
else
$(error RESOLUTION currently applies to TARGET=arm64 / aarch64)
endif
endif
ARCH_CONFIG := src/arch/$(ARCH)/arch.mk
ifeq ($(wildcard $(ARCH_CONFIG)),)
$(error Unsupported ARCH '$(ARCH)': missing $(ARCH_CONFIG))
endif
include $(ARCH_CONFIG)
CROSS      ?= $(ARCH_CROSS)
CXX        := $(if $(ARCH_CXX),$(ARCH_CXX),$(CROSS)g++)
C_CC       := $(if $(ARCH_CC),$(ARCH_CC),$(CROSS)gcc)
LD         := $(if $(ARCH_LD),$(ARCH_LD),$(CROSS)ld)
AS         := $(ARCH_AS)
OBJCOPY    := $(if $(ARCH_OBJCOPY),$(ARCH_OBJCOPY),$(CROSS)objcopy)
STRIP      := $(if $(ARCH_STRIP),$(ARCH_STRIP),$(CROSS)strip)
READELF    := $(if $(ARCH_READELF),$(ARCH_READELF),$(CROSS)readelf)
GDB        := $(if $(ARCH_GDB),$(ARCH_GDB),$(CROSS)gdb)
KERNEL_VERSION ?= 0.0.0-dev
KERNEL_CMDLINE ?=
NEUTRINO_RELEASE ?= 0

ifeq ($(filter $(NEUTRINO_RELEASE),0 1),)
$(error NEUTRINO_RELEASE must be 0 or 1)
endif

ifeq ($(NEUTRINO_RELEASE),1)
DEBUG_CFLAGS :=
else
DEBUG_CFLAGS := -g
endif

OUT_DIR    := $(if $(filter x86_64,$(ARCH)),out,out-$(ARCH))
BUILD_DIR  := $(if $(filter x86_64,$(ARCH)),build,build-$(ARCH))
SRC_DIR    := src

TARGET_ELF := $(OUT_DIR)/kernel.elf
TARGET_ISO := $(OUT_DIR)/neutrino.iso
TARGET_DISK_IMG ?= hdd.img
TARGET_DISK_SIZE ?= 4G

CFLAGS     := -std=c++20 $(DEBUG_CFLAGS) -ffreestanding -O2 -Wall -Wextra -fno-exceptions -fno-rtti $(ARCH_CXXFLAGS) $(EXTRA_CFLAGS) -Ishared/include -I$(SRC_DIR) -I$(SRC_DIR)/arch/$(ARCH) -I$(SRC_DIR)/third_party/uacpi/include
UACPI_CFLAGS := -std=c11 $(DEBUG_CFLAGS) -ffreestanding -O2 -Wall -Wextra $(ARCH_CFLAGS) $(EXTRA_CFLAGS) -Ishared/include -I$(SRC_DIR) -I$(SRC_DIR)/arch/$(ARCH) -I$(SRC_DIR)/third_party/uacpi/include
LDFLAGS    := -T $(ARCH_LINKER_SCRIPT) -nostdlib $(ARCH_LDFLAGS)

# === QEMU configuration ===
CPUS ?= 4
ifneq ($(words $(CPUS)),1)
$(error CPUS must be an integer from 1 to 16)
endif
ifneq ($(filter-out 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16,$(CPUS)),)
$(error CPUS must be an integer from 1 to 16)
endif
export CPUS
QEMU ?= $(ARCH_QEMU)
QEMU_BIOS ?= $(ARCH_QEMU_BIOS)
QEMU_NET_MAC ?= 52:54:00:12:34:56
QEMU_NET_BACKEND ?= user
QEMU_NET_DEVICE ?= e1000e
QEMU_STORAGE ?= ahci
QEMU_PRIMARY_IMG ?= $(TARGET_DISK_IMG)
QEMU_PRIMARY_IMG := $(if $(strip $(QEMU_PRIMARY_IMG)),$(QEMU_PRIMARY_IMG),$(TARGET_DISK_IMG))
QEMU_EXTRA_IDE_IMG ?=
QEMU_EXTRA_AHCI_IMG ?=
QEMU_XHCI ?= 0
QEMU_USB_STORAGE_IMG ?=
QEMU_HDA ?= 1
QEMU_AUDIO_DRIVER ?= pipewire
QEMU_AUDIO_OPTIONS ?= timer-period=5000,out.buffer-length=100000,out.latency=100000
QEMU_HOSTFWD ?= tcp::2222-:2222
QEMU_LIVE_BOOT_ARGS ?= -boot order=d
QEMU_INSTALLED_BOOT_ARGS ?= -boot order=c
QEMU_TAP_IFACE ?= tap0
QEMU_TAP_SCRIPT ?= no
QEMU_TAP_DOWN_SCRIPT ?= no
ifeq ($(QEMU_NET_BACKEND),tap)
QEMU_NET_ARGS := -netdev tap,id=net0,ifname=$(QEMU_TAP_IFACE),script=$(QEMU_TAP_SCRIPT),downscript=$(QEMU_TAP_DOWN_SCRIPT) \
		-device $(QEMU_NET_DEVICE),netdev=net0,mac=$(QEMU_NET_MAC)
else
QEMU_NETDEV_USER := -netdev user,id=net0
ifneq ($(strip $(QEMU_HOSTFWD)),)
QEMU_NETDEV_USER := $(QEMU_NETDEV_USER),hostfwd=$(QEMU_HOSTFWD)
endif
QEMU_NET_ARGS := $(QEMU_NETDEV_USER) \
		-device $(QEMU_NET_DEVICE),netdev=net0,mac=$(QEMU_NET_MAC)
endif
ifeq ($(QEMU_STORAGE),ahci)
QEMU_STORAGE_ARGS := -device ahci,id=ahci0 \
		-drive file=$(QEMU_PRIMARY_IMG),format=raw,if=none,id=disk0 \
		-device ide-hd,drive=disk0,bus=ahci0.0
QEMU_ROOT_DEVICE := AHCI_0_0
ifneq ($(strip $(QEMU_EXTRA_AHCI_IMG)),)
QEMU_AHCI_EXTRA_ARGS := -drive file=$(QEMU_EXTRA_AHCI_IMG),format=raw,if=none,id=ahci_extra_disk0 \
		-device ide-hd,drive=ahci_extra_disk0,bus=ahci0.1
endif
else
QEMU_STORAGE_ARGS := -drive file=$(QEMU_PRIMARY_IMG),format=raw,if=ide,index=0
QEMU_ROOT_DEVICE := IDE_PM_0
ifneq ($(strip $(QEMU_EXTRA_AHCI_IMG)),)
QEMU_AHCI_EXTRA_ARGS := -device ahci,id=ahci_extra0 \
		-drive file=$(QEMU_EXTRA_AHCI_IMG),format=raw,if=none,id=ahci_extra_disk0 \
		-device ide-hd,drive=ahci_extra_disk0,bus=ahci_extra0.0
endif
endif
ifneq ($(strip $(QEMU_EXTRA_IDE_IMG)),)
QEMU_IDE_EXTRA_ARGS := -drive file=$(QEMU_EXTRA_IDE_IMG),format=raw,if=ide,index=2
endif
QEMU_STORAGE_ARGS += $(QEMU_IDE_EXTRA_ARGS) $(QEMU_AHCI_EXTRA_ARGS)
ifeq ($(QEMU_XHCI),1)
QEMU_USB_ARGS := -device qemu-xhci,id=xhci0
ifneq ($(strip $(QEMU_USB_STORAGE_IMG)),)
QEMU_USB_ARGS += -drive file=$(QEMU_USB_STORAGE_IMG),format=raw,if=none,id=usb_disk0 \
		-device usb-storage,drive=usb_disk0,bus=xhci0.0
endif
endif
ifeq ($(QEMU_HDA),1)
QEMU_AUDIO_ARGS := -audiodev $(QEMU_AUDIO_DRIVER),id=audio0,$(QEMU_AUDIO_OPTIONS) \
		-device ich9-intel-hda -device hda-output,audiodev=audio0
endif
QEMU_BASE_ARGS := $(ARCH_QEMU_BASE_ARGS) -smp $(CPUS)
QEMU_COMMON_ARGS := $(QEMU_BASE_ARGS) -cdrom $(TARGET_ISO)
QEMU_INSTALLED_ARGS := $(QEMU_BASE_ARGS)
QEMU_DEBUG_ARGS := -d int \
		-monitor unix:./qemu-monitor-socket,server,nowait -no-shutdown -no-reboot
QEMU_DEBUG_WAIT_ARGS := -s -S

TARGET_ISO_RAMFS := $(OUT_DIR)/neutrino_ramfs.iso
ISO_ROOT_RAMFS := $(OUT_DIR)/iso_root_ramfs
LIVE_ROOTFS_IMG ?= $(OUT_DIR)/live_rootfs.img
# Minimum image size. The rootfs recipe grows beyond this automatically when
# staged packages and their on-image repository need more room.
LIVE_ROOTFS_SIZE ?= 128M
LIVE_ROOTFS_HEADROOM ?= 32M
NEUTRINO_PACKAGES_ROOT ?= ../neutrino-packages
LOCAL_LIVE_PACKAGES := $(if $(wildcard $(NEUTRINO_PACKAGES_ROOT)/local-files/package/manifest.toml),local-files,)
ifeq ($(ARCH),aarch64)
DEFAULT_LIVE_PACKAGES := base-system coreutils system-tools text-tools
else
DEFAULT_LIVE_PACKAGES := neutrino-installer neutrino-live neutrino-drivers $(LOCAL_LIVE_PACKAGES)
endif
LIVE_PACKAGES ?= $(DEFAULT_LIVE_PACKAGES)
LIVE_PACKAGE_NAMES = $(shell $(NEUTRINO_PACKAGES_ROOT)/resolve-package-deps.sh $(LIVE_PACKAGES))
LIVE_PACKAGE_ZIPS = $(foreach package,$(LIVE_PACKAGE_NAMES),$(NEUTRINO_PACKAGES_ROOT)/$(package)/$(PACKAGE_OUT_DIR)/$(package).zip)
LIVE_REPO_DIR := $(OUT_DIR)/live-repo
LIVE_ROOTFS_STAGE := $(BUILD_DIR)/live-rootfs
LIVE_ESP_IMG ?= $(OUT_DIR)/esp.img
LIVE_ESP_SIZE ?= 64M
RELEASE_BUILD_DIR ?= build-release
RELEASE_OUT_DIR ?= out-release
RELEASE_LIVE_ROOTFS_SIZE ?= 64M
PACKAGE_RELEASE_BUILD_DIR ?= build-release
PACKAGE_RELEASE_OUT_DIR ?= out-release
RELEASE_PACKAGE_SCRIPT := scripts/strip-package-archive.sh
RELEASE_SYSROOT := $(abspath userspace/build-release/newlib-pie-sysroot)
RELEASE_MAKE_ARGS := NEUTRINO_RELEASE=1 \
	BUILD_DIR=$(RELEASE_BUILD_DIR) \
	OUT_DIR=$(RELEASE_OUT_DIR) \
	LIVE_ROOTFS_SIZE=$(RELEASE_LIVE_ROOTFS_SIZE)

ifeq ($(NEUTRINO_RELEASE),1)
PACKAGE_OUT_DIR := $(PACKAGE_RELEASE_OUT_DIR)
LIVE_PACKAGE_MAKE_ARGS := BUILD_DIR=$(PACKAGE_RELEASE_BUILD_DIR) \
	OUT_DIR=$(PACKAGE_RELEASE_OUT_DIR) \
	NEUTRINO_RELEASE=1 \
	NEUTRINO_SYSROOT="$(RELEASE_SYSROOT)" \
	SDL2_ROOT=../sdl2/$(PACKAGE_RELEASE_OUT_DIR)/usr
else
PACKAGE_OUT_DIR := out
endif

# === Source discovery ===
KERNEL_MODULE_NAMES = $(addsuffix .ko,$(filter e1000e virtio-net intel-hda intel-uhd-gemini-lake,$(LIVE_PACKAGE_NAMES)))
KERNEL_MODULE_LOADS := $(OUT_DIR)/modules/loads.txt
BUILTIN_DRIVER_CPP ?=
BUILTIN_DRIVER_OBJ := $(addprefix $(BUILD_DIR)/drivers/external/,$(notdir $(BUILTIN_DRIVER_CPP:.cpp=.o)))
BUILTIN_DRIVER_TAG := $(shell printf '%s' '$(BUILTIN_DRIVER_CPP)' | sha256sum | cut -c1-16)
BUILTIN_DRIVER_MARKER := $(BUILD_DIR)/.builtin-drivers-$(BUILTIN_DRIVER_TAG)
OTHER_BUILTIN_DRIVER_MARKERS := $(filter-out $(BUILTIN_DRIVER_MARKER),$(wildcard $(BUILD_DIR)/.builtin-drivers-*))
ifneq ($(words $(BUILTIN_DRIVER_OBJ)),$(words $(sort $(BUILTIN_DRIVER_OBJ))))
$(error Built-in driver source basenames must be unique)
endif

SRC_CPP_COMMON_ALL := $(shell find $(SRC_DIR) -path $(SRC_DIR)/arch -prune -o -type f -name '*.cpp' -print)
SRC_CPP_COMMON := $(filter-out $(ARCH_EXCLUDED_COMMON_CPP),$(SRC_CPP_COMMON_ALL))
SRC_CPP_ARCH_ALL := $(shell find $(SRC_DIR)/arch/$(ARCH) -type f -name '*.cpp')
SRC_CPP_ARCH := $(filter-out $(ARCH_EXCLUDED_ARCH_CPP),$(SRC_CPP_ARCH_ALL))
SRC_CPP_ALL := $(SRC_CPP_COMMON) $(SRC_CPP_ARCH)
KERNEL_VERSION_CPP := $(SRC_DIR)/kernel/version.cpp
KERNEL_VERSION_OBJ := $(BUILD_DIR)/kernel/version-$(KERNEL_VERSION).o
KERNEL_VERSION_MARKER := $(BUILD_DIR)/kernel/.version-$(KERNEL_VERSION)
OTHER_KERNEL_VERSION_MARKERS := $(filter-out $(KERNEL_VERSION_MARKER),$(wildcard $(BUILD_DIR)/kernel/.version-*))
SRC_CPP := $(filter-out $(KERNEL_VERSION_CPP),$(SRC_CPP_ALL))
UACPI_C := $(shell find $(SRC_DIR)/third_party/uacpi/source -maxdepth 1 -type f -name '*.c')
SRC_ASM_COMMON_ALL := $(shell find $(SRC_DIR) -path $(SRC_DIR)/arch -prune -o -type f -name '*.S' -print)
SRC_ASM_COMMON := $(filter-out $(ARCH_EXCLUDED_COMMON_ASM),$(SRC_ASM_COMMON_ALL))
SRC_ASM_ARCH_ALL := $(shell find $(SRC_DIR)/arch/$(ARCH) -type f -name '*.S')
SRC_ASM_ARCH := $(filter-out $(ARCH_EXCLUDED_ARCH_ASM),$(SRC_ASM_ARCH_ALL))
SRC_ASM := $(SRC_ASM_COMMON) $(SRC_ASM_ARCH)
OBJ     := $(SRC_CPP:$(SRC_DIR)/%.cpp=$(BUILD_DIR)/%.o) \
           $(UACPI_C:$(SRC_DIR)/%.c=$(BUILD_DIR)/%.o) \
           $(SRC_ASM:$(SRC_DIR)/%.S=$(BUILD_DIR)/%.o) \
           $(KERNEL_VERSION_OBJ) $(BUILTIN_DRIVER_OBJ)
KERNEL_SIMD_CPP ?=
KERNEL_SIMD_OBJ := $(KERNEL_SIMD_CPP:$(SRC_DIR)/%.cpp=$(BUILD_DIR)/%.o)
KERNEL_SIMD_CFLAGS := $(filter-out $(ARCH_NO_SIMD_CFLAGS),$(CFLAGS)) $(ARCH_SIMD_CFLAGS)
ARCH_LAYER_CPP ?=
ARCH_LAYER_ASM ?=
ARCH_LAYER_OBJ := $(ARCH_LAYER_CPP:$(SRC_DIR)/%.cpp=$(BUILD_DIR)/%.o) \
                  $(ARCH_LAYER_ASM:$(SRC_DIR)/%.S=$(BUILD_DIR)/%.o)
ARCH_BOOTSTRAP_CPP ?=
ARCH_BOOTSTRAP_ASM ?=
ARCH_BOOTSTRAP_LINKER_SCRIPT ?=
ARCH_BOOTSTRAP_QEMU_ARGS ?=
ARCH_BOOTSTRAP_SUCCESS ?=
ARCH_BOOTSTRAP_PREVIEW_QEMU_ARGS ?=
ARCH_BOOTSTRAP_TIMEOUT ?= 15s
ARCH_BOOTSTRAP_OBJ := $(ARCH_BOOTSTRAP_CPP:$(SRC_DIR)/%.cpp=$(BUILD_DIR)/bootstrap/%.o) \
                      $(ARCH_BOOTSTRAP_ASM:$(SRC_DIR)/%.S=$(BUILD_DIR)/bootstrap/%.o)
ARCH_BOOTSTRAP_ELF := $(OUT_DIR)/$(ARCH)-bootstrap.elf

# === Default target ===
.PHONY: check-architecture-boundary check-port-complete architecture-layer architecture-bootstrap run-architecture-bootstrap run-architecture-bootstrap-preview check-architecture-bootstrap
check-architecture-boundary:
	@scripts/check-architecture-boundary.sh $(ARCH) $(sort $(dir $(BUILTIN_DRIVER_CPP)))

ifeq ($(ARCH_PORT_COMPLETE),0)
check-port-complete:
	@echo "Architecture $(ARCH) is bootstrap-only; build 'architecture-layer' while completing its platform contracts." >&2
	@exit 1
else
check-port-complete:
	@:
endif

architecture-layer: check-architecture-boundary $(ARCH_LAYER_OBJ)
	@echo "Architecture layer for $(ARCH) compiled successfully"

architecture-bootstrap: check-architecture-boundary $(ARCH_BOOTSTRAP_ELF)
	@echo "Architecture bootstrap for $(ARCH) linked successfully"

run-architecture-bootstrap: architecture-bootstrap
	$(QEMU) $(ARCH_BOOTSTRAP_QEMU_ARGS) -smp $(CPUS) \
		-device loader,file=$(abspath $(ARCH_BOOTSTRAP_ELF)),cpu-num=0

run-architecture-bootstrap-preview: architecture-bootstrap
	@if [[ -z "$(strip $(ARCH_BOOTSTRAP_PREVIEW_QEMU_ARGS))" ]]; then \
		echo "Architecture $(ARCH) does not define a graphical bootstrap preview" >&2; \
		exit 1; \
	fi
	$(QEMU) $(ARCH_BOOTSTRAP_PREVIEW_QEMU_ARGS) -smp $(CPUS) \
		-device loader,file=$(abspath $(ARCH_BOOTSTRAP_ELF)),cpu-num=0

check-architecture-bootstrap: architecture-bootstrap
	@if [[ -z "$(strip $(ARCH_BOOTSTRAP_SUCCESS))" ]]; then \
		echo "Architecture $(ARCH) does not define a bootstrap success marker" >&2; \
		exit 1; \
	fi
	@log_file=$$(mktemp); \
	trap 'rm -f "$$log_file"' EXIT; \
	status=0; \
	timeout $(ARCH_BOOTSTRAP_TIMEOUT) $(QEMU) $(ARCH_BOOTSTRAP_QEMU_ARGS) -smp $(CPUS) \
		-device loader,file=$(abspath $(ARCH_BOOTSTRAP_ELF)),cpu-num=0 \
		>"$$log_file" 2>&1 || status=$$?; \
	cat "$$log_file"; \
	if [[ $$status -ne 0 ]]; then \
		echo "Architecture bootstrap emulator failed with status $$status" >&2; \
		exit $$status; \
	fi; \
	if ! grep -Fq -- "$(ARCH_BOOTSTRAP_SUCCESS)" "$$log_file"; then \
		echo "Architecture bootstrap did not print its success marker." >&2; \
		echo "Emulator: $(QEMU) ($$(command -v $(QEMU) 2>/dev/null || echo unresolved))" >&2; \
		echo "Exit status: $$status; captured bytes: $$(wc -c < "$$log_file")" >&2; \
		echo "Image: $(abspath $(ARCH_BOOTSTRAP_ELF))" >&2; \
		echo "Retry directly with: make ARCH=$(ARCH) run-architecture-bootstrap" >&2; \
		exit 1; \
	fi

# Incomplete ports may compile their declared architecture layer, but no
# common-kernel object may race ahead of the completion gate under parallel
# make.
$(filter-out $(ARCH_LAYER_OBJ),$(OBJ)): | check-port-complete

all: check-architecture-boundary $(TARGET_ELF)

# === Object build rules ===
$(KERNEL_SIMD_OBJ): CFLAGS := $(KERNEL_SIMD_CFLAGS)

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.cpp
	@mkdir -p $(dir $@)
	@echo "[C++] $<"
	$(CXX) $(CFLAGS) -MMD -MP -c $< -o $@

$(KERNEL_VERSION_OBJ): $(KERNEL_VERSION_CPP) $(SRC_DIR)/kernel/version.hpp
	@mkdir -p $(dir $@)
	@echo "[C++] $< ($(KERNEL_VERSION))"
	$(CXX) $(CFLAGS) -DNEUTRINO_KERNEL_VERSION='"$(KERNEL_VERSION)"' -c $< -o $@

$(KERNEL_VERSION_MARKER):
	@mkdir -p $(dir $@)
	@rm -f $(OTHER_KERNEL_VERSION_MARKERS)
	@touch $@

$(BUILD_DIR)/third_party/uacpi/source/%.o: $(SRC_DIR)/third_party/uacpi/source/%.c
	@mkdir -p $(dir $@)
	@echo "[CC]   $<"
	$(C_CC) $(UACPI_CFLAGS) -MMD -MP -c $< -o $@

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.S
	@mkdir -p $(dir $@)
	@echo "[ASM]  $<"
	$(AS) $(ARCH_ASFLAGS) $< -o $@

$(BUILD_DIR)/bootstrap/%.o: $(SRC_DIR)/%.cpp
	@mkdir -p $(dir $@)
	@echo "[BOOT C++] $<"
	$(CXX) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD_DIR)/bootstrap/%.o: $(SRC_DIR)/%.S
	@mkdir -p $(dir $@)
	@echo "[BOOT ASM] $<"
	$(AS) $(ARCH_ASFLAGS) $< -o $@

$(ARCH_BOOTSTRAP_ELF): $(ARCH_BOOTSTRAP_OBJ) $(ARCH_BOOTSTRAP_LINKER_SCRIPT)
	@if [[ -z "$(strip $(ARCH_BOOTSTRAP_LINKER_SCRIPT))" ]]; then \
		echo "Architecture $(ARCH) does not define a bootstrap image" >&2; \
		exit 1; \
	fi
	@mkdir -p $(OUT_DIR)
	@echo "[BOOT LD] $@"
	$(LD) -T $(ARCH_BOOTSTRAP_LINKER_SCRIPT) -nostdlib $(ARCH_LDFLAGS) \
		-o $@ $(ARCH_BOOTSTRAP_OBJ)

$(KERNEL_MODULE_LOADS): Makefile check-live-packages
	@mkdir -p $(dir $@)
	@echo "[MODS] $@"
	@: > $@
	@for module in $(KERNEL_MODULE_NAMES); do \
		printf '%s\n' "$$module" >> $@; \
	done

# === Link kernel ELF ===
$(TARGET_ELF): | check-architecture-boundary check-port-complete
$(TARGET_ELF): $(KERNEL_VERSION_MARKER) $(BUILTIN_DRIVER_MARKER) $(OBJ) $(ARCH_LINKER_SCRIPT)
	@mkdir -p $(OUT_DIR)
	@echo "[LD]   $@"
	$(LD) $(LDFLAGS) -o $@ $(OBJ)
ifeq ($(NEUTRINO_RELEASE),1)
	@echo "[STRIP] $@"
	$(STRIP) --strip-unneeded $@
endif

# === Grab Limine if it's missing ===
LIMINE_DIR := limine

$(LIMINE_DIR):
	@echo "[Limine] Cloning Limine..."
	git clone https://codeberg.org/Limine/Limine.git $(LIMINE_DIR) --branch=v10.x-binary --depth=1
	cd limine
	make -C limine

# === Build bootable UEFI ISO ===
ISO_ROOT := $(OUT_DIR)/iso_root

$(TARGET_ISO): $(TARGET_ELF) $(LIMINE_DIR) $(LIVE_ROOTFS_IMG) force-live-esp
	@echo "[ISO] Building $@"

	rm -rf $(ISO_ROOT)
	mkdir -p $(ISO_ROOT)/boot
	cp -v $(TARGET_ELF) $(ISO_ROOT)/boot/kernel.elf
	cp -v $(LIVE_ROOTFS_IMG) $(ISO_ROOT)/boot/rootfs.img
	cp -v $(LIVE_ESP_IMG) $(ISO_ROOT)/boot/esp.img
	mkdir -p $(ISO_ROOT)/boot/limine
	cp -v $(LIMINE_DIR)/limine-bios.sys $(LIMINE_DIR)/limine-bios-cd.bin $(LIMINE_DIR)/limine-uefi-cd.bin $(ISO_ROOT)/boot/limine/
	
	printf 'timeout: 1\n\n' > $(ISO_ROOT)/limine.conf
	printf '/Neutrino Live\n' >> $(ISO_ROOT)/limine.conf
	printf '    protocol: limine\n' >> $(ISO_ROOT)/limine.conf
	printf '    path: boot():/boot/kernel.elf\n' >> $(ISO_ROOT)/limine.conf
	@if [[ -n "$(strip $(KERNEL_CMDLINE))" ]]; then \
		printf '    cmdline: %s\n' "$(KERNEL_CMDLINE)" >> $(ISO_ROOT)/limine.conf; \
	fi
	printf '    module_path: boot():/boot/rootfs.img\n' >> $(ISO_ROOT)/limine.conf
	printf '    module_cmdline: rootfs\n' >> $(ISO_ROOT)/limine.conf
	printf '    module_path: boot():/boot/esp.img\n' >> $(ISO_ROOT)/limine.conf
	printf '    module_cmdline: esp\n\n' >> $(ISO_ROOT)/limine.conf

	mkdir -p $(ISO_ROOT)/EFI/BOOT
	cp -v $(LIMINE_DIR)/BOOTX64.EFI $(ISO_ROOT)/EFI/BOOT/
	cp -v $(LIMINE_DIR)/BOOTIA32.EFI $(ISO_ROOT)/EFI/BOOT/

	xorriso -as mkisofs -R -r -J -b boot/limine/limine-bios-cd.bin \
        -no-emul-boot -boot-load-size 4 -boot-info-table -hfsplus \
        -apm-block-size 2048 --efi-boot boot/limine/limine-uefi-cd.bin \
        -efi-boot-part --efi-boot-image --protective-msdos-label \
        $(ISO_ROOT) -o $(TARGET_ISO)
	
	$(LIMINE_DIR)/limine bios-install $(TARGET_ISO)

$(TARGET_ISO_RAMFS): $(TARGET_ELF) $(LIMINE_DIR) $(LIVE_ROOTFS_IMG) force-live-esp
	@echo "[ISO] Building $@ (RAMFS)"

	rm -rf $(ISO_ROOT_RAMFS)
	mkdir -p $(ISO_ROOT_RAMFS)/boot
	cp -v $(TARGET_ELF) $(ISO_ROOT_RAMFS)/boot/kernel.elf
	mkdir -p $(ISO_ROOT_RAMFS)/boot/limine
	cp -v $(LIMINE_DIR)/limine-bios.sys $(LIMINE_DIR)/limine-bios-cd.bin $(LIMINE_DIR)/limine-uefi-cd.bin $(ISO_ROOT_RAMFS)/boot/limine/

	cp -v $(LIVE_ROOTFS_IMG) $(ISO_ROOT_RAMFS)/boot/rootfs.img
	cp -v $(LIVE_ESP_IMG) $(ISO_ROOT_RAMFS)/boot/esp.img

	printf 'timeout: 1\n\n' > $(ISO_ROOT_RAMFS)/limine.conf
	printf '/Neutrino Live\n' >> $(ISO_ROOT_RAMFS)/limine.conf
	printf '    protocol: limine\n' >> $(ISO_ROOT_RAMFS)/limine.conf
	printf '    path: boot():/boot/kernel.elf\n' >> $(ISO_ROOT_RAMFS)/limine.conf
	@if [[ -n "$(strip $(KERNEL_CMDLINE))" ]]; then \
		printf '    cmdline: %s\n' "$(KERNEL_CMDLINE)" >> $(ISO_ROOT_RAMFS)/limine.conf; \
	fi
	printf '    module_path: boot():/boot/rootfs.img\n' >> $(ISO_ROOT_RAMFS)/limine.conf
	printf '    module_cmdline: rootfs\n' >> $(ISO_ROOT_RAMFS)/limine.conf
	printf '    module_path: boot():/boot/esp.img\n' >> $(ISO_ROOT_RAMFS)/limine.conf
	printf '    module_cmdline: esp\n' >> $(ISO_ROOT_RAMFS)/limine.conf
	printf '\n' >> $(ISO_ROOT_RAMFS)/limine.conf

	mkdir -p $(ISO_ROOT_RAMFS)/EFI/BOOT
	cp -v $(LIMINE_DIR)/BOOTX64.EFI $(ISO_ROOT_RAMFS)/EFI/BOOT/
	cp -v $(LIMINE_DIR)/BOOTIA32.EFI $(ISO_ROOT_RAMFS)/EFI/BOOT/

	xorriso -as mkisofs -R -r -J -b boot/limine/limine-bios-cd.bin \
        -no-emul-boot -boot-load-size 4 -boot-info-table -hfsplus \
        -apm-block-size 2048 --efi-boot boot/limine/limine-uefi-cd.bin \
        -efi-boot-part --efi-boot-image --protective-msdos-label \
        $(ISO_ROOT_RAMFS) -o $(TARGET_ISO_RAMFS)
	
	$(LIMINE_DIR)/limine bios-install $(TARGET_ISO_RAMFS)

ifeq ($(ARCH),aarch64)
run: run-live
run-live:
	python3 scripts/aarch64-live.py --run
else
run: $(TARGET_ISO) target-disk
	$(QEMU) $(QEMU_COMMON_ARGS) $(QEMU_LIVE_BOOT_ARGS)
run-live: run
endif

.PHONY: run-release
run-release:
	$(MAKE) $(RELEASE_MAKE_ARGS) run

run-installed: target-disk
	$(QEMU) $(QEMU_INSTALLED_ARGS) $(QEMU_INSTALLED_BOOT_ARGS)

# === Run but wait for debugger to attach ===
debug: $(TARGET_ISO) target-disk
	$(QEMU) $(QEMU_COMMON_ARGS) $(QEMU_LIVE_BOOT_ARGS) $(QEMU_DEBUG_ARGS) $(QEMU_DEBUG_WAIT_ARGS)

debug-installed: target-disk
	$(QEMU) $(QEMU_INSTALLED_ARGS) $(QEMU_INSTALLED_BOOT_ARGS) $(QEMU_DEBUG_ARGS) $(QEMU_DEBUG_WAIT_ARGS)

# === Run with -d int, do not wait for debugger to attach ===
debug-nostop: $(TARGET_ISO) target-disk
	$(QEMU) $(QEMU_COMMON_ARGS) $(QEMU_LIVE_BOOT_ARGS) $(QEMU_DEBUG_ARGS)

debug-installed-nostop: target-disk
	$(QEMU) $(QEMU_INSTALLED_ARGS) $(QEMU_INSTALLED_BOOT_ARGS) $(QEMU_DEBUG_ARGS)

# === Utility targets ===
iso: $(TARGET_ISO)
	@echo ISO created at $(TARGET_ISO)

.PHONY: iso-release
iso-release:
	$(MAKE) $(RELEASE_MAKE_ARGS) iso
	@echo Release ISO created at $(RELEASE_OUT_DIR)/neutrino.iso

clean:
	rm -rf $(BUILD_DIR) $(OUT_DIR)

iso-ramfs: $(TARGET_ISO_RAMFS)
	@echo ISO with RAMFS created at $(TARGET_ISO_RAMFS)

.PHONY: userspace-rootfs
userspace-rootfs: live-rootfs

.PHONY: live-rootfs
live-rootfs: $(LIVE_ROOTFS_IMG)
	@echo "Live rootfs ready at $(LIVE_ROOTFS_IMG)"

.PHONY: live-esp
live-esp: $(LIVE_ESP_IMG)
	@echo "Installer ESP image ready at $(LIVE_ESP_IMG)"

.PHONY: force-live-esp
force-live-esp: $(LIVE_ESP_IMG)

.PHONY: userspace-sdk check-live-packages live-package-archives print-live-packages
userspace-sdk:
	$(MAKE) -C userspace ARCH=$(ARCH) NEUTRINO_RELEASE=$(NEUTRINO_RELEASE) newlib-sdk

check-live-packages:
	@$(NEUTRINO_PACKAGES_ROOT)/resolve-package-deps.sh $(LIVE_PACKAGES) >/dev/null

print-live-packages: check-live-packages
	@echo "Requested live packages: $(LIVE_PACKAGES)"
	@echo "Resolved live packages:  $(LIVE_PACKAGE_NAMES)"

live-package-archives: check-live-packages userspace-sdk $(KERNEL_MODULE_LOADS)
	@set -euo pipefail; \
	for package in $(LIVE_PACKAGE_NAMES); do \
		$(MAKE) -C "$(NEUTRINO_PACKAGES_ROOT)/$$package" \
			$(LIVE_PACKAGE_MAKE_ARGS) package; \
		if [[ "$(NEUTRINO_RELEASE)" == 1 ]]; then \
			$(RELEASE_PACKAGE_SCRIPT) \
				"$(NEUTRINO_PACKAGES_ROOT)/$$package/$(PACKAGE_OUT_DIR)/$$package.zip" \
				"$(STRIP)" "$(READELF)"; \
		fi; \
	done

$(LIVE_ROOTFS_IMG): live-package-archives $(NEUTRINO_PACKAGES_ROOT)/build-local-repo.sh $(NEUTRINO_PACKAGES_ROOT)/install-packages-root.sh
	@mkdir -p $(dir $@)
	rm -rf $(LIVE_REPO_DIR) $(LIVE_ROOTFS_STAGE)
	mkdir -p $(LIVE_REPO_DIR) $(LIVE_ROOTFS_STAGE)/packages $(LIVE_ROOTFS_STAGE)/system
	$(NEUTRINO_PACKAGES_ROOT)/build-local-repo.sh $(LIVE_REPO_DIR) $(LIVE_PACKAGE_ZIPS)
	$(NEUTRINO_PACKAGES_ROOT)/install-packages-root.sh $(LIVE_ROOTFS_STAGE) $(LIVE_PACKAGE_ZIPS)
	mkdir -p $(LIVE_ROOTFS_STAGE)/modules
	cp $(KERNEL_MODULE_LOADS) $(LIVE_ROOTFS_STAGE)/modules/loads.txt
	cp -a $(LIVE_REPO_DIR)/. $(LIVE_ROOTFS_STAGE)/packages/
	# The live medium uses an ephemeral RAM write overlay at runtime. Seed it
	# with an explicit valid, empty v4 credential store so init can distinguish
	# intentional bootstrap mode from a missing, truncated, or corrupt database.
	printf '\125\104\124\116\004\000\200\000\000\000\000\000\001\000\000\000\000\000\000\000\001\000\000\000\000\000\000\000\000\000\000\000' > $(LIVE_ROOTFS_STAGE)/system/users.ntd
	rm -f $@
	@set -euo pipefail; \
		staged_bytes=$$(du -sb $(LIVE_ROOTFS_STAGE) | cut -f1); \
		minimum_bytes=$$(numfmt --from=iec "$(LIVE_ROOTFS_SIZE)"); \
		headroom_bytes=$$(numfmt --from=iec "$(LIVE_ROOTFS_HEADROOM)"); \
		required_bytes=$$((staged_bytes + staged_bytes / 4 + headroom_bytes)); \
		quantum=$$((16 * 1024 * 1024)); \
		required_bytes=$$(((required_bytes + quantum - 1) / quantum * quantum)); \
		image_bytes=$$minimum_bytes; \
		if ((required_bytes > image_bytes)); then image_bytes=$$required_bytes; fi; \
		echo "Live rootfs: staged $$staged_bytes bytes, allocating $$image_bytes bytes"; \
		truncate -s $$image_bytes $@
	mkfs.fat -F 32 --mbr=y $@
	mcopy -s -i $@ $(LIVE_ROOTFS_STAGE)/* ::/

$(LIVE_ESP_IMG): $(TARGET_ELF) $(LIMINE_DIR)
	@mkdir -p $(dir $@)
	rm -f $@ $(OUT_DIR)/esp-limine.conf
	truncate -s $(LIVE_ESP_SIZE) $@
	mformat -i $@ -F ::
	mmd -i $@ ::/EFI ::/EFI/BOOT ::/boot
	mcopy -i $@ $(LIMINE_DIR)/BOOTX64.EFI ::/EFI/BOOT/BOOTX64.EFI
	mcopy -i $@ $(TARGET_ELF) ::/boot/kernel.elf
	printf 'timeout: 1\n\n' > $(OUT_DIR)/esp-limine.conf
	printf '/Neutrino\n' >> $(OUT_DIR)/esp-limine.conf
	printf '    protocol: limine\n' >> $(OUT_DIR)/esp-limine.conf
	printf '    path: boot():/boot/kernel.elf\n' >> $(OUT_DIR)/esp-limine.conf
	printf '    cmdline: ROOT=EMMC_0_1\n' >> $(OUT_DIR)/esp-limine.conf
	mcopy -i $@ $(OUT_DIR)/esp-limine.conf ::/limine.conf

.PHONY: target-disk
target-disk: $(TARGET_DISK_IMG)
	@echo "Target disk ready at $(TARGET_DISK_IMG)"

$(TARGET_DISK_IMG):
	truncate -s $(TARGET_DISK_SIZE) $(TARGET_DISK_IMG)

.PHONY: all clean iso iso-release iso-ramfs run run-live run-release run-installed debug debug-installed debug-nostop debug-installed-nostop userspace-rootfs live-rootfs live-esp

# Header changes in shared contracts must rebuild every affected layer.
-include $(OBJ:.o=.d) $(ARCH_LAYER_OBJ:.o=.d) $(ARCH_BOOTSTRAP_OBJ:.o=.d)

.PHONY: arm64-live run-arm64-live check-arm64-userspace
arm64-live:
	python3 scripts/aarch64-live.py
run-arm64-live:
	python3 scripts/aarch64-live.py --run
check-arm64-userspace:
	python3 scripts/aarch64-live.py --check

.PHONY: check-arm64-disk
check-arm64-disk:
	python3 scripts/aarch64-live.py --check --disk-root

.PHONY: arm64-disk run-arm64-disk
arm64-disk:
	python3 scripts/aarch64-live.py --disk-root
run-arm64-disk:
	python3 scripts/aarch64-live.py --run --disk-root --refresh-kernel

# Device drivers may be linked into a development kernel without changing
# their source or advertising loadable-module support for an incomplete port.
define builtin_driver_rule
$(BUILD_DIR)/drivers/external/$(notdir $(1:.cpp=.o)): $(1) $(BUILTIN_DRIVER_MARKER)
	@mkdir -p $$(dir $$@)
	$$(CXX) $$(CFLAGS) -MMD -MP -c $$< -o $$@
endef
$(foreach source,$(BUILTIN_DRIVER_CPP),$(eval $(call builtin_driver_rule,$(source))))

# Changing the selected built-in source list must relink, including removal.
$(BUILTIN_DRIVER_MARKER):
	@mkdir -p $(dir $@)
	@rm -f $(OTHER_BUILTIN_DRIVER_MARKERS)
	@touch $@

# Common entry points. GNU Make options are expressed as NAME=value.
.PHONY: help live packages list-packages show-config
help:
	@echo 'Neutrino build commands'
	@echo '  make live     TARGET=x86_64 PACKAGES="base-system coreutils"'
	@echo '  make run-live TARGET=arm64  PACKAGES="coreutils system-tools"'
	@echo '  make run-live TARGET=arm64 RESOLUTION=1024x768 PACKAGES="coreutils"'
	@echo '  make packages TARGET=arm64 PACKAGES="coreutils"'
	@echo '  make show-config TARGET=arm64 PACKAGES="coreutils"'
	@echo '  make list-packages         List available package names'
	@echo '  make print-live-packages   Show selected packages and dependencies'
	@echo '  make run-arm64-disk        Refresh kernel and boot the existing ARM disk'
	@echo 'Targets: x86_64 (default), aarch64 / arm64 (development port)'
	@echo 'CPUS=4 sets QEMU CPU count for either target (1–16).'
	@echo 'PACKAGES is optional; each target has its own default package set.'
	@echo 'ARCH and LIVE_PACKAGES remain supported. x86 release builds: make iso-release.'

ifeq ($(ARCH),aarch64)
live: arm64-live
packages:
	python3 scripts/aarch64-live.py --packages-only
else
live: iso
packages: live-package-archives
endif

list-packages:
	@python3 -c 'from pathlib import Path; print("\n".join(sorted(p.parent.parent.name for p in Path("$(NEUTRINO_PACKAGES_ROOT)").glob("*/package/manifest.toml"))))'

show-config: print-live-packages
	@echo "Target:                 $(ARCH)"
	@echo "Kernel compiler:        $(CXX)"
	@echo "Image:                  $(TARGET_ISO)"
	@echo "QEMU CPUs:              $(CPUS)"
	@echo "Port complete:          $(ARCH_PORT_COMPLETE)"
ifeq ($(ARCH),aarch64)
	@echo "Requested resolution:   $(if $(strip $(AARCH64_RESOLUTION)),$(AARCH64_RESOLUTION),automatic)"
endif

.PHONY: check-build-interface
check-build-interface:
	python3 tests/test_build_interface.py
