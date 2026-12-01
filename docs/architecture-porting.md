# Architecture porting contract

The dependency direction is:

```text
OS core and drivers -> platform contracts -> selected architecture
```

OS code must not include `arch/<name>/...` directly. Public, fully portable
contracts live in `src/platform`. Contracts whose data layout is necessarily
architecture-defined include a matching header from `arch/<name>/arch_contract`
through the selected architecture's include path.

## Adding an architecture

For an `aarch64` port, begin with `src/arch/aarch64/` and provide:

- `arch.mk`, containing the cross-toolchain prefix, compiler flags, assembler,
  linker script, and complete emulator base arguments for both build and run;
- `port.contract`, listing every source or header that collectively implements
  the platform contract for that port (one path relative to the architecture
  directory per line);
- `linker.ld` and `entry.cpp`, with `kernel_main` transferring control to the
  architecture-independent `kernel_core_main`;
- implementations of the CPU, I/O, paging, feature/FPU, interrupt, syscall,
  per-CPU, local interrupt-controller, SMP, privilege-transition, cache-policy,
  and thread-register contracts exposed under `src/platform`;
- any interrupt, syscall, and secondary-CPU assembly entry stubs required by
  the architecture.

The generic build automatically compiles only `src/arch/$(ARCH)`. Set
`ARCH_EXCLUDED_COMMON_CPP` or `ARCH_EXCLUDED_COMMON_ASM` in `arch.mk` for
hardware-specific common sources that do not apply to the new target. This is
expected for legacy PC drivers on non-PC systems.
Bootstrap-only architecture sources can likewise be kept out of the production
image with `ARCH_EXCLUDED_ARCH_CPP` and `ARCH_EXCLUDED_ARCH_ASM`.

An architecture may set `ARCH_PORT_COMPLETE := 0` while it is being brought
up. In that state, `make ARCH=<name> architecture-layer` compiles only the
port's declared `ARCH_LAYER_CPP` and `ARCH_LAYER_ASM` sources, while full
kernel targets fail before compiling common kernel objects. This keeps partial
ports testable without advertising a kernel that cannot boot correctly.

## AArch64 status

`src/arch/aarch64` is an active production-kernel port using the
`aarch64-linux-gnu-` GCC/binutils cross-toolchain in freestanding mode. Its
entry point, linker layout, EL1 CPU primitives, architectural timer, memory
operations, EL1 translation/TLB primitives, exception vectors, GICv3
interrupt dispatch, FP/SIMD state, per-CPU storage, saved user contexts,
EL0 return, userspace thread-pointer access, and allocator-backed TTBR0/TTBR1
page tables compile independently. The full production kernel links and boots
under QEMU `virt` with Limine/UEFI and ramfb. It brings up the generic console,
GICv3, ACPI tables, physical allocator, monotonic timer, and MCFG/ECAM PCI
enumeration, then mounts either a live RAM root or a writable AHCI root and starts the
normal init, login, service manager, and shell with USB keyboard input. Native
Newlib utilities are included. Production userspace checks cover demand
paging, timer preemption, TLS, SIMD contexts, and filesystem operations; the
AHCI check verifies persisted data from the host. The port remains gated
pending PSCI secondary-CPU startup and broader platform validation. SVC64 entry, shared syscall
dispatch, safe rescheduling return, and the userspace register ABI are already
implemented; the bootstrap validates an EL0 SVC argument/result round trip.

Run `make ARCH=<name> check-architecture-boundary` before compiling. The check
verifies that architecture's declared port surface and rejects direct
architecture includes in the OS layer, including relative include paths. It
also rejects inline assembly outside `src/arch`, ensuring that the common
sources remain parsable by a different architecture's compiler. The manifest
is deliberately owned by the port: an AArch64 implementation does not have to
copy x86's internal filenames or directory layout.

## Address-space boundary

OS code uses `AddressSpaceHandle` and the address-space operations in
`src/platform/memory.hpp`. Handles are opaque: the selected architecture owns
root-table addresses, context tags, switching, and TLB invalidation.
`paging_kernel_address_space()` returns the stable kernel/boot context, even
when a user task is running. It does not read the current CPU's context.
Mapping, resolution, flags, and permission operations take an explicit handle;
operations without a handle retain their existing kernel-mapping semantics.

The task's `address_space` handle is distinct from `address_space_owner`, the
reference-counted OS object shared by threads. The VM, loader, scheduler, and
syscall layers pass handles without decoding architecture register layouts.
Native register names remain inside `src/arch/x86_64`; the boundary check
rejects them in common code and platform contracts.

## Remaining separation work

Boot orchestration still selects legacy-PC services in the OS core, and some
platform contracts retain x86 terminology for interrupt and segment setup.
Move hardware sequencing into platform glue and replace those names with
semantic contracts as independently validated slices. The AArch64 production
port remains gated pending secondary-CPU startup and broader platform validation.

## Production bring-up checks

`make arm64-live` builds the single-core QEMU virt image, and
`make run-arm64-live` opens it with ramfb and a USB keyboard. The separate
`arm64-disk` and `run-arm64-disk` targets provide a writable AHCI root.
`make check-arm64-userspace` and `make check-arm64-disk` boot native test init
programs through the production loader and VM. See
`src/arch/aarch64/README.md` for requirements and image lifecycle details.

Device-driver services and external-module build selection are described in
[driver-portability.md](driver-portability.md). Device sources consume shared
DMA, MMIO, and PCI interrupt services; architecture-specific module relocation
is independent of their device behavior.
