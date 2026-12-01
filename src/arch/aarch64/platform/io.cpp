#include "platform/io.hpp"

namespace {

[[noreturn]] void unsupported_port_io() {
    __builtin_trap();
}

}  // namespace

namespace platform::io {

void wait() {}
void write8(uint16_t, uint8_t) { unsupported_port_io(); }
uint8_t read8(uint16_t) { unsupported_port_io(); }
void write16(uint16_t, uint16_t) { unsupported_port_io(); }
uint16_t read16(uint16_t) { unsupported_port_io(); }
void write32(uint16_t, uint32_t) { unsupported_port_io(); }
uint32_t read32(uint16_t) { unsupported_port_io(); }
void read16_string(uint16_t, void*, size_t) { unsupported_port_io(); }
void write16_string(uint16_t, const void*, size_t) { unsupported_port_io(); }

}  // namespace platform::io
