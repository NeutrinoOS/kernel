#include "drivers/device.hpp"

#include "kernel/memory/physical_allocator.hpp"
#include "kernel/sync.hpp"
#include "lib/mem.hpp"
#include "platform/device.hpp"
#include "platform/memory.hpp"

namespace {
constexpr uint64_t kPageSize = 4096;
constexpr uint64_t kMappingBase = 0xffffe60000000000ull;
constexpr uint64_t kMappingSize = 128ull * 1024 * 1024;
uint64_t g_mapping_used = 0;
sync::SpinLock g_mapping_lock;
}

namespace driver {

bool allocate_dma(const pci::PciDevice& device, size_t pages, DmaBuffer& output,
                   uint8_t address_bits) {
    if (output.data != nullptr || output.allocation != 0 || pages == 0 ||
        pages > SIZE_MAX / kPageSize || address_bits == 0 || address_bits > 64) return false;
    const size_t size = pages * kPageSize;
    const uint64_t physical = memory::alloc_kernel_block_pages(pages);
    if (physical == 0) return false;
    const uint16_t requester = (static_cast<uint16_t>(device.bus) << 8) |
                               (static_cast<uint16_t>(device.slot) << 3) | device.function;
    uint64_t bus_address = 0;
    if (!platform::device::map_coherent_dma(requester, physical, size, bus_address)) {
        memory::free_kernel_block(physical);
        return false;
    }
    const uint64_t maximum = address_bits == 64 ? UINT64_MAX : (1ull << address_bits) - 1;
    void* data = paging_phys_to_virt(physical);
    if (data == nullptr || bus_address > maximum || size - 1 > maximum - bus_address) {
        platform::device::unmap_coherent_dma(requester, bus_address, size);
        memory::free_kernel_block(physical);
        return false;
    }
    memset(data, 0, size);
    output = {data, bus_address, size, physical, requester};
    return true;
}

void release_dma(DmaBuffer& buffer) {
    if (buffer.allocation == 0) return;
    platform::device::unmap_coherent_dma(buffer.requester, buffer.device_address, buffer.size);
    memory::free_kernel_block(buffer.allocation);
    buffer = {};
}

void dma_publish() { platform::device::dma_publish(); }
void dma_consume() { platform::device::dma_consume(); }
uint32_t read_mmio32(const volatile void* address) {
    return platform::device::read_mmio32(address);
}
void write_mmio32(volatile void* address, uint32_t value) {
    platform::device::write_mmio32(address, value);
}

volatile void* map_mmio(uint64_t physical, size_t length) {
    if (length == 0 || length > UINT64_MAX - physical) return nullptr;
    const uint64_t offset = physical & (kPageSize - 1);
    if (length > UINT64_MAX - offset - (kPageSize - 1)) return nullptr;
    const uint64_t bytes = (length + offset + kPageSize - 1) & ~(kPageSize - 1);
    const uint64_t base = physical - offset;
    sync::IrqLockGuard guard(g_mapping_lock);
    if (bytes > kMappingSize - g_mapping_used) return nullptr;
    const uint64_t virtual_base = kMappingBase + g_mapping_used;
    for (uint64_t mapped = 0; mapped < bytes; mapped += kPageSize) {
        if (!paging_map_page(virtual_base + mapped, base + mapped,
                              PAGE_FLAG_WRITE | PAGE_FLAG_WRITE_THROUGH | PAGE_FLAG_CACHE_DISABLE | PAGE_FLAG_NO_EXECUTE)) {
            for (uint64_t rollback = 0; rollback < mapped; rollback += kPageSize) {
                uint64_t ignored = 0;
                paging_unmap_page(virtual_base + rollback, ignored);
            }
            return nullptr;
        }
    }
    g_mapping_used += bytes;
    return reinterpret_cast<volatile void*>(virtual_base + offset);
}

}  // namespace driver
