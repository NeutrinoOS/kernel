#pragma once

#include <stddef.h>
#include <stdint.h>
#include "drivers/pci/pci.hpp"

namespace driver {

// CPU and bus addresses are deliberately separate. Allocation metadata belongs
// to the kernel; drivers must not decode it or turn bus addresses into pointers.
struct DmaBuffer {
    void* data;
    uint64_t device_address;
    size_t size;
    uint64_t allocation;
    uint16_t requester;
};

// Page-aligned, zeroed memory coherent with this device. Fails if the platform
// cannot provide the requested semantics/address width. Output must be empty.
bool allocate_dma(const pci::PciDevice& device, size_t pages, DmaBuffer& output,
                   uint8_t address_bits = 64);
// Caller must first stop all device access to this buffer.
void release_dma(DmaBuffer& buffer);
void dma_publish();
void dma_consume();

// Kernel-lifetime, uncached device mapping; no driver-selected virtual address.
volatile void* map_mmio(uint64_t physical, size_t length);
// Ordered 32-bit little-endian device-register accesses.
uint32_t read_mmio32(const volatile void* address);
void write_mmio32(volatile void* address, uint32_t value);

}  // namespace driver
