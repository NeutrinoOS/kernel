# Driver portability contract

The intended dependency direction is:

```text
Device driver -> shared kernel driver services -> selected platform mechanisms
```

A driver owns register definitions, descriptor layouts, protocol state, and
hardware quirks. It must not select a CPU architecture, execute privileged
instructions, format APIC/GIC messages, or assume that a DMA address is a CPU
pointer. Rebuilding the same source should be sufficient when the target
platform supplies the device's required mechanisms.

## Shared services

`src/drivers/device.hpp` provides:

- zeroed, page-aligned coherent DMA buffers with separate CPU and device
  addresses, address-width validation, and explicit release after stopping DMA;
- device-publication and consumption barriers for DMA ownership transitions;
- kernel-lifetime uncached MMIO mappings without driver-selected virtual ranges;
- ordered 32-bit little-endian register accesses.

`pci::enable_msi_current_cpu()` asks the platform for a valid MSI message. It
returns false without programming the device when routing is unavailable.
The old explicit-destination API remains for existing x86 module binaries,
but its message encoding also belongs to the selected platform.

`platform::cpu` supplies CPU relaxation and interrupt-state primitives.
Polling through the scheduler is an existing portable alternative to MSI.

The current x86 PC and QEMU virt implementations provide coherent,
identity-mapped PCI DMA. **A memory barrier does not provide cache coherency.**
A new board with noncoherent DMA or an enabled IOMMU must supply the appropriate
mapping/coherency mechanism or reject the request. Streaming DMA, IOMMU domain
management, MMIO unmapping, and GIC ITS/LPI allocation are not implemented by
this initial surface. Current platform MMIO backends target little-endian CPUs.

## Build and loading

External module packages can include
`neutrino-packages/userspace-support/kernel-module.mk`. It obtains the selected
port's compiler and flags and gives ARM64 builds separate output directories.
The same device source builds with `ARCH=x86_64` or `ARCH=aarch64`.
Architecture-boundary checks reject direct architecture includes and inline
assembly in selected external driver sources as well as common kernel code.

For development kernels, `BUILTIN_DRIVER_CPP` accepts shared driver sources
outside the kernel tree. This changes linkage, not driver behavior. Selection
changes force a relink, including removal. The ARM64 development image uses
this mechanism for e1000e while native relocatable kernel-module loading remains
unfinished. Compiling an ARM64 `.ko` does not imply that it can yet be loaded.

## First validated consumer

The e1000e source uses these services without CPU-specific includes, assembly,
or architecture conditionals. It builds from the same source as an x86-64
loadable module and an ARM64 built-in driver. Its CPU and bus addresses remain
separate throughout ring/buffer setup and teardown.

`make check-arm64-userspace` and `make check-arm64-disk` open the network device
from EL0, send an ARP request to QEMU's gateway, and validate the reply. This
exercises device initialization, DMA descriptor publication, payload transfer,
completion consumption, and delivery through the network descriptor API.
The x86 loadable-module path is also boot-tested.

Other drivers should migrate onto this surface as their hardware paths are
validated. Removing architecture includes alone is insufficient: MMIO ordering,
DMA coherency/addressing, endianness, and interrupt routing must all retain their
actual semantics. The kernel's own module relocator is a separate architecture
mechanism and is not part of device-driver logic.
