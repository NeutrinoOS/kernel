#include "mmu.hpp"

#include <stddef.h>
#include <stdint.h>

namespace {

constexpr uint64_t kDescriptorValid = 1ull << 0;
constexpr uint64_t kDescriptorTableOrPage = 1ull << 1;
constexpr uint64_t kAccessFlag = 1ull << 10;
constexpr uint64_t kInnerShareable = 3ull << 8;
constexpr uint64_t kPrivilegedExecuteNever = 1ull << 53;
constexpr uint64_t kUnprivilegedExecuteNever = 1ull << 54;
constexpr uint64_t kAddressMask = 0x0000fffffffff000ull;
constexpr uint64_t kNormalAttribute = 0ull << 2;
constexpr uint64_t kDeviceAttribute = 1ull << 2;

constexpr uint64_t kSctlrMmu = 1ull << 0;
constexpr uint64_t kSctlrStackAlignment = 1ull << 3;
constexpr uint64_t kSctlrStackAlignmentEl0 = 1ull << 4;
constexpr uint64_t kSctlrDataCache = 1ull << 2;
constexpr uint64_t kSctlrInstructionCache = 1ull << 12;

uint64_t table_descriptor(const aarch64::mmu::TranslationTable& table) {
    return (reinterpret_cast<uint64_t>(&table) & kAddressMask) |
           kDescriptorValid | kDescriptorTableOrPage;
}

uint64_t block_descriptor(uint64_t physical,
                          uint64_t attribute,
                          bool executable) {
    uint64_t descriptor = (physical & 0x0000ffffc0000000ull) |
                          kDescriptorValid | kAccessFlag | attribute;
    if (attribute == kNormalAttribute) {
        descriptor |= kInnerShareable;
    }
    if (!executable) {
        descriptor |= kPrivilegedExecuteNever |
                      kUnprivilegedExecuteNever;
    }
    return descriptor;
}

uint64_t page_descriptor(uint64_t physical) {
    return (physical & kAddressMask) | kDescriptorValid |
           kDescriptorTableOrPage | kAccessFlag | kInnerShareable |
           kNormalAttribute | kPrivilegedExecuteNever |
           kUnprivilegedExecuteNever;
}

void clear_table(aarch64::mmu::TranslationTable& table) {
    for (uint64_t& entry : table.entries) {
        entry = 0;
    }
}

uint64_t translation_control() {
    // 48-bit TTBR0 address space, 4 KiB granule, inner-shareable WBWA walks.
    // TTBR1 is deliberately disabled until the higher-half kernel mappings
    // are constructed by the full paging backend.
    constexpr uint64_t kT0sz = 16;
    constexpr uint64_t kIrgn0WriteBack = 1ull << 8;
    constexpr uint64_t kOrgn0WriteBack = 1ull << 10;
    constexpr uint64_t kSh0Inner = 3ull << 12;
    constexpr uint64_t kTg0FourKiB = 0ull << 14;
    constexpr uint64_t kEpd1 = 1ull << 23;

    uint64_t memory_features = 0;
    asm volatile("mrs %0, id_aa64mmfr0_el1" : "=r"(memory_features));
    uint64_t physical_address_range = memory_features & 0xf;
    if (physical_address_range > 5) {
        physical_address_range = 5;  // Conservatively cap at 48 bits.
    }
    return kT0sz | kIrgn0WriteBack | kOrgn0WriteBack | kSh0Inner |
           kTg0FourKiB | kEpd1 | (physical_address_range << 32);
}

uint64_t ttbr_value(const aarch64::mmu::BootstrapAddressSpace& address_space,
                    uint16_t asid) {
    return (reinterpret_cast<uint64_t>(&address_space.level0) & kAddressMask) |
           (static_cast<uint64_t>(asid) << 48);
}

}  // namespace

namespace aarch64::mmu {

void prepare(BootstrapAddressSpace& address_space, uint64_t alias_physical) {
    clear_table(address_space.level0);
    clear_table(address_space.level1);
    clear_table(address_space.alias_level2);
    clear_table(address_space.alias_level3);

    address_space.level0.entries[0] =
        table_descriptor(address_space.level1);
    // QEMU virt peripherals occupy the lower GiB. Mapping that early window as
    // Device-nGnRE keeps UART and GIC accesses correctly ordered.
    address_space.level1.entries[0] =
        block_descriptor(0x00000000, kDeviceAttribute, false);
    // QEMU virt RAM begins at 0x40000000. The bootstrap image, stack, tables,
    // and backing pages all reside in this executable normal-memory block.
    address_space.level1.entries[1] =
        block_descriptor(0x40000000, kNormalAttribute, true);

    constexpr size_t kAliasLevel1Index =
        (kBootstrapAlias >> 30) & 0x1ff;
    constexpr size_t kAliasLevel2Index =
        (kBootstrapAlias >> 21) & 0x1ff;
    constexpr size_t kAliasLevel3Index =
        (kBootstrapAlias >> 12) & 0x1ff;
    address_space.level1.entries[kAliasLevel1Index] =
        table_descriptor(address_space.alias_level2);
    address_space.alias_level2.entries[kAliasLevel2Index] =
        table_descriptor(address_space.alias_level3);
    address_space.alias_level3.entries[kAliasLevel3Index] =
        page_descriptor(alias_physical);
}

void enable(BootstrapAddressSpace& address_space, uint16_t asid) {
    // Attr0: normal WBWA, Attr1: Device-nGnRE, Attr2: normal non-cacheable.
    constexpr uint64_t kMair = 0x44ull << 16 | 0x04ull << 8 | 0xffull;
    const uint64_t tcr = translation_control();
    const uint64_t ttbr = ttbr_value(address_space, asid);

    asm volatile("msr mair_el1, %0\n"
                 "msr tcr_el1, %1\n"
                 "msr ttbr0_el1, %2\n"
                 "dsb sy\n"
                 "isb\n"
                 "tlbi vmalle1\n"
                 "dsb sy\n"
                 "isb"
                 :
                 : "r"(kMair), "r"(tcr), "r"(ttbr)
                 : "memory");

    uint64_t sctlr = 0;
    asm volatile("mrs %0, sctlr_el1" : "=r"(sctlr));
    sctlr |= kSctlrMmu | kSctlrDataCache | kSctlrInstructionCache |
             kSctlrStackAlignment | kSctlrStackAlignmentEl0;
    asm volatile("ic iallu\n"
                 "dsb sy\n"
                 "isb\n"
                 "msr sctlr_el1, %0\n"
                 "isb"
                 :
                 : "r"(sctlr)
                 : "memory");
}

void switch_to(BootstrapAddressSpace& address_space, uint16_t asid) {
    const uint64_t ttbr = ttbr_value(address_space, asid);
    asm volatile("dsb ish\nmsr ttbr0_el1, %0\nisb"
                 :
                 : "r"(ttbr)
                 : "memory");
}

void remap_alias(BootstrapAddressSpace& address_space,
                 uint64_t alias_physical) {
    constexpr size_t kAliasLevel3Index =
        (kBootstrapAlias >> 12) & 0x1ff;
    address_space.alias_level3.entries[kAliasLevel3Index] =
        page_descriptor(alias_physical);
    invalidate_page(kBootstrapAlias);
}

void map_user_probe(BootstrapAddressSpace& address_space,
                    uint64_t code_physical,
                    uint64_t stack_physical) {
    constexpr uint64_t kUserReadWrite = 1ull << 6;
    constexpr uint64_t kUserReadOnly = 3ull << 6;
    address_space.alias_level3.entries[1] =
        (code_physical & kAddressMask) | kDescriptorValid |
        kDescriptorTableOrPage | kAccessFlag | kInnerShareable |
        kNormalAttribute | kUserReadOnly;
    address_space.alias_level3.entries[2] =
        (stack_physical & kAddressMask) | kDescriptorValid |
        kDescriptorTableOrPage | kAccessFlag | kInnerShareable |
        kNormalAttribute | kUserReadWrite | kPrivilegedExecuteNever |
        kUnprivilegedExecuteNever;
    invalidate_page(kBootstrapAlias + 0x1000);
    invalidate_page(kBootstrapAlias + 0x2000);
}

void invalidate_page(uint64_t virtual_address) {
    const uint64_t operand = virtual_address >> 12;
    asm volatile("dsb ishst\ntlbi vaae1is, %0\ndsb ish\nisb"
                 :
                 : "r"(operand)
                 : "memory");
}

void invalidate_asid(uint16_t asid) {
    const uint64_t operand = static_cast<uint64_t>(asid) << 48;
    asm volatile("dsb ishst\ntlbi aside1is, %0\ndsb ish\nisb"
                 :
                 : "r"(operand)
                 : "memory");
}

void invalidate_all() {
    asm volatile("dsb ishst\ntlbi vmalle1is\ndsb ish\nisb" ::: "memory");
}

bool enabled() {
    uint64_t sctlr = 0;
    asm volatile("mrs %0, sctlr_el1" : "=r"(sctlr));
    return (sctlr & kSctlrMmu) != 0;
}

}  // namespace aarch64::mmu
