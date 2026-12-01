#include "platform/io.hpp"

namespace platform::io {

void wait() {
    asm volatile("outb %0, %1" : : "a"(static_cast<uint8_t>(0)), "Nd"(0x80));
}

void write8(uint16_t port, uint8_t value) {
    asm volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}

uint8_t read8(uint16_t port) {
    uint8_t value;
    asm volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

void write16(uint16_t port, uint16_t value) {
    asm volatile("outw %0, %1" : : "a"(value), "Nd"(port));
}

uint16_t read16(uint16_t port) {
    uint16_t value;
    asm volatile("inw %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

void write32(uint16_t port, uint32_t value) {
    asm volatile("outl %0, %1" : : "a"(value), "Nd"(port));
}

uint32_t read32(uint16_t port) {
    uint32_t value;
    asm volatile("inl %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

void read16_string(uint16_t port, void* buffer, size_t word_count) {
    auto* destination = static_cast<uint16_t*>(buffer);
    asm volatile("cld; rep insw"
                 : "+D"(destination), "+c"(word_count)
                 : "d"(port)
                 : "memory");
}

void write16_string(uint16_t port, const void* buffer, size_t word_count) {
    const auto* source = static_cast<const uint16_t*>(buffer);
    asm volatile("cld; rep outsw"
                 : "+S"(source), "+c"(word_count)
                 : "d"(port)
                 : "memory");
}

}  // namespace platform::io
