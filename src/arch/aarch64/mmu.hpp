#pragma once

#include <stdint.h>

namespace aarch64::mmu {

constexpr uint64_t kBootstrapAlias = 0x80000000;

struct alignas(4096) TranslationTable {
    uint64_t entries[512];
};

// Early boot address space used before the physical allocator can provide
// arbitrary translation-table pages. It identity maps QEMU virt MMIO and the
// first GiB of RAM, plus one independently remappable 4 KiB test leaf.
struct BootstrapAddressSpace {
    TranslationTable level0;
    TranslationTable level1;
    TranslationTable alias_level2;
    TranslationTable alias_level3;
};

void prepare(BootstrapAddressSpace& address_space, uint64_t alias_physical);
void enable(BootstrapAddressSpace& address_space, uint16_t asid);
void switch_to(BootstrapAddressSpace& address_space, uint16_t asid);
void remap_alias(BootstrapAddressSpace& address_space,
                 uint64_t alias_physical);
void map_user_probe(BootstrapAddressSpace& address_space,
                    uint64_t code_physical,
                    uint64_t stack_physical);
void invalidate_page(uint64_t virtual_address);
void invalidate_asid(uint16_t asid);
void invalidate_all();
bool enabled();

}  // namespace aarch64::mmu
