#include "platform/memory.hpp"

#include <stddef.h>
#include <stdint.h>

#include "drivers/limine/limine_requests.hpp"
#include "kernel/error.hpp"
#include "kernel/memory/physical_allocator.hpp"
#include "kernel/sync.hpp"
#include "lib/mem.hpp"
#include "arch/aarch64/serial_platform.hpp"

extern "C" char kernel_start[];
extern "C" char kernel_end[];
extern "C" char kernel_text_start[];
extern "C" char kernel_text_end[];
extern "C" char kernel_rodata_start[];
extern "C" char kernel_rodata_end[];

namespace {

constexpr uint64_t kPageSize = 0x1000;
constexpr uint64_t kPageMask = kPageSize - 1;
constexpr uint64_t kBlockSize = 0x200000;
constexpr uint64_t kBlockMask = kBlockSize - 1;
constexpr uint64_t kAddressMask = 0x0000fffffffff000ull;
constexpr uint64_t kBlockAddressMask = 0x0000ffffffe00000ull;
constexpr size_t kTableEntries = 512;
constexpr size_t kBootPoolPages = 1024;
constexpr size_t kMaximumAddressSpaces = 256;

constexpr uint64_t kValid = 1ull << 0;
constexpr uint64_t kTableOrPage = 1ull << 1;
constexpr uint64_t kAttributeMask = 7ull << 2;
constexpr uint64_t kAttributeNormal = 0ull << 2;
constexpr uint64_t kAttributeDevice = 1ull << 2;
constexpr uint64_t kAttributeNonCacheable = 2ull << 2;
constexpr uint64_t kAccessPermissionMask = 3ull << 6;
constexpr uint64_t kPrivilegedReadWrite = 0ull << 6;
constexpr uint64_t kUserReadWrite = 1ull << 6;
constexpr uint64_t kPrivilegedReadOnly = 2ull << 6;
constexpr uint64_t kUserReadOnly = 3ull << 6;
constexpr uint64_t kInnerShareable = 3ull << 8;
constexpr uint64_t kAccessFlag = 1ull << 10;
constexpr uint64_t kNotGlobal = 1ull << 11;
constexpr uint64_t kPrivilegedExecuteNever = 1ull << 53;
constexpr uint64_t kUserExecuteNever = 1ull << 54;
constexpr uint64_t kManaged = 1ull << 55;

constexpr uint64_t kSctlrMmu = 1ull << 0;
constexpr uint64_t kSctlrDataCache = 1ull << 2;
constexpr uint64_t kSctlrStackAlignment = 1ull << 3;
constexpr uint64_t kSctlrStackAlignmentEl0 = 1ull << 4;
constexpr uint64_t kSctlrInstructionCache = 1ull << 12;
constexpr uint64_t kPl011Physical = 0x09000000;
constexpr uint64_t kGicDistributorPhysical = 0x08000000;
constexpr uint64_t kGicDistributorLength = 0x10000;
constexpr uint64_t kGicRedistributorPhysical = 0x080a0000;
constexpr uint64_t kGicRedistributorLength = 0x20000;

struct alignas(kPageSize) TranslationTable {
    uint64_t entries[kTableEntries];
};

struct TablePage {
    TranslationTable* virtual_address;
    uint64_t physical_address;
};

struct AddressSpaceRecord {
    TranslationTable* root;
    uint64_t physical;
    uint16_t asid;
    bool active;
};

alignas(kPageSize) uint8_t g_boot_pool[kBootPoolPages * kPageSize];
size_t g_boot_pool_offset = 0;

TranslationTable* g_kernel_root = nullptr;
TranslationTable* g_boot_user_root = nullptr;
uint64_t g_kernel_root_physical = 0;
uint64_t g_boot_user_root_physical = 0;
uint64_t g_hhdm_offset = 0;
uint64_t g_kernel_physical_base = 0;
uint64_t g_kernel_virtual_base = 0;
uint64_t g_kernel_size = 0;
bool g_tables_active = false;

AddressSpaceRecord g_address_spaces[kMaximumAddressSpaces]{};
bool g_asid_in_use[256]{};
sync::SpinLock g_address_space_lock;

constexpr uint64_t align_down(uint64_t value) {
    return value & ~kPageMask;
}

constexpr uint64_t align_up(uint64_t value) {
    return (value + kPageMask) & ~kPageMask;
}

bool is_upper_address(uint64_t address) {
    return (address >> 63) != 0;
}

uint64_t kernel_virtual_to_physical(uint64_t address) {
    return address - g_kernel_virtual_base + g_kernel_physical_base;
}

void* physical_to_virtual(uint64_t physical) {
    if (g_tables_active && g_hhdm_offset != 0) {
        return reinterpret_cast<void*>(physical + g_hhdm_offset);
    }
    if (physical >= g_kernel_physical_base &&
        physical < g_kernel_physical_base + g_kernel_size) {
        return reinterpret_cast<void*>(
            physical - g_kernel_physical_base + g_kernel_virtual_base);
    }
    return reinterpret_cast<void*>(physical + g_hhdm_offset);
}

bool is_boot_pool_physical(uint64_t physical) {
    const uint64_t begin = kernel_virtual_to_physical(
        reinterpret_cast<uint64_t>(g_boot_pool));
    return physical >= begin && physical < begin + sizeof(g_boot_pool);
}

TablePage allocate_table() {
    if (memory::kernel_allocator_ready()) {
        const uint64_t physical = memory::alloc_kernel_page();
        if (physical == 0) {
            return {};
        }
        auto* table = static_cast<TranslationTable*>(
            physical_to_virtual(physical));
        memset(table, 0, kPageSize);
        return {table, physical};
    }
    if (g_boot_pool_offset + kPageSize > sizeof(g_boot_pool)) {
        return {};
    }
    auto* table = reinterpret_cast<TranslationTable*>(
        g_boot_pool + g_boot_pool_offset);
    g_boot_pool_offset += kPageSize;
    memset(table, 0, kPageSize);
    return {table,
            kernel_virtual_to_physical(reinterpret_cast<uint64_t>(table))};
}

void free_table(uint64_t physical) {
    if (physical == 0 || is_boot_pool_physical(physical)) {
        return;
    }
    memory::free_kernel_page(physical);
}

TranslationTable* table_from_descriptor(uint64_t descriptor) {
    return static_cast<TranslationTable*>(
        physical_to_virtual(descriptor & kAddressMask));
}

uint64_t table_descriptor(uint64_t physical) {
    return (physical & kAddressMask) | kValid | kTableOrPage;
}

uint64_t native_leaf_flags(uint64_t flags) {
    uint64_t native = kValid | kTableOrPage | kAccessFlag;
    if ((flags & (PAGE_FLAG_CACHE_DISABLE | PAGE_FLAG_WRITE_THROUGH)) != 0) {
        native |= kAttributeDevice;
    } else if ((flags & PAGE_FLAG_WRITE_COMBINING) != 0) {
        native |= kAttributeNonCacheable | kInnerShareable;
    } else {
        native |= kAttributeNormal | kInnerShareable;
    }
    const bool user = (flags & PAGE_FLAG_USER) != 0;
    const bool writable = (flags & PAGE_FLAG_WRITE) != 0;
    if (user) {
        native |= writable ? kUserReadWrite : kUserReadOnly;
        native |= kNotGlobal | kPrivilegedExecuteNever;
    } else {
        native |= writable ? kPrivilegedReadWrite : kPrivilegedReadOnly;
        native |= kUserExecuteNever;
    }
    if ((flags & PAGE_FLAG_NO_EXECUTE) != 0) {
        native |= kPrivilegedExecuteNever | kUserExecuteNever;
    }
    if ((flags & PAGE_FLAG_MANAGED) != 0) {
        native |= kManaged;
    }
    return native;
}

uint64_t semantic_leaf_flags(uint64_t descriptor) {
    uint64_t flags = 0;
    const uint64_t access = descriptor & kAccessPermissionMask;
    if (access == kUserReadWrite || access == kUserReadOnly) {
        flags |= PAGE_FLAG_USER;
    }
    if (access == kPrivilegedReadWrite || access == kUserReadWrite) {
        flags |= PAGE_FLAG_WRITE;
    }
    if ((descriptor & (kPrivilegedExecuteNever | kUserExecuteNever)) ==
        (kPrivilegedExecuteNever | kUserExecuteNever)) {
        flags |= PAGE_FLAG_NO_EXECUTE;
    }
    if ((descriptor & kManaged) != 0) {
        flags |= PAGE_FLAG_MANAGED;
    }
    const uint64_t attribute = descriptor & kAttributeMask;
    if (attribute == kAttributeDevice) {
        flags |= PAGE_FLAG_CACHE_DISABLE | PAGE_FLAG_WRITE_THROUGH;
    } else if (attribute == kAttributeNonCacheable) {
        flags |= PAGE_FLAG_WRITE_COMBINING;
    }
    return flags;
}

TranslationTable* ensure_child(TranslationTable& parent, size_t index) {
    uint64_t descriptor = parent.entries[index];
    if ((descriptor & kValid) != 0) {
        if ((descriptor & kTableOrPage) == 0) {
            return nullptr;
        }
        return table_from_descriptor(descriptor);
    }
    TablePage child = allocate_table();
    if (child.virtual_address == nullptr) {
        return nullptr;
    }
    parent.entries[index] = table_descriptor(child.physical_address);
    return child.virtual_address;
}

void invalidate_all();

TranslationTable* split_block(TranslationTable& parent, size_t index) {
    const uint64_t block = parent.entries[index];
    if ((block & kValid) == 0 || (block & kTableOrPage) != 0) {
        return nullptr;
    }
    const TablePage child = allocate_table();
    if (child.virtual_address == nullptr) return nullptr;

    const uint64_t physical_base = block & kBlockAddressMask;
    const uint64_t flags = semantic_leaf_flags(block);
    for (size_t page = 0; page < kTableEntries; ++page) {
        child.virtual_address->entries[page] =
            (physical_base + page * kPageSize) | native_leaf_flags(flags);
    }
    if (g_tables_active) {
        parent.entries[index] = 0;
        invalidate_all();
    }
    parent.entries[index] = table_descriptor(child.physical_address);
    if (g_tables_active) asm volatile("dsb ishst" ::: "memory");
    return child.virtual_address;
}

uint64_t* find_leaf(TranslationTable& root,
                    uint64_t virtual_address,
                    bool create) {
    const size_t indices[4] = {
        static_cast<size_t>((virtual_address >> 39) & 0x1ff),
        static_cast<size_t>((virtual_address >> 30) & 0x1ff),
        static_cast<size_t>((virtual_address >> 21) & 0x1ff),
        static_cast<size_t>((virtual_address >> 12) & 0x1ff),
    };
    TranslationTable* table = &root;
    for (size_t level = 0; level < 3; ++level) {
        const uint64_t descriptor = table->entries[indices[level]];
        if ((descriptor & kValid) == 0) {
            if (!create) {
                return nullptr;
            }
            table = ensure_child(*table, indices[level]);
        } else {
            if ((descriptor & kTableOrPage) == 0) {
                // A level-2 block must be split before a caller can inspect or
                // change one constituent 4 KiB mapping.
                if (level != 2) return nullptr;
                table = split_block(*table, indices[level]);
                if (table == nullptr) return nullptr;
                continue;
            }
            table = table_from_descriptor(descriptor);
        }
        if (table == nullptr) {
            return nullptr;
        }
    }
    return &table->entries[indices[3]];
}

bool map_page(TranslationTable& root,
              uint64_t virtual_address,
              uint64_t physical_address,
              uint64_t flags,
              bool& replaced) {
    uint64_t* leaf = find_leaf(root, virtual_address, true);
    if (leaf == nullptr) {
        return false;
    }
    replaced = (*leaf & kValid) != 0;
    if (replaced && g_tables_active) {
        // Arm requires break-before-make when a valid translation changes its
        // output address or memory type. A global invalidation is conservative
        // here and also covers TTBR1 mappings shared by every ASID.
        *leaf = 0;
        invalidate_all();
    }
    *leaf = (physical_address & kAddressMask) | native_leaf_flags(flags);
    if (g_tables_active) {
        asm volatile("dsb ishst" ::: "memory");
    }
    return true;
}

bool map_block(TranslationTable& root,
               uint64_t virtual_address,
               uint64_t physical_address,
               uint64_t flags,
               bool& mapped) {
    mapped = false;
    const size_t level0 = static_cast<size_t>((virtual_address >> 39) & 0x1ff);
    const size_t level1 = static_cast<size_t>((virtual_address >> 30) & 0x1ff);
    const size_t level2 = static_cast<size_t>((virtual_address >> 21) & 0x1ff);
    TranslationTable* l1 = ensure_child(root, level0);
    if (l1 == nullptr) return false;
    TranslationTable* l2 = ensure_child(*l1, level1);
    if (l2 == nullptr) return false;
    uint64_t& entry = l2->entries[level2];
    if ((entry & kValid) != 0 && (entry & kTableOrPage) != 0) {
        // A finer-grained mapping already occupies this range.
        return true;
    }
    if ((entry & kValid) != 0 && g_tables_active) {
        entry = 0;
        invalidate_all();
    }
    entry = (physical_address & kBlockAddressMask) |
            (native_leaf_flags(flags) & ~kTableOrPage);
    if (g_tables_active) asm volatile("dsb ishst" ::: "memory");
    mapped = true;
    return true;
}

void invalidate_page(uint64_t virtual_address, uint16_t asid) {
    const uint64_t operand =
        (static_cast<uint64_t>(asid) << 48) |
        ((virtual_address >> 12) & 0x00000fffffffffffull);
    asm volatile("dsb ishst\ntlbi vale1is, %0\ndsb ish\nisb"
                 : : "r"(operand) : "memory");
}

void invalidate_asid(uint16_t asid) {
    const uint64_t operand = static_cast<uint64_t>(asid) << 48;
    asm volatile("dsb ishst\ntlbi aside1is, %0\ndsb ish\nisb"
                 : : "r"(operand) : "memory");
}

void invalidate_all() {
    asm volatile("dsb ishst\ntlbi vmalle1is\ndsb ish\nisb" ::: "memory");
}

void synchronize_instruction_page(uint64_t physical) {
    const uintptr_t base = reinterpret_cast<uintptr_t>(
        physical_to_virtual(physical & kAddressMask));
    uint64_t cache_type = 0;
    asm volatile("mrs %0, ctr_el0" : "=r"(cache_type));
    const uintptr_t line_size =
        static_cast<uintptr_t>(4) << ((cache_type >> 16) & 0xf);
    for (uintptr_t address = base;
         address < base + kPageSize;
         address += line_size) {
        asm volatile("dc cvau, %0" : : "r"(address) : "memory");
    }
    // Invalidate the local instruction cache after the data has reached the
    // point of unification. This is deliberately broad but correct for the
    // current single-core port.
    asm volatile("dsb ish\nic iallu\ndsb ish\nisb" ::: "memory");
}

uint64_t ttbr_value(uint64_t physical, uint16_t asid) {
    return (physical & kAddressMask) |
           (static_cast<uint64_t>(asid) << 48);
}

uint16_t handle_asid(AddressSpaceHandle handle) {
    return static_cast<uint16_t>(handle >> 48);
}

uint64_t handle_physical(AddressSpaceHandle handle) {
    return handle & kAddressMask;
}

TranslationTable* root_from_handle(AddressSpaceHandle handle) {
    return handle == 0 ? nullptr : static_cast<TranslationTable*>(
        physical_to_virtual(handle_physical(handle)));
}

TranslationTable* root_for(AddressSpaceHandle handle,
                           uint64_t virtual_address) {
    return is_upper_address(virtual_address)
               ? g_kernel_root
               : root_from_handle(handle);
}

bool map_range(TranslationTable& root,
               uint64_t virtual_start,
               uint64_t physical_start,
               uint64_t length,
               uint64_t flags) {
    if (length == 0) {
        return true;
    }
    const uint64_t start = align_down(virtual_start);
    const uint64_t physical = align_down(physical_start);
    const uint64_t end = align_up(virtual_start + length);
    for (uint64_t address = start; address < end;) {
        const uint64_t mapped_physical = physical + (address - start);
        if ((address & kBlockMask) == 0 &&
            (mapped_physical & kBlockMask) == 0 &&
            end - address >= kBlockSize) {
            bool block_mapped = false;
            if (!map_block(root, address, mapped_physical, flags,
                           block_mapped)) {
                return false;
            }
            if (block_mapped) {
                address += kBlockSize;
                continue;
            }
        }
        bool replaced = false;
        if (!map_page(root,
                      address,
                      mapped_physical,
                      flags,
                      replaced)) {
            return false;
        }
        address += kPageSize;
    }
    return true;
}

bool should_map_memory(uint64_t type) {
    switch (type) {
        case LIMINE_MEMMAP_USABLE:
        case LIMINE_MEMMAP_RESERVED:
        case LIMINE_MEMMAP_ACPI_RECLAIMABLE:
        case LIMINE_MEMMAP_ACPI_NVS:
        case LIMINE_MEMMAP_BOOTLOADER_RECLAIMABLE:
#if LIMINE_API_REVISION >= 2
        case LIMINE_MEMMAP_EXECUTABLE_AND_MODULES:
#else
        case LIMINE_MEMMAP_KERNEL_AND_MODULES:
#endif
        case LIMINE_MEMMAP_FRAMEBUFFER:
            return true;
        default:
            return false;
    }
}

uint64_t translation_control() {
    constexpr uint64_t config =
        16ull | (1ull << 8) | (1ull << 10) | (3ull << 12) |
        (16ull << 16) | (1ull << 24) | (1ull << 26) |
        (3ull << 28) | (2ull << 30);
    uint64_t features = 0;
    asm volatile("mrs %0, id_aa64mmfr0_el1" : "=r"(features));
    uint64_t physical_range = features & 0xf;
    if (physical_range > 5) {
        physical_range = 5;
    }
    return config | (physical_range << 32);
}

void install_tables() {
    constexpr uint64_t mair = (0x44ull << 16) | (0x04ull << 8) | 0xffull;
    const uint64_t tcr = translation_control();
    const uint64_t ttbr0 = ttbr_value(g_boot_user_root_physical, 0);
    const uint64_t ttbr1 = g_kernel_root_physical;
    asm volatile("dsb sy\nmsr mair_el1, %0\nmsr tcr_el1, %1\n"
                 "msr ttbr0_el1, %2\nmsr ttbr1_el1, %3\nisb\n"
                 "tlbi vmalle1\ndsb sy\nisb"
                 : : "r"(mair), "r"(tcr), "r"(ttbr0), "r"(ttbr1)
                 : "memory");
    uint64_t sctlr = 0;
    asm volatile("mrs %0, sctlr_el1" : "=r"(sctlr));
    sctlr |= kSctlrMmu | kSctlrDataCache | kSctlrInstructionCache |
             kSctlrStackAlignment | kSctlrStackAlignmentEl0;
    asm volatile("msr sctlr_el1, %0\nisb" : : "r"(sctlr) : "memory");
}

uint16_t allocate_asid_locked() {
    for (uint16_t asid = 1; asid < 256; ++asid) {
        if (!g_asid_in_use[asid]) {
            g_asid_in_use[asid] = true;
            return asid;
        }
    }
    return 0;
}

AddressSpaceRecord* find_record_locked(AddressSpaceHandle handle) {
    const uint64_t physical = handle_physical(handle);
    for (auto& record : g_address_spaces) {
        if (record.root != nullptr && record.physical == physical) {
            return &record;
        }
    }
    return nullptr;
}

void destroy_table(uint64_t physical, unsigned int level) {
    auto* table = static_cast<TranslationTable*>(physical_to_virtual(physical));
    for (uint64_t& descriptor : table->entries) {
        if ((descriptor & kValid) == 0) {
            continue;
        }
        const uint64_t child = descriptor & kAddressMask;
        if (level == 3) {
            if ((descriptor & kManaged) != 0) {
                memory::free_user_page(child);
            }
        } else if ((descriptor & kTableOrPage) != 0) {
            destroy_table(child, level + 1);
            free_table(child);
        }
        descriptor = 0;
    }
}

bool set_permission(AddressSpaceHandle handle,
                    uint64_t virtual_address,
                    bool write_permission,
                    bool enabled,
                    bool flush) {
    TranslationTable* root = root_for(handle, virtual_address);
    uint64_t* leaf = root != nullptr
                         ? find_leaf(*root, virtual_address, false)
                         : nullptr;
    if (leaf == nullptr || (*leaf & kValid) == 0) {
        return false;
    }
    if (write_permission) {
        const uint64_t access = *leaf & kAccessPermissionMask;
        const bool user = access == kUserReadWrite || access == kUserReadOnly;
        *leaf &= ~kAccessPermissionMask;
        *leaf |= user ? (enabled ? kUserReadWrite : kUserReadOnly)
                      : (enabled ? kPrivilegedReadWrite
                                 : kPrivilegedReadOnly);
    } else if (enabled) {
        synchronize_instruction_page(*leaf & kAddressMask);
        const uint64_t access = *leaf & kAccessPermissionMask;
        if (access == kUserReadWrite || access == kUserReadOnly) {
            *leaf &= ~kUserExecuteNever;
            *leaf |= kPrivilegedExecuteNever;
        } else {
            *leaf &= ~kPrivilegedExecuteNever;
            *leaf |= kUserExecuteNever;
        }
    } else {
        *leaf |= kPrivilegedExecuteNever | kUserExecuteNever;
    }
    if (flush) {
        invalidate_page(virtual_address,
                        is_upper_address(virtual_address)
                            ? 0
                            : handle_asid(handle));
    }
    return true;
}

}  // namespace

void paging_init() {
    if (memmap_request.response == nullptr ||
        kernel_addr_request.response == nullptr) {
        error_screen::display("PAGING_", "LIMINE_REQUEST_FAILED", nullptr);
    }
    g_hhdm_offset = hhdm_request.response != nullptr
                        ? hhdm_request.response->offset
                        : 0;
    g_kernel_physical_base = kernel_addr_request.response->physical_base;
    g_kernel_virtual_base = reinterpret_cast<uint64_t>(kernel_start);
    const uint64_t virtual_end = reinterpret_cast<uint64_t>(kernel_end);
    if (virtual_end <= g_kernel_virtual_base) {
        error_screen::display("PAGING_", "KERNEL_ADDRESS_INVALID", nullptr);
    }
    g_kernel_size = align_up(virtual_end - g_kernel_virtual_base);
    g_boot_pool_offset = 0;

    const TablePage kernel_root = allocate_table();
    const TablePage user_root = allocate_table();
    if (kernel_root.virtual_address == nullptr ||
        user_root.virtual_address == nullptr) {
        error_screen::display("PAGING_", "BOOT_POOL_EXHAUSTED", nullptr);
    }
    g_kernel_root = kernel_root.virtual_address;
    g_kernel_root_physical = kernel_root.physical_address;
    g_boot_user_root = user_root.virtual_address;
    g_boot_user_root_physical = user_root.physical_address;

    auto* memory_map = memmap_request.response;
    for (uint64_t index = 0; index < memory_map->entry_count; ++index) {
        const auto* entry = memory_map->entries[index];
        if (entry == nullptr || entry->length == 0 ||
            !should_map_memory(entry->type)) {
            continue;
        }
        uint64_t flags = PAGE_FLAG_WRITE | PAGE_FLAG_NO_EXECUTE;
        if (entry->type == LIMINE_MEMMAP_FRAMEBUFFER) {
            flags |= PAGE_FLAG_WRITE_COMBINING;
        }
        if (g_hhdm_offset != 0 &&
             !map_range(*g_kernel_root,
                        entry->base + g_hhdm_offset,
                        entry->base,
                        entry->length,
                        flags)) {
            error_screen::display("PAGING_", "BOOT_POOL_EXHAUSTED", nullptr);
        }
    }

    if (!map_range(*g_kernel_root,
                   g_kernel_virtual_base,
                   g_kernel_physical_base,
                   g_kernel_size,
                   PAGE_FLAG_WRITE | PAGE_FLAG_GLOBAL |
                       PAGE_FLAG_NO_EXECUTE)) {
        error_screen::display("PAGING_", "KERNEL_MAP_FAILED", nullptr);
    }
    const uint64_t text_start = reinterpret_cast<uint64_t>(kernel_text_start);
    const uint64_t text_end = reinterpret_cast<uint64_t>(kernel_text_end);
    if (text_end > text_start &&
        !map_range(*g_kernel_root,
                   text_start,
                   kernel_virtual_to_physical(text_start),
                   text_end - text_start,
                   PAGE_FLAG_GLOBAL)) {
        error_screen::display("PAGING_", "KERNEL_TEXT_MAP_FAILED", nullptr);
    }
    const uint64_t rodata_start =
        reinterpret_cast<uint64_t>(kernel_rodata_start);
    const uint64_t rodata_end = reinterpret_cast<uint64_t>(kernel_rodata_end);
    if (rodata_end > rodata_start &&
        !map_range(*g_kernel_root,
                   rodata_start,
                   kernel_virtual_to_physical(rodata_start),
                   rodata_end - rodata_start,
                   PAGE_FLAG_GLOBAL | PAGE_FLAG_NO_EXECUTE)) {
        error_screen::display("PAGING_", "KERNEL_RODATA_MAP_FAILED", nullptr);
    }

    const uint64_t device_flags = PAGE_FLAG_WRITE |
                                  PAGE_FLAG_CACHE_DISABLE |
                                  PAGE_FLAG_WRITE_THROUGH |
                                  PAGE_FLAG_NO_EXECUTE;
    if (g_hhdm_offset == 0 ||
        !map_range(*g_kernel_root,
                   g_hhdm_offset + kPl011Physical,
                   kPl011Physical,
                   kPageSize,
                   device_flags) ||
        !map_range(*g_kernel_root,
                   g_hhdm_offset + kGicDistributorPhysical,
                   kGicDistributorPhysical,
                   kGicDistributorLength,
                   device_flags) ||
        !map_range(*g_kernel_root,
                   g_hhdm_offset + kGicRedistributorPhysical,
                   kGicRedistributorPhysical,
                   kGicRedistributorLength,
                   device_flags)) {
        error_screen::display("PAGING_", "PLATFORM_MMIO_MAP_FAILED", nullptr);
    }

    install_tables();
    g_tables_active = true;
    aarch64::serial_platform::set_mmio_offset(g_hhdm_offset);
    g_asid_in_use[0] = true;
}

bool paging_finish_smp_bootstrap() { return true; }

bool paging_map_page(uint64_t virtual_address,
                     uint64_t physical_address,
                     uint64_t flags) {
    TranslationTable* root = is_upper_address(virtual_address)
                                 ? g_kernel_root
                                 : g_boot_user_root;
    if (root == nullptr) return false;
    bool replaced = false;
    if (!map_page(*root, virtual_address, physical_address, flags, replaced)) {
        return false;
    }
    if (replaced) invalidate_page(virtual_address, 0);
    return true;
}

uint64_t paging_virt_to_phys(uint64_t address) {
    return kernel_virtual_to_physical(address);
}

void* paging_alloc_page() {
    return allocate_table().virtual_address;
}

bool paging_mark_wc(uint64_t virtual_address, uint64_t length) {
    if (length == 0 || virtual_address + length < virtual_address) return false;
    const uint64_t end = align_up(virtual_address + length);
    for (uint64_t address = align_down(virtual_address);
         address < end;
         address += kPageSize) {
        TranslationTable* root = is_upper_address(address)
                                     ? g_kernel_root
                                     : g_boot_user_root;
        uint64_t* leaf = root != nullptr
                             ? find_leaf(*root, address, false)
                             : nullptr;
        if (leaf == nullptr || (*leaf & kValid) == 0) continue;
        const uint64_t replacement =
            (*leaf & ~kAttributeMask) |
            kAttributeNonCacheable | kInnerShareable;
        if (replacement != *leaf) {
            *leaf = 0;
            invalidate_all();
            *leaf = replacement;
            asm volatile("dsb ishst" ::: "memory");
        }
    }
    return true;
}

AddressSpaceHandle paging_kernel_address_space() {
    return ttbr_value(g_boot_user_root_physical, 0);
}

uint64_t paging_hhdm_offset() { return g_hhdm_offset; }
uint64_t paging_kernel_phys_base() { return g_kernel_physical_base; }
uint64_t paging_kernel_phys_size() { return g_kernel_size; }

void paging_switch_address_space(AddressSpaceHandle address_space) {
    if (address_space == 0) return;
    const uint64_t target = ttbr_value(handle_physical(address_space),
                                       handle_asid(address_space));
    uint64_t current = 0;
    asm volatile("mrs %0, ttbr0_el1" : "=r"(current));
    if (current == target) return;
    {
        sync::IrqLockGuard guard(g_address_space_lock);
        if (AddressSpaceRecord* record = find_record_locked(address_space)) {
            record->active = true;
        }
    }
    asm volatile("dsb ish\nmsr ttbr0_el1, %0\nisb"
                 : : "r"(target) : "memory");
}

AddressSpaceHandle paging_create_address_space() {
    const TablePage page = allocate_table();
    if (page.virtual_address == nullptr) return 0;
    sync::IrqLockGuard guard(g_address_space_lock);
    const uint16_t asid = allocate_asid_locked();
    if (asid == 0) {
        free_table(page.physical_address);
        return 0;
    }
    for (auto& record : g_address_spaces) {
        if (record.root == nullptr) {
            record = {page.virtual_address, page.physical_address, asid, false};
            return ttbr_value(page.physical_address, asid);
        }
    }
    g_asid_in_use[asid] = false;
    free_table(page.physical_address);
    return 0;
}

bool paging_address_space_has_run(AddressSpaceHandle address_space) {
    if (address_space == 0 ||
        handle_physical(address_space) == g_boot_user_root_physical) return true;
    sync::IrqLockGuard guard(g_address_space_lock);
    AddressSpaceRecord* record = find_record_locked(address_space);
    return record == nullptr || record->active;
}

void paging_destroy_address_space(AddressSpaceHandle address_space) {
    if (address_space == 0 ||
        handle_physical(address_space) == g_boot_user_root_physical) return;
    const uint16_t asid = handle_asid(address_space);
    invalidate_asid(asid);
    AddressSpaceRecord removed{};
    {
        sync::IrqLockGuard guard(g_address_space_lock);
        if (AddressSpaceRecord* record = find_record_locked(address_space)) {
            removed = *record;
            *record = {};
            g_asid_in_use[asid] = false;
        }
    }
    if (removed.root == nullptr) return;
    destroy_table(removed.physical, 0);
    free_table(removed.physical);
}

bool paging_map_page_in_address_space(AddressSpaceHandle address_space,
                         uint64_t virtual_address,
                         uint64_t physical_address,
                         uint64_t flags) {
    TranslationTable* root = root_for(address_space, virtual_address);
    if (root == nullptr) return false;
    bool replaced = false;
    if (!map_page(*root, virtual_address, physical_address, flags, replaced)) {
        return false;
    }
    if (replaced) {
        invalidate_page(virtual_address,
                        is_upper_address(virtual_address)
                            ? 0 : handle_asid(address_space));
    }
    return true;
}

bool paging_unmap_page_in_address_space(AddressSpaceHandle address_space,
                           uint64_t virtual_address,
                           uint64_t& physical_out) {
    physical_out = 0;
    TranslationTable* root = root_for(address_space, virtual_address);
    uint64_t* leaf = root != nullptr
                         ? find_leaf(*root, virtual_address, false)
                         : nullptr;
    if (leaf == nullptr || (*leaf & kValid) == 0) return false;
    physical_out = *leaf & kAddressMask;
    *leaf = 0;
    invalidate_page(virtual_address,
                    is_upper_address(virtual_address)
                        ? 0 : handle_asid(address_space));
    return true;
}

bool paging_unmap_page(uint64_t virtual_address, uint64_t& physical_out) {
    return paging_unmap_page_in_address_space(paging_kernel_address_space(), virtual_address, physical_out);
}

bool paging_resolve_in_address_space(AddressSpaceHandle address_space,
                        uint64_t virtual_address,
                        uint64_t& physical_out) {
    physical_out = 0;
    TranslationTable* root = root_for(address_space, virtual_address);
    uint64_t* leaf = root != nullptr
                         ? find_leaf(*root, virtual_address, false)
                         : nullptr;
    if (leaf == nullptr || (*leaf & kValid) == 0) return false;
    physical_out = (*leaf & kAddressMask) | (virtual_address & kPageMask);
    return true;
}

bool paging_flags_in_address_space(AddressSpaceHandle address_space,
                      uint64_t virtual_address,
                      uint64_t& flags_out) {
    flags_out = 0;
    TranslationTable* root = root_for(address_space, virtual_address);
    uint64_t* leaf = root != nullptr
                         ? find_leaf(*root, virtual_address, false)
                         : nullptr;
    if (leaf == nullptr || (*leaf & kValid) == 0) return false;
    flags_out = semantic_leaf_flags(*leaf);
    return true;
}

bool paging_set_writable_in_address_space(AddressSpaceHandle as,
                             uint64_t address,
                             bool writable) {
    return set_permission(as, address, true, writable, true);
}

bool paging_set_writable_in_address_space_deferred(AddressSpaceHandle as,
                                      uint64_t address,
                                      bool writable) {
    return set_permission(as, address, true, writable, false);
}

bool paging_set_executable_in_address_space(AddressSpaceHandle as,
                               uint64_t address,
                               bool executable) {
    return set_permission(as, address, false, executable, true);
}

bool paging_set_executable_in_address_space_deferred(AddressSpaceHandle as,
                                        uint64_t address,
                                        bool executable) {
    return set_permission(as, address, false, executable, false);
}

bool paging_flush_tlb_context(AddressSpaceHandle address_space) {
    if (address_space == 0) return false;
    invalidate_asid(handle_asid(address_space));
    return true;
}

bool paging_flush_tlb_all_cpus() {
    invalidate_all();
    return true;
}

void* paging_phys_to_virt(uint64_t physical_address) {
    return physical_to_virtual(physical_address);
}

void paging_free_physical(uint64_t physical_address) {
    free_table(physical_address);
}
