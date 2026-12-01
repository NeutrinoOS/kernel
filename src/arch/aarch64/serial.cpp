#include "drivers/serial/serial.hpp"

#include "platform/cpu.hpp"
#include "serial_platform.hpp"

namespace {

constexpr uintptr_t kPl011Base = 0x09000000;
constexpr uintptr_t kData = kPl011Base;
constexpr uintptr_t kFlags = kPl011Base + 0x18;
constexpr uint32_t kReceiveEmpty = 1u << 4;
constexpr uint32_t kTransmitFull = 1u << 5;
uintptr_t g_mmio_offset = 0;
bool g_mmio_available = false;

volatile uint32_t& register_at(uintptr_t address) {
    return *reinterpret_cast<volatile uint32_t*>(address + g_mmio_offset);
}

}  // namespace

namespace serial {

void init() {
    // QEMU virt exposes its primary PL011 preconfigured for the serial
    // backend. Avoid changing its divisor while early boot may be logging.
}

void write_char(char character) {
    if (!g_mmio_available) {
        return;
    }
    if (character == '\n') {
        write_char('\r');
    }
    while ((register_at(kFlags) & kTransmitFull) != 0) {
        platform::cpu::relax();
    }
    register_at(kData) = static_cast<uint32_t>(character);
}

void write(const char* data, size_t length) {
    if (data == nullptr) {
        return;
    }
    for (size_t index = 0; index < length; ++index) {
        write_char(data[index]);
    }
}

void write_string(const char* string) {
    if (string == nullptr) {
        return;
    }
    while (*string != '\0') {
        write_char(*string++);
    }
}

size_t read(char* buffer, size_t length) {
    if (buffer == nullptr || !g_mmio_available) {
        return 0;
    }
    size_t count = 0;
    while (count < length && data_available()) {
        buffer[count++] = static_cast<char>(register_at(kData) & 0xffu);
    }
    return count;
}

bool data_available() {
    return g_mmio_available &&
           (register_at(kFlags) & kReceiveEmpty) == 0;
}

}  // namespace serial

namespace aarch64::serial_platform {

void set_mmio_offset(uint64_t offset) {
    g_mmio_offset = static_cast<uintptr_t>(offset);
    g_mmio_available = true;
}

}  // namespace aarch64::serial_platform
