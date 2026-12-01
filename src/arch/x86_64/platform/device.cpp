#include "platform/device.hpp"
#include "arch/x86_64/lapic.hpp"

namespace platform::device {

bool processor_msi(uint32_t destination, uint8_t vector, MsiMessage& message) {
    if (destination > 255 || vector < 32) return false;
    message = {0xfee00000ull | (static_cast<uint64_t>(destination) << 12), vector};
    return true;
}

bool current_cpu_msi(uint8_t vector, MsiMessage& message) {
    return processor_msi(lapic::id(), vector, message);
}

// Current PC and QEMU virt PCI platforms use coherent, identity-mapped DMA
// without an enabled IOMMU. A new platform must implement its own domain and
// cache-coherency guarantees here; ordering alone cannot make DMA coherent.
bool map_coherent_dma(uint16_t, uint64_t physical, size_t, uint64_t& address) {
    address = physical;
    return true;
}
void unmap_coherent_dma(uint16_t, uint64_t, size_t) {}
void dma_publish() { asm volatile("sfence" ::: "memory"); }
void dma_consume() { asm volatile("lfence" ::: "memory"); }
uint32_t read_mmio32(const volatile void* address) {
    const uint32_t value = *static_cast<const volatile uint32_t*>(address);
    asm volatile("" ::: "memory");
    return value;
}
void write_mmio32(volatile void* address, uint32_t value) {
    asm volatile("sfence" ::: "memory");
    *static_cast<volatile uint32_t*>(address) = value;
}

}  // namespace platform::device
