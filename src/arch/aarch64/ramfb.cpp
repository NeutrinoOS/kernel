#include "arch/aarch64/ramfb.hpp"

#include <stddef.h>
#include <stdint.h>

namespace {

constexpr uintptr_t kFwCfgBase = 0x09020000;
constexpr uintptr_t kFwCfgData = kFwCfgBase;
constexpr uintptr_t kFwCfgSelector = kFwCfgBase + 8;
constexpr uintptr_t kFwCfgDmaAddress = kFwCfgBase + 16;
constexpr uint16_t kFwCfgSignature = 0x0000;
constexpr uint16_t kFwCfgFileDirectory = 0x0019;
constexpr uint32_t kFwCfgDmaSelect = 1u << 3;
constexpr uint32_t kFwCfgDmaWrite = 1u << 4;
constexpr uint32_t kFwCfgDmaError = 1u << 0;
constexpr size_t kMaximumDirectoryEntries = 256;
constexpr size_t kCacheLineSize = 64;

constexpr size_t kWidth = 800;
constexpr size_t kHeight = 600;
constexpr size_t kBytesPerPixel = 4;
constexpr size_t kStride = kWidth * kBytesPerPixel;
constexpr size_t kFramebufferBytes = kStride * kHeight;

alignas(4096) uint8_t g_framebuffer_memory[kFramebufferBytes];

struct [[gnu::packed]] FwCfgFile {
    uint32_t size;
    uint16_t selector;
    uint16_t reserved;
    char name[56];
};

struct alignas(16) FwCfgDmaAccess {
    volatile uint32_t control;
    uint32_t length;
    uint64_t address;
};

struct [[gnu::packed]] RamFbConfiguration {
    uint64_t address;
    uint32_t fourcc;
    uint32_t flags;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
};

alignas(kCacheLineSize) FwCfgDmaAccess g_dma_access{};
alignas(kCacheLineSize) RamFbConfiguration g_ramfb_configuration{};

constexpr uint16_t byte_swap(uint16_t value) {
    return static_cast<uint16_t>((value << 8) | (value >> 8));
}

constexpr uint32_t byte_swap(uint32_t value) {
    return __builtin_bswap32(value);
}

constexpr uint64_t byte_swap(uint64_t value) {
    return __builtin_bswap64(value);
}

void select(uint16_t selector) {
    *reinterpret_cast<volatile uint16_t*>(kFwCfgSelector) =
        byte_swap(selector);
}

uint8_t read_byte() {
    return *reinterpret_cast<volatile uint8_t*>(kFwCfgData);
}

bool read_name_equals(const char (&name)[56], const char* expected) {
    size_t index = 0;
    while (index < sizeof(name) && expected[index] != '\0') {
        if (name[index] != expected[index]) {
            return false;
        }
        ++index;
    }
    return index < sizeof(name) && name[index] == '\0' &&
           expected[index] == '\0';
}

uint32_t read_be32() {
    uint32_t value = 0;
    for (size_t index = 0; index < sizeof(value); ++index) {
        value = (value << 8) | read_byte();
    }
    return value;
}

bool find_file(const char* name, uint16_t& selector, uint32_t& size) {
    select(kFwCfgFileDirectory);
    const uint32_t count = read_be32();
    if (count > kMaximumDirectoryEntries) {
        return false;
    }

    for (uint32_t index = 0; index < count; ++index) {
        FwCfgFile file;
        auto* bytes = reinterpret_cast<uint8_t*>(&file);
        for (size_t offset = 0; offset < sizeof(file); ++offset) {
            bytes[offset] = read_byte();
        }
        if (read_name_equals(file.name, name)) {
            selector = byte_swap(file.selector);
            size = byte_swap(file.size);
            return true;
        }
    }
    return false;
}

void clean_cache(const void* start, size_t length) {
    uintptr_t address = reinterpret_cast<uintptr_t>(start) &
                        ~(kCacheLineSize - 1);
    const uintptr_t end = reinterpret_cast<uintptr_t>(start) + length;
    while (address < end) {
        asm volatile("dc cvac, %0" : : "r"(address) : "memory");
        address += kCacheLineSize;
    }
    asm volatile("dsb sy" ::: "memory");
}

void invalidate_cache(const void* start, size_t length) {
    uintptr_t address = reinterpret_cast<uintptr_t>(start) &
                        ~(kCacheLineSize - 1);
    const uintptr_t end = reinterpret_cast<uintptr_t>(start) + length;
    while (address < end) {
        asm volatile("dc ivac, %0" : : "r"(address) : "memory");
        address += kCacheLineSize;
    }
    asm volatile("dsb sy" ::: "memory");
}

bool dma_write(uint16_t selector, const void* data, uint32_t length) {
    clean_cache(data, length);
    g_dma_access.control = byte_swap(
        (static_cast<uint32_t>(selector) << 16) |
        kFwCfgDmaSelect | kFwCfgDmaWrite);
    g_dma_access.length = byte_swap(length);
    g_dma_access.address = byte_swap(reinterpret_cast<uint64_t>(data));
    clean_cache(&g_dma_access, sizeof(g_dma_access));

    *reinterpret_cast<volatile uint64_t*>(kFwCfgDmaAddress) =
        byte_swap(reinterpret_cast<uint64_t>(&g_dma_access));
    asm volatile("dsb sy" ::: "memory");

    for (size_t attempt = 0; attempt < 100000; ++attempt) {
        invalidate_cache(&g_dma_access, sizeof(g_dma_access));
        const uint32_t control = byte_swap(g_dma_access.control);
        if (control == 0) {
            return true;
        }
        if ((control & kFwCfgDmaError) != 0) {
            return false;
        }
        asm volatile("yield" ::: "memory");
    }
    return false;
}

}  // namespace

namespace aarch64::ramfb {

bool initialize(Framebuffer& framebuffer) {
    select(kFwCfgSignature);
    if (read_byte() != 'Q' || read_byte() != 'E' ||
        read_byte() != 'M' || read_byte() != 'U') {
        return false;
    }

    uint16_t selector = 0;
    uint32_t size = 0;
    if (!find_file("etc/ramfb", selector, size) ||
        size != sizeof(RamFbConfiguration)) {
        return false;
    }

    // DRM_FORMAT_XRGB8888 ('X', 'R', '2', '4').
    constexpr uint32_t kFormatXrgb8888 = 0x34325258;
    g_ramfb_configuration = {
        byte_swap(reinterpret_cast<uint64_t>(g_framebuffer_memory)),
        byte_swap(kFormatXrgb8888),
        0,
        byte_swap(static_cast<uint32_t>(kWidth)),
        byte_swap(static_cast<uint32_t>(kHeight)),
        byte_swap(static_cast<uint32_t>(kStride)),
    };
    if (!dma_write(selector,
                   &g_ramfb_configuration,
                   sizeof(g_ramfb_configuration))) {
        return false;
    }

    framebuffer = {
        g_framebuffer_memory,
        kWidth,
        kHeight,
        kStride,
        32,
        1,
        8,
        16,
        8,
        8,
        8,
        0,
    };
    return true;
}

void publish(const Framebuffer& framebuffer) {
    if (framebuffer.base != nullptr && framebuffer.pitch != 0 &&
        framebuffer.height <= static_cast<size_t>(-1) / framebuffer.pitch) {
        clean_cache(framebuffer.base, framebuffer.pitch * framebuffer.height);
    }
}

bool preview_requested() {
    uint16_t selector = 0;
    uint32_t size = 0;
    if (!find_file("opt/neutrino/ramfb-preview", selector, size) || size == 0) {
        return false;
    }
    select(selector);
    return read_byte() == '1';
}

}  // namespace aarch64::ramfb
