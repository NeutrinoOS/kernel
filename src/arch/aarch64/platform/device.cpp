#include "platform/device.hpp"

namespace platform::device {

bool processor_msi(uint32_t, uint8_t, MsiMessage&) {
    // GICv3 ITS/LPI allocation is not implemented. Callers may use polling;
    // an APIC message must never be programmed into a device on this platform.
    return false;
}

bool current_cpu_msi(uint8_t vector, MsiMessage& message) {
    return processor_msi(0, vector, message);
}

// Current PC and QEMU virt PCI platforms use coherent, identity-mapped DMA
// without an enabled IOMMU. A new platform must implement its own domain and
// cache-coherency guarantees here; ordering alone cannot make DMA coherent.
bool map_coherent_dma(uint16_t, uint64_t physical, size_t, uint64_t& address) {
    address = physical;
    return true;
}
void unmap_coherent_dma(uint16_t, uint64_t, size_t) {}
void dma_publish() { asm volatile("dmb oshst" ::: "memory"); }
void dma_consume() { asm volatile("dmb oshld" ::: "memory"); }
uint32_t read_mmio32(const volatile void* address) {
    const uint32_t value = *static_cast<const volatile uint32_t*>(address);
    asm volatile("dmb oshld" ::: "memory");
    return value;
}
void write_mmio32(volatile void* address, uint32_t value) {
    asm volatile("dmb oshst" ::: "memory");
    *static_cast<volatile uint32_t*>(address) = value;
}

}  // namespace platform::device
