#pragma once

#include <stdint.h>

// Portable virtual-memory contract. Architectures translate these semantic
// flags to their native page-table representation.
constexpr uint64_t PAGE_FLAG_WRITE = 1ull << 1;
constexpr uint64_t PAGE_FLAG_USER = 1ull << 2;
constexpr uint64_t PAGE_FLAG_WRITE_THROUGH = 1ull << 3;
constexpr uint64_t PAGE_FLAG_CACHE_DISABLE = 1ull << 4;
constexpr uint64_t PAGE_FLAG_WRITE_COMBINING = 1ull << 7;
constexpr uint64_t PAGE_FLAG_GLOBAL = 1ull << 8;
constexpr uint64_t PAGE_FLAG_MANAGED = 1ull << 9;
constexpr uint64_t PAGE_FLAG_NO_EXECUTE = 1ull << 63;

// Address-space handles are opaque despite their integer representation. They
// identify translation contexts; only the selected architecture may decode them.
using AddressSpaceHandle = uint64_t;

void paging_init();
bool paging_finish_smp_bootstrap();
bool paging_map_page(uint64_t virt, uint64_t phys, uint64_t flags);
uint64_t paging_virt_to_phys(uint64_t virt);
void* paging_alloc_page();
bool paging_mark_wc(uint64_t virt, uint64_t length);
// Stable kernel/boot context, independent of the task currently running.
AddressSpaceHandle paging_kernel_address_space();
uint64_t paging_hhdm_offset();
uint64_t paging_kernel_phys_base();
uint64_t paging_kernel_phys_size();
void paging_switch_address_space(AddressSpaceHandle address_space);
AddressSpaceHandle paging_create_address_space();
bool paging_address_space_has_run(AddressSpaceHandle address_space);
void paging_destroy_address_space(AddressSpaceHandle address_space);
bool paging_map_page_in_address_space(AddressSpaceHandle address_space,
                                      uint64_t virt,
                                      uint64_t phys,
                                      uint64_t flags);
bool paging_unmap_page_in_address_space(AddressSpaceHandle address_space,
                                        uint64_t virt,
                                        uint64_t& phys_out);
bool paging_resolve_in_address_space(AddressSpaceHandle address_space,
                                     uint64_t virt,
                                     uint64_t& phys_out);
bool paging_flags_in_address_space(AddressSpaceHandle address_space,
                                   uint64_t virt,
                                   uint64_t& flags_out);
bool paging_set_writable_in_address_space(AddressSpaceHandle address_space,
                                          uint64_t virt,
                                          bool writable);
bool paging_set_writable_in_address_space_deferred(AddressSpaceHandle address_space,
                                                   uint64_t virt,
                                                   bool writable);
bool paging_set_executable_in_address_space(AddressSpaceHandle address_space,
                                            uint64_t virt,
                                            bool executable);
bool paging_set_executable_in_address_space_deferred(AddressSpaceHandle address_space,
                                                     uint64_t virt,
                                                     bool executable);
bool paging_flush_tlb_context(AddressSpaceHandle address_space);
bool paging_flush_tlb_all_cpus();
void* paging_phys_to_virt(uint64_t phys);
bool paging_unmap_page(uint64_t virt, uint64_t& phys_out);
void paging_free_physical(uint64_t phys);
