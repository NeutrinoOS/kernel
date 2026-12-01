#include "serial.hpp"

#include <stddef.h>
#include <stdint.h>

#include "platform/cpu.hpp"
#include "platform/io.hpp"

namespace {

constexpr uint16_t COM1_PORT = 0x3F8;

bool g_initialized = false;

}  // namespace

namespace serial {

void init() {
    if (g_initialized) {
        return;
    }

    platform::io::write8(COM1_PORT + 1, 0x00);  // disable interrupts
    platform::io::write8(COM1_PORT + 3, 0x80);  // enable DLAB
    platform::io::write8(COM1_PORT + 0, 0x03);  // divisor low (38400 baud)
    platform::io::write8(COM1_PORT + 1, 0x00);  // divisor high
    platform::io::write8(COM1_PORT + 3, 0x03);  // 8 bits, no parity, one stop
    platform::io::write8(COM1_PORT + 2, 0xC7);  // enable FIFO, clear
    platform::io::write8(COM1_PORT + 4, 0x0B);  // IRQs enabled, RTS/DSR set

    g_initialized = true;
}

void write_char(char c) {
    if (!g_initialized) {
        init();
    }

    if (c == '\n') {
        write_char('\r');
    }

    while ((platform::io::read8(COM1_PORT + 5) & 0x20) == 0) {
        platform::cpu::relax();
    }
    platform::io::write8(COM1_PORT, static_cast<uint8_t>(c));
}

void write(const char* data, size_t len) {
    for (size_t i = 0; i < len; ++i) {
        write_char(data[i]);
    }
}

void write_string(const char* str) {
    if (str == nullptr) {
        return;
    }
    while (*str) {
        write_char(*str++);
    }
}

size_t read(char* buffer, size_t len) {
    if (buffer == nullptr || len == 0) {
        return 0;
    }
    size_t read_count = 0;
    while (read_count < len) {
        if ((platform::io::read8(COM1_PORT + 5) & 0x01) == 0) {
            break;
        }
        buffer[read_count++] =
            static_cast<char>(platform::io::read8(COM1_PORT));
    }
    return read_count;
}

bool data_available() {
    return (platform::io::read8(COM1_PORT + 5) & 0x01) != 0;
}

}  // namespace serial
