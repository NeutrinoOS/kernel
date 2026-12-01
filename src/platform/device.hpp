#pragma once

#include <stddef.h>
#include <stdint.h>

// Mechanisms owned by the selected platform. Device drivers consume the
// shared drivers/device.hpp services rather than formatting native messages.
namespace platform::device {
struct MsiMessage {
    uint64_t address;
    uint32_t data;
};
bool processor_msi(uint32_t processor_id, uint8_t vector, MsiMessage& message);
bool current_cpu_msi(uint8_t vector, MsiMessage& message);
bool map_coherent_dma(uint16_t requester, uint64_t physical, size_t length,
                       uint64_t& device_address);
void unmap_coherent_dma(uint16_t requester, uint64_t device_address, size_t length);
void dma_publish();
void dma_consume();
uint32_t read_mmio32(const volatile void* address);
void write_mmio32(volatile void* address, uint32_t value);
}  // namespace platform::device
