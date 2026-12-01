#pragma once

#include <stddef.h>
#include <stdint.h>

namespace platform::io {

void wait();
void write8(uint16_t port, uint8_t value);
uint8_t read8(uint16_t port);
void write16(uint16_t port, uint16_t value);
uint16_t read16(uint16_t port);
void write32(uint16_t port, uint32_t value);
uint32_t read32(uint16_t port);
void read16_string(uint16_t port, void* buffer, size_t word_count);
void write16_string(uint16_t port, const void* buffer, size_t word_count);

}  // namespace platform::io
