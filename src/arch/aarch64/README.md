# AArch64 development port

Neutrino now boots on QEMU `virt` through Limine/UEFI into the normal init,
login screen, service manager, and shell. USB boot-keyboard input works through
xHCI. The image includes ARM64 builds of base-system, coreutils, system-tools,
and text-tools, including the Newlib C utilities. Both a live RAM root with a
write overlay and a directly writable AHCI root are tested.

This remains a development port (`ARCH_PORT_COMPLETE := 0`), with up to 16
CPUs supported on QEMU virt through Limine’s multiprocessor handoff.
The explicit development targets override the full-build gate without claiming
complete board support. The implementation currently assumes QEMU virt's
PL011, PL031 and GICv3 addresses; native dynamic kernel module relocations
and broader device support remain. Limine owns firmware/PSCI CPU startup;
the kernel installs a private stack, translation tables, exception vectors,
FP/SIMD access, GIC redistributor and scheduler timer on each secondary CPU.
APs leave bootloader memory before allocator initialization and begin
scheduling only after the boot CPU releases them.
An e1000e adapter is attached to QEMU user-mode networking. Override its MAC
with `QEMU_NET_MAC` (default `52:54:00:12:34:56`). The same architecture-neutral
driver source used by the x86 loadable module is built into this development
kernel. Its link, raw transmit, and raw receive paths are verified by an ARP
round trip. Architecture-specific module relocation remains separate work;
this image does not load ARM64 kernel modules. Higher-level network services
and display acceleration are not included in this initial image.
See `docs/driver-portability.md` for the shared driver-service boundary.

## Build and run

Install the `aarch64-linux-gnu-` GCC/binutils cross-toolchain, QEMU AArch64,
`xorriso`, `dosfstools`, and `mtools`. Provide the upstream Newlib checkout at
`userspace/deps/newlib-cygwin`. Despite the cross-toolchain's Linux target name,
the kernel and userspace remain freestanding and link without host libraries.
The default UEFI firmware is `/usr/share/edk2/aarch64/QEMU_EFI.fd`; override it
with `AARCH64_UEFI`. `QEMU_AARCH64` overrides the emulator executable.

```sh
make live TARGET=arm64
make run-live TARGET=arm64
# Four CPUs by default; choose 1–16 with CPUS.
make run-live TARGET=arm64 CPUS=8
# Optional custom set; base-system is included through package dependencies.
make live TARGET=arm64 PACKAGES="coreutils text-tools"
```

Request a display mode with `RESOLUTION=1024x768` on the Make commands.
The direct script accepts `--resolution 1024x768` or the
`AARCH64_RESOLUTION=1024x768` environment variable. This sets the Limine
kernel framebuffer mode in both RAM-root and disk-root boot images; it is
not a runtime mode switch. `--reuse-image` cannot change a mode stored in an
existing ISO. `--refresh-kernel --disk-root` can regenerate the boot ISO with
a different resolution while preserving disk contents.

The default ramfb UEFI firmware advertises 640x480, 800x600 and 1024x768.
Other firmware can advertise additional modes. Limine falls back when a
requested mode is unavailable, so specifying a larger size alone does not
add a new hardware/firmware mode. Omitting the option retains automatic mode
selection. Resolution selection applies to the production live/disk launcher;
the firmware-less architecture bootstrap preview still uses its fixed mode.

The original `arm64-live` and `run-arm64-live` aliases remain supported.
The live image is `out-aarch64/neutrino.iso`. Log in as `root` using the QEMU
window's keyboard. Like the x86 live medium, it has an explicit empty first-boot
credential store. Live filesystem changes remain in the RAM overlay.

To build a writable AHCI root instead:

```sh
make arm64-disk
make run-arm64-disk
```

The generated disk is `out-aarch64/rootfs-disk.img`, booted by
`out-aarch64/neutrino-disk.iso`. `run-arm64-disk` refreshes the boot kernel while preserving the root disk, so
filesystem changes survive QEMU restarts. **Rebuilding with `arm64-disk` replaces the generated
root disk.** These targets use their own images and build directories; the
x86 kernel package is separate.

## Production userspace checks

```sh
make check-arm64-userspace
make check-arm64-disk
```

Both checks verify the requested CPU count is online, boot the production
kernel, mount FAT, load a native PIE ELF as
PID 1, and verify EL0 syscalls, demand paging, unmapping, timer preemption,
sleep, thread creation/join, per-thread TLS, SIMD preservation, filesystem
write/read/sync/remove, and e1000e transmit/receive through a raw ARP exchange. The disk check additionally reads a saved marker from
the disk image on the host after QEMU exits. Results are captured in
`out-aarch64/userspace-check.log`. Each check has a 60-second emulator deadline.
The test images use a separate root and a dedicated test init; they do not
replace the normal login image or its writable disk. A child application
creates 32 CPU-bound threads and verifies that every CPU accrues EL0 ticks,
that every thread joins, and that FP/SIMD state survives preemption.
Use `make check-arm64-userspace CPUS=1` to check single-core behavior.

## Architecture bootstrap

Build the implemented layer with:

```sh
make ARCH=aarch64 architecture-layer
```

Build the small firmware-less QEMU bootstrap image with:

```sh
make ARCH=aarch64 architecture-bootstrap
```

It uses the production entry path, transitions a QEMU launch from EL2 to EL1
when necessary, and writes an early banner to the `virt` machine's PL011 UART.
It also installs `VBAR_EL1`, executes a `BRK`, and reports only after the saved
context has returned successfully through `ERET`. It then programs GICv3 and
the virtual timer and verifies a PPI wakes the CPU from `WFI`.
Before those interrupt tests, it enables the MMU, switches between two ASID-tagged
`TTBR0_EL1` roots, and validates a targeted TLB invalidation after remapping a
4 KiB leaf. It also enters EL0 on dedicated user code and stack pages, executes
an `SVC`, validates the AArch64 syscall argument registers, and verifies the
result returned through `x0`.
The bootstrap also discovers QEMU's `etc/ramfb` fw_cfg file, configures an
800x600 XRGB8888 framebuffer through fw_cfg DMA, and draws a status panel with
the same architecture-neutral pixel and bitmap-glyph renderer used by the full
kernel console. The automated check runs headless but verifies foreground
glyph pixels before reporting success.
Run it with `make ARCH=aarch64 run-architecture-bootstrap`; the QEMU-specific
bootstrap exits through semihosting after printing because the exception and
interrupt paths remain gated.
Run `make ARCH=aarch64 run-architecture-bootstrap-preview` to open QEMU's
graphical display and keep the rendered framebuffer visible until QEMU is
closed.
For a bounded automated smoke test, run
`make ARCH=aarch64 check-architecture-bootstrap`. The check allows up to 15
seconds for cold emulator startup and prints the resolved QEMU command and
captured-output details if the banner is not observed.

The expected tools are `aarch64-linux-gnu-gcc`, `g++`, `as`, `ld`, `objcopy`,
`strip`, `readelf`, and `gdb`.

Production lower-EL synchronous exceptions now dispatch SVC64 calls through
the same architecture-neutral syscall table as x86-64. The userspace wrappers
use `x8` for the call number, `x0` through `x5` for arguments, and `x0` for the
result. Exception return reloads the selected task's kernel stack, allowing a
syscall or timer interrupt to reschedule safely.

The production entry explicitly selects SP_EL1 before assigning user SP_EL0.
Lower-EL instruction/data aborts feed the shared VM fault handler, including
anonymous pages and automatic stack growth. The architectural virtual timer
provides scheduler ticks; exception return uses the selected task's kernel
stack. ELF machine and relocation IDs are selected through platform contracts.

The port keeps its completion gate closed while the remaining platform
contracts and broader device support are incomplete.


Wall time is seeded from QEMU virt's PL031 RTC through
`platform/wall_clock.hpp`; x86 implements the same contract with CMOS.
The core owns calendar conversion and tick advancement. The ARM provider
maps the RTC through shared MMIO services and checks the PrimeCell identity
and enable bit before reading it. A missing RTC leaves monotonic time usable;
wall-time reads then return failure without logging on each call.

`python3 tests/test_timekeeping.py` checks calendar rollover, fractional tick
carry, unavailable-clock logging behavior, and PL031 validation on the host.
The production ARM64 userspace check also verifies RTC initialization,
repeated reads, wall-time advancement and the realtime syscall.

The live launcher defaults to `-cpu neoverse-n2,sve=off`, which exposes RNDR to
Neutrino's existing ARM entropy provider. SVE stays disabled because task
context switches currently preserve FP/SIMD state only. The older Cortex-A72
profile has no RNDR and cannot supply the secure randomness needed by HTTPS
and credential generation. `AARCH64_CPU=cortex-a72` remains available for
baseline CPU testing; the secure-random check is expected to fail there.

QEMU implements [RNDR through its guest random interface](https://github.com/qemu/qemu/blob/master/target/arm/helper.c).
That interface [uses cryptographic randomness by default](https://github.com/qemu/qemu/blob/master/util/guest-random.c);
QEMU's deterministic `-seed` mode must not be used for secrets. These are VM
entropy semantics, not a claim that every physical ARM64 CPU implements RNDR.

`python3 tests/test_secure_random.py` checks missing and exhausted entropy
sources, transient failures, and partial-word fills without weakening failure
behavior. The production ARM64 userspace check tests two 513-byte fills through
the actual random syscall. After updating the launcher, restart QEMU with the
normal `make run-live TARGET=arm64 PACKAGES="..."` command to use the new CPU.
