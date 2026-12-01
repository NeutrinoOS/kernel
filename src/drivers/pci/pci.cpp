#include "platform/device.hpp"
#include "pci.hpp"

#include "platform/hardware.hpp"
#include "platform/io.hpp"
#include "platform/memory.hpp"
#include "drivers/log/logging.hpp"
#include "kernel/sync.hpp"

#include <uacpi/acpi.h>
#include <uacpi/tables.h>

namespace {

constexpr uint16_t kConfigAddressPort = 0xCF8;
constexpr uint16_t kConfigDataPort = 0xCFC;
constexpr size_t kMaxDeviceCount = 256;
constexpr uint16_t kStatusCapabilitiesList = 1u << 4;
constexpr uint8_t kMsiCapabilityId = 0x05;
constexpr size_t kMaxEcamRanges = 8;
constexpr uint64_t kPageSize = 0x1000;

struct EcamRange {
    uint64_t physical_base;
    uint8_t start_bus;
    uint8_t end_bus;
};

pci::PciDevice g_devices[kMaxDeviceCount];
size_t g_device_count = 0;
bool g_initialized = false;
sync::SpinLock g_config_lock;
EcamRange g_ecam_ranges[kMaxEcamRanges]{};
size_t g_ecam_range_count = 0;

struct ProgIfDescriptor {
    uint8_t value;
    const char* name;
};

struct SubclassDescriptor {
    uint8_t value;
    const char* name;
    const ProgIfDescriptor* prog_ifs;
    size_t prog_if_count;
};

struct ClassDescriptor {
    uint8_t value;
    const char* name;
    const SubclassDescriptor* subclasses;
    size_t subclass_count;
};

constexpr ProgIfDescriptor kMassStorageSataProgIfs[] = {
    {0x00, "Vendor-specific SATA"},
    {0x01, "AHCI 1.0"},
    {0x02, "Serial Storage Bus"},
};

constexpr ProgIfDescriptor kSerialBusUsbProgIfs[] = {
    {0x00, "UHCI"},
    {0x10, "OHCI"},
    {0x20, "EHCI"},
    {0x30, "xHCI"},
    {0x80, "Unspecified"},
    {0xFE, "USB Device"},
};

constexpr SubclassDescriptor kClassUnclassifiedSubclasses[] = {
    {0x00, "Non-VGA compatible device", nullptr, 0},
    {0x01, "VGA compatible device", nullptr, 0},
    {0x80, "Other unclassified device", nullptr, 0},
};

constexpr SubclassDescriptor kClassMassStorageSubclasses[] = {
    {0x00, "SCSI bus controller", nullptr, 0},
    {0x01, "IDE controller", nullptr, 0},
    {0x02, "Floppy disk controller", nullptr, 0},
    {0x03, "IPI bus controller", nullptr, 0},
    {0x04, "RAID controller", nullptr, 0},
    {0x05, "ATA controller", nullptr, 0},
    {0x06, "Serial ATA controller", kMassStorageSataProgIfs,
     sizeof(kMassStorageSataProgIfs) / sizeof(kMassStorageSataProgIfs[0])},
    {0x07, "Serial Attached SCSI controller", nullptr, 0},
    {0x08, "Non-volatile memory controller", nullptr, 0},
    {0x80, "Other mass storage controller", nullptr, 0},
};

constexpr SubclassDescriptor kClassNetworkSubclasses[] = {
    {0x00, "Ethernet controller", nullptr, 0},
    {0x01, "Token Ring network controller", nullptr, 0},
    {0x02, "FDDI controller", nullptr, 0},
    {0x03, "ATM controller", nullptr, 0},
    {0x04, "ISDN controller", nullptr, 0},
    {0x05, "WorldFip controller", nullptr, 0},
    {0x06, "PICMG 2.14 multi computing", nullptr, 0},
    {0x07, "Infiniband controller", nullptr, 0},
    {0x08, "Fabric controller", nullptr, 0},
    {0x80, "Other network controller", nullptr, 0},
};

constexpr SubclassDescriptor kClassDisplaySubclasses[] = {
    {0x00, "VGA compatible controller", nullptr, 0},
    {0x01, "XGA controller", nullptr, 0},
    {0x02, "3D controller", nullptr, 0},
    {0x80, "Other display controller", nullptr, 0},
};

constexpr SubclassDescriptor kClassMultimediaSubclasses[] = {
    {0x00, "Multimedia video controller", nullptr, 0},
    {0x01, "Multimedia audio controller", nullptr, 0},
    {0x02, "Computer telephony device", nullptr, 0},
    {0x03, "Audio device", nullptr, 0},
    {0x80, "Other multimedia device", nullptr, 0},
};

constexpr SubclassDescriptor kClassMemorySubclasses[] = {
    {0x00, "RAM controller", nullptr, 0},
    {0x01, "Flash memory controller", nullptr, 0},
    {0x80, "Other memory controller", nullptr, 0},
};

constexpr SubclassDescriptor kClassBridgeSubclasses[] = {
    {0x00, "Host bridge", nullptr, 0},
    {0x01, "ISA bridge", nullptr, 0},
    {0x02, "EISA bridge", nullptr, 0},
    {0x03, "MicroChannel bridge", nullptr, 0},
    {0x04, "PCI-to-PCI bridge", nullptr, 0},
    {0x05, "PCMCIA bridge", nullptr, 0},
    {0x06, "NuBus bridge", nullptr, 0},
    {0x07, "CardBus bridge", nullptr, 0},
    {0x08, "RACEway bridge", nullptr, 0},
    {0x09, "PCI-to-PCI bridge (secondary)", nullptr, 0},
    {0x0A, "InfiniBand-to-PCI bridge", nullptr, 0},
    {0x80, "Other bridge device", nullptr, 0},
};

constexpr SubclassDescriptor kClassSimpleCommSubclasses[] = {
    {0x00, "Serial controller", nullptr, 0},
    {0x01, "Parallel controller", nullptr, 0},
    {0x02, "Multiport serial controller", nullptr, 0},
    {0x03, "Modem", nullptr, 0},
    {0x04, "IEEE 488.1/2 (GPIB) controller", nullptr, 0},
    {0x80, "Other communication controller", nullptr, 0},
};

constexpr SubclassDescriptor kClassBaseSystemSubclasses[] = {
    {0x00, "Programmable interrupt controller", nullptr, 0},
    {0x01, "DMA controller", nullptr, 0},
    {0x02, "Timer", nullptr, 0},
    {0x03, "RTC controller", nullptr, 0},
    {0x04, "PCI hot-plug controller", nullptr, 0},
    {0x05, "SD host controller", nullptr, 0},
    {0x06, "IOMMU", nullptr, 0},
    {0x80, "Other base system peripheral", nullptr, 0},
};

constexpr SubclassDescriptor kClassInputDeviceSubclasses[] = {
    {0x00, "Keyboard controller", nullptr, 0},
    {0x01, "Digitizer", nullptr, 0},
    {0x02, "Mouse controller", nullptr, 0},
    {0x03, "Scanner controller", nullptr, 0},
    {0x04, "Gameport controller", nullptr, 0},
    {0x80, "Other input device", nullptr, 0},
};

constexpr SubclassDescriptor kClassSerialBusSubclasses[] = {
    {0x00, "FireWire (IEEE 1394) controller", nullptr, 0},
    {0x01, "ACCESS bus controller", nullptr, 0},
    {0x02, "SSA", nullptr, 0},
    {0x03, "USB controller", kSerialBusUsbProgIfs,
     sizeof(kSerialBusUsbProgIfs) / sizeof(kSerialBusUsbProgIfs[0])},
    {0x04, "Fibre Channel", nullptr, 0},
    {0x05, "SMBus controller", nullptr, 0},
    {0x06, "InfiniBand controller", nullptr, 0},
    {0x07, "IPMI interface", nullptr, 0},
    {0x08, "SERCOS interface", nullptr, 0},
    {0x09, "CANbus controller", nullptr, 0},
    {0x80, "Other serial bus controller", nullptr, 0},
};

constexpr SubclassDescriptor kClassWirelessSubclasses[] = {
    {0x00, "IRDA controller", nullptr, 0},
    {0x01, "Consumer IR controller", nullptr, 0},
    {0x10, "RF controller", nullptr, 0},
    {0x11, "Bluetooth controller", nullptr, 0},
    {0x12, "Broadband controller", nullptr, 0},
    {0x20, "Ethernet controller (802.11a)", nullptr, 0},
    {0x21, "Ethernet controller (802.11b)", nullptr, 0},
    {0x80, "Other wireless controller", nullptr, 0},
};

constexpr ClassDescriptor kClassTable[] = {
    {0x00, "Unclassified device", kClassUnclassifiedSubclasses,
     sizeof(kClassUnclassifiedSubclasses) / sizeof(kClassUnclassifiedSubclasses[0])},
    {0x01, "Mass storage controller", kClassMassStorageSubclasses,
     sizeof(kClassMassStorageSubclasses) / sizeof(kClassMassStorageSubclasses[0])},
    {0x02, "Network controller", kClassNetworkSubclasses,
     sizeof(kClassNetworkSubclasses) / sizeof(kClassNetworkSubclasses[0])},
    {0x03, "Display controller", kClassDisplaySubclasses,
     sizeof(kClassDisplaySubclasses) / sizeof(kClassDisplaySubclasses[0])},
    {0x04, "Multimedia controller", kClassMultimediaSubclasses,
     sizeof(kClassMultimediaSubclasses) / sizeof(kClassMultimediaSubclasses[0])},
    {0x05, "Memory controller", kClassMemorySubclasses,
     sizeof(kClassMemorySubclasses) / sizeof(kClassMemorySubclasses[0])},
    {0x06, "Bridge device", kClassBridgeSubclasses,
     sizeof(kClassBridgeSubclasses) / sizeof(kClassBridgeSubclasses[0])},
    {0x07, "Simple communication controller", kClassSimpleCommSubclasses,
     sizeof(kClassSimpleCommSubclasses) / sizeof(kClassSimpleCommSubclasses[0])},
    {0x08, "Base system peripheral", kClassBaseSystemSubclasses,
     sizeof(kClassBaseSystemSubclasses) / sizeof(kClassBaseSystemSubclasses[0])},
    {0x09, "Input device controller", kClassInputDeviceSubclasses,
     sizeof(kClassInputDeviceSubclasses) / sizeof(kClassInputDeviceSubclasses[0])},
    {0x0C, "Serial bus controller", kClassSerialBusSubclasses,
     sizeof(kClassSerialBusSubclasses) / sizeof(kClassSerialBusSubclasses[0])},
    {0x0D, "Wireless controller", kClassWirelessSubclasses,
     sizeof(kClassWirelessSubclasses) / sizeof(kClassWirelessSubclasses[0])},
};

constexpr size_t kClassTableCount =
    sizeof(kClassTable) / sizeof(kClassTable[0]);

const ClassDescriptor* find_class_descriptor(uint8_t class_code) {
    for (size_t i = 0; i < kClassTableCount; ++i) {
        if (kClassTable[i].value == class_code) {
            return &kClassTable[i];
        }
    }
    return nullptr;
}

const SubclassDescriptor* find_subclass_descriptor(const ClassDescriptor& cls,
                                                   uint8_t subclass) {
    for (size_t i = 0; i < cls.subclass_count; ++i) {
        if (cls.subclasses[i].value == subclass) {
            return &cls.subclasses[i];
        }
    }
    return nullptr;
}

const ProgIfDescriptor* find_prog_if_descriptor(const SubclassDescriptor& sub,
                                                uint8_t prog_if) {
    for (size_t i = 0; i < sub.prog_if_count; ++i) {
        if (sub.prog_ifs[i].value == prog_if) {
            return &sub.prog_ifs[i];
        }
    }
    return nullptr;
}

uint32_t build_config_address(uint8_t bus,
                              uint8_t slot,
                              uint8_t function,
                              uint8_t offset) {
    uint32_t aligned_offset = static_cast<uint32_t>(offset & 0xFC);
    return 0x80000000u |
           (static_cast<uint32_t>(bus) << 16) |
           (static_cast<uint32_t>(slot) << 11) |
           (static_cast<uint32_t>(function) << 8) |
           aligned_offset;
}

bool initialize_ecam() {
    g_ecam_range_count = 0;
    uacpi_table table{};
    if (uacpi_table_find_by_signature(ACPI_MCFG_SIGNATURE, &table) !=
            UACPI_STATUS_OK ||
        table.ptr == nullptr) {
        return false;
    }

    const auto* mcfg = reinterpret_cast<const acpi_mcfg*>(table.ptr);
    if (mcfg->hdr.length >= sizeof(acpi_mcfg)) {
        const size_t entry_count =
            (mcfg->hdr.length - sizeof(acpi_mcfg)) /
            sizeof(acpi_mcfg_allocation);
        for (size_t index = 0;
             index < entry_count && g_ecam_range_count < kMaxEcamRanges;
             ++index) {
            const acpi_mcfg_allocation& allocation = mcfg->entries[index];
            // The public PCI API currently addresses segment zero. Preserve
            // other segment entries for a future segment-aware API instead of
            // silently aliasing them into segment zero.
            if (allocation.segment != 0 || allocation.address == 0 ||
                allocation.start_bus > allocation.end_bus) {
                continue;
            }
            g_ecam_ranges[g_ecam_range_count++] = {
                allocation.address,
                allocation.start_bus,
                allocation.end_bus,
            };
        }
    }
    (void)uacpi_table_unref(&table);
    return g_ecam_range_count != 0;
}

const EcamRange* ecam_range_for_bus(uint8_t bus) {
    for (size_t index = 0; index < g_ecam_range_count; ++index) {
        const EcamRange& range = g_ecam_ranges[index];
        if (bus >= range.start_bus && bus <= range.end_bus) {
            return &range;
        }
    }
    return nullptr;
}

volatile uint32_t* ecam_register(uint8_t bus,
                                 uint8_t slot,
                                 uint8_t function,
                                 uint8_t offset) {
    const EcamRange* range = ecam_range_for_bus(bus);
    if (range == nullptr) return nullptr;

    const uint64_t physical = range->physical_base +
        (static_cast<uint64_t>(bus - range->start_bus) << 20) +
        (static_cast<uint64_t>(slot) << 15) +
        (static_cast<uint64_t>(function) << 12) +
        static_cast<uint64_t>(offset & 0xfcu);
    const uint64_t page_physical = physical & ~(kPageSize - 1);
    const uint64_t page_virtual = paging_hhdm_offset() + page_physical;
    uint64_t mapped_physical = 0;
    uint64_t mapped_flags = 0;
    const bool correctly_mapped =
        paging_resolve_in_address_space(paging_kernel_address_space(), page_virtual,
                           mapped_physical) &&
        mapped_physical == page_physical &&
        paging_flags_in_address_space(paging_kernel_address_space(), page_virtual, mapped_flags) &&
        (mapped_flags & PAGE_FLAG_CACHE_DISABLE) != 0;
    if (!correctly_mapped) {
        const uint64_t flags = PAGE_FLAG_WRITE | PAGE_FLAG_CACHE_DISABLE |
                               PAGE_FLAG_WRITE_THROUGH |
                               PAGE_FLAG_NO_EXECUTE;
        if (!paging_map_page(page_virtual, page_physical, flags)) {
            return nullptr;
        }
    }
    return reinterpret_cast<volatile uint32_t*>(
        paging_hhdm_offset() + physical);
}

void register_device(const pci::PciDevice& info) {
    if (g_device_count >= kMaxDeviceCount) {
        log_message(LogLevel::Warn,
                    "PCI: device table full (capacity %zu)",
                    static_cast<size_t>(kMaxDeviceCount));
        return;
    }
    g_devices[g_device_count++] = info;
}

uint32_t read_config32_raw(uint8_t bus,
                           uint8_t slot,
                           uint8_t function,
                           uint8_t offset) {
    if constexpr (!platform::hardware::legacy_pc) {
        volatile uint32_t* reg =
            ecam_register(bus, slot, function, offset);
        return reg != nullptr ? *reg : UINT32_MAX;
    }
    uint32_t config_address = build_config_address(bus, slot, function, offset);
    platform::io::write32(kConfigAddressPort, config_address);
    return platform::io::read32(kConfigDataPort);
}

void write_config32_raw(uint8_t bus,
                        uint8_t slot,
                        uint8_t function,
                        uint8_t offset,
                        uint32_t value) {
    if constexpr (!platform::hardware::legacy_pc) {
        volatile uint32_t* reg =
            ecam_register(bus, slot, function, offset);
        if (reg != nullptr) *reg = value;
        return;
    }
    uint32_t config_address = build_config_address(bus, slot, function, offset);
    platform::io::write32(kConfigAddressPort, config_address);
    platform::io::write32(kConfigDataPort, value);
}

uint16_t read_config16_raw(uint8_t bus,
                           uint8_t slot,
                           uint8_t function,
                           uint8_t offset) {
    uint32_t value = read_config32_raw(bus, slot, function, offset);
    uint32_t shift = static_cast<uint32_t>(offset & 0x02u) * 8;
    return static_cast<uint16_t>((value >> shift) & 0xFFFFu);
}

void write_config16_raw(uint8_t bus,
                        uint8_t slot,
                        uint8_t function,
                        uint8_t offset,
                        uint16_t value) {
    uint32_t shift = static_cast<uint32_t>(offset & 0x02u) * 8;
    uint32_t mask = 0xFFFFu << shift;
    uint32_t current = read_config32_raw(bus, slot, function, offset);
    uint32_t combined =
        (current & ~mask) | ((static_cast<uint32_t>(value) << shift) & mask);
    write_config32_raw(bus, slot, function, offset, combined);
}

uint8_t read_config8_raw(uint8_t bus,
                         uint8_t slot,
                         uint8_t function,
                         uint8_t offset) {
    uint32_t value = read_config32_raw(bus, slot, function, offset);
    uint32_t shift = static_cast<uint32_t>(offset & 0x03u) * 8;
    return static_cast<uint8_t>((value >> shift) & 0xFFu);
}

void write_config8_raw(uint8_t bus,
                       uint8_t slot,
                       uint8_t function,
                       uint8_t offset,
                       uint8_t value) {
    uint32_t shift = static_cast<uint32_t>(offset & 0x03u) * 8;
    uint32_t mask = 0xFFu << shift;
    uint32_t current = read_config32_raw(bus, slot, function, offset);
    uint32_t combined =
        (current & ~mask) | ((static_cast<uint32_t>(value) << shift) & mask);
    write_config32_raw(bus, slot, function, offset, combined);
}

void enumerate_function(uint8_t bus, uint8_t slot, uint8_t function) {
    uint16_t vendor_id = read_config16_raw(bus, slot, function, 0x00);
    if (vendor_id == 0xFFFF) {
        return;
    }

    uint16_t device_id = read_config16_raw(bus, slot, function, 0x02);
    uint32_t class_reg = read_config32_raw(bus, slot, function, 0x08);

    pci::PciDevice info{};
    info.bus = bus;
    info.slot = slot;
    info.function = function;
    info.vendor = vendor_id;
    info.device = device_id;
    info.class_code = static_cast<uint8_t>((class_reg >> 24) & 0xFF);
    info.subclass = static_cast<uint8_t>((class_reg >> 16) & 0xFF);
    info.prog_if = static_cast<uint8_t>((class_reg >> 8) & 0xFF);
    info.revision = static_cast<uint8_t>(class_reg & 0xFF);

    register_device(info);

    const char* class_str = pci::class_name(info.class_code);
    const char* subclass_str =
        pci::subclass_name(info.class_code, info.subclass);
    const char* prog_if_str =
        pci::prog_if_name(info.class_code, info.subclass, info.prog_if);

    log_message(LogLevel::Info,
                "PCI: %02u:%02u.%u vendor=%04x device=%04x class=%u.%u.%u (%s / %s / %s) rev=%02x",
                static_cast<unsigned int>(info.bus),
                static_cast<unsigned int>(info.slot),
                static_cast<unsigned int>(info.function),
                static_cast<unsigned long long>(info.vendor),
                static_cast<unsigned long long>(info.device),
                static_cast<unsigned int>(info.class_code),
                static_cast<unsigned int>(info.subclass),
                static_cast<unsigned int>(info.prog_if),
                class_str,
                subclass_str,
                prog_if_str,
                static_cast<unsigned long long>(info.revision));
}

void enumerate_bus(uint8_t bus) {
    for (uint8_t slot = 0; slot < 32; ++slot) {
        uint16_t vendor_id = read_config16_raw(bus, slot, 0, 0x00);
        if (vendor_id == 0xFFFF) {
            continue;
        }

        enumerate_function(bus, slot, 0);

        uint8_t header_type = read_config8_raw(bus, slot, 0, 0x0E);
        if ((header_type & 0x80u) == 0) {
            continue;
        }

        for (uint8_t function = 1; function < 8; ++function) {
            if (read_config16_raw(bus, slot, function, 0x00) == 0xFFFF) {
                continue;
            }
            enumerate_function(bus, slot, function);
        }
    }
}

void enumerate_all_buses() {
    if constexpr (!platform::hardware::legacy_pc) {
        for (size_t range_index = 0;
             range_index < g_ecam_range_count;
             ++range_index) {
            const EcamRange& range = g_ecam_ranges[range_index];
            for (uint16_t bus = range.start_bus;
                 bus <= range.end_bus;
                 ++bus) {
                enumerate_bus(static_cast<uint8_t>(bus));
            }
        }
        return;
    }
    for (uint16_t bus = 0; bus < 256; ++bus) {
        enumerate_bus(static_cast<uint8_t>(bus));
    }
}

}  // namespace

namespace pci {

void init() {
    if (g_initialized) {
        log_message(LogLevel::Warn, "PCI: init called more than once");
        return;
    }

    g_initialized = true;
    g_device_count = 0;

    if constexpr (!platform::hardware::legacy_pc) {
        if (!initialize_ecam()) {
            log_message(LogLevel::Warn,
                        "PCI: no usable segment-zero MCFG allocation");
            return;
        }
        log_message(LogLevel::Info,
                    "PCI: using %zu ECAM range%s",
                    g_ecam_range_count,
                    g_ecam_range_count == 1 ? "" : "s");
    }

    log_message(LogLevel::Debug, "PCI: enumerating devices");
    enumerate_all_buses();
    log_message(LogLevel::Info, "PCI: found %zu device%s",
                g_device_count,
                (g_device_count == 1) ? "" : "s");
}

size_t device_count() {
    return g_device_count;
}

const PciDevice* devices() {
    return g_devices;
}

const PciDevice* find_device(uint16_t vendor_id, uint16_t device_id) {
    for (size_t i = 0; i < g_device_count; ++i) {
        if (g_devices[i].vendor == vendor_id &&
            g_devices[i].device == device_id) {
            return &g_devices[i];
        }
    }
    return nullptr;
}

const PciDevice* find_by_class(uint8_t class_code,
                               uint8_t subclass,
                               uint8_t prog_if) {
    for (size_t i = 0; i < g_device_count; ++i) {
        if (g_devices[i].class_code != class_code ||
            g_devices[i].subclass != subclass) {
            continue;
        }
        if (prog_if != 0xFF && g_devices[i].prog_if != prog_if) {
            continue;
        }
        return &g_devices[i];
    }
    return nullptr;
}

uint32_t read_config32(uint8_t bus, uint8_t slot, uint8_t function,
                       uint8_t offset) {
    sync::IrqLockGuard guard(g_config_lock);
    return read_config32_raw(bus, slot, function, offset);
}

void write_config32(uint8_t bus, uint8_t slot, uint8_t function,
                    uint8_t offset, uint32_t value) {
    sync::IrqLockGuard guard(g_config_lock);
    write_config32_raw(bus, slot, function, offset, value);
}

uint16_t read_config16(uint8_t bus, uint8_t slot, uint8_t function,
                       uint8_t offset) {
    sync::IrqLockGuard guard(g_config_lock);
    return read_config16_raw(bus, slot, function, offset);
}

void write_config16(uint8_t bus, uint8_t slot, uint8_t function,
                    uint8_t offset, uint16_t value) {
    sync::IrqLockGuard guard(g_config_lock);
    write_config16_raw(bus, slot, function, offset, value);
}

uint8_t read_config8(uint8_t bus, uint8_t slot, uint8_t function,
                     uint8_t offset) {
    sync::IrqLockGuard guard(g_config_lock);
    return read_config8_raw(bus, slot, function, offset);
}

void write_config8(uint8_t bus, uint8_t slot, uint8_t function,
                   uint8_t offset, uint8_t value) {
    sync::IrqLockGuard guard(g_config_lock);
    write_config8_raw(bus, slot, function, offset, value);
}

uint32_t read_config32(const PciDevice& device, uint8_t offset) {
    return read_config32(device.bus, device.slot, device.function, offset);
}

uint16_t read_config16(const PciDevice& device, uint8_t offset) {
    return read_config16(device.bus, device.slot, device.function, offset);
}

uint8_t read_config8(const PciDevice& device, uint8_t offset) {
    return read_config8(device.bus, device.slot, device.function, offset);
}

void write_config32(const PciDevice& device, uint8_t offset, uint32_t value) {
    write_config32(device.bus, device.slot, device.function, offset, value);
}

void write_config16(const PciDevice& device, uint8_t offset, uint16_t value) {
    write_config16(device.bus, device.slot, device.function, offset, value);
}

void write_config8(const PciDevice& device, uint8_t offset, uint8_t value) {
    write_config8(device.bus, device.slot, device.function, offset, value);
}

const char* class_name(uint8_t class_code) {
    const auto* cls = find_class_descriptor(class_code);
    return (cls != nullptr) ? cls->name : "Unknown class";
}

const char* subclass_name(uint8_t class_code, uint8_t subclass) {
    const auto* cls = find_class_descriptor(class_code);
    if (cls == nullptr) {
        return "Unknown subclass";
    }
    const auto* sub = find_subclass_descriptor(*cls, subclass);
    return (sub != nullptr) ? sub->name : "Unknown subclass";
}

const char* prog_if_name(uint8_t class_code, uint8_t subclass,
                         uint8_t prog_if) {
    const auto* cls = find_class_descriptor(class_code);
    if (cls == nullptr) {
        return "Unknown programming interface";
    }
    const auto* sub = find_subclass_descriptor(*cls, subclass);
    if (sub == nullptr) {
        return "Unknown programming interface";
    }
    if (sub->prog_if_count == 0 || sub->prog_ifs == nullptr) {
        return "N/A";
    }
    const auto* prog = find_prog_if_descriptor(*sub, prog_if);
    return (prog != nullptr) ? prog->name : "Unknown programming interface";
}

uint8_t find_capability(const PciDevice& device, uint8_t capability_id) {
    if ((read_config16(device, 0x06) & kStatusCapabilitiesList) == 0) {
        return 0;
    }

    uint8_t cap_ptr = static_cast<uint8_t>(read_config8(device, 0x34) & 0xFCu);
    for (size_t guard = 0; cap_ptr >= 0x40 && guard < 48; ++guard) {
        if (read_config8(device, cap_ptr) == capability_id) {
            return cap_ptr;
        }
        cap_ptr = static_cast<uint8_t>(read_config8(device, cap_ptr + 1) & 0xFCu);
    }
    return 0;
}

static bool enable_msi_message(const PciDevice& device, const platform::device::MsiMessage& message) {
    uint8_t cap = find_capability(device, kMsiCapabilityId);
    if (cap == 0) {
        return false;
    }

    uint16_t control = read_config16(device, static_cast<uint8_t>(cap + 2));
    bool addr64 = (control & (1u << 7)) != 0;
    bool mask_capable = (control & (1u << 8)) != 0;
    if ((!addr64 && message.address > UINT32_MAX) || message.data > UINT16_MAX) return false;

    write_config32(device,
                   static_cast<uint8_t>(cap + 4),
                   static_cast<uint32_t>(message.address));

    uint8_t data_offset = static_cast<uint8_t>(cap + 8);
    if (addr64) {
        write_config32(device, static_cast<uint8_t>(cap + 8), static_cast<uint32_t>(message.address >> 32));
        data_offset = static_cast<uint8_t>(cap + 12);
    }

    write_config16(device, data_offset, static_cast<uint16_t>(message.data));
    if (mask_capable) {
        write_config32(device, static_cast<uint8_t>(data_offset + 4), 0);
    }

    control &= static_cast<uint16_t>(~(0x7u << 4));
    control |= 1u;
    write_config16(device, static_cast<uint8_t>(cap + 2), control);

    uint16_t command = read_config16(device, 0x04);
    command |= static_cast<uint16_t>(1u << 10);
    write_config16(device, 0x04, command);
    return true;
}

bool enable_msi_current_cpu(const PciDevice& device, uint8_t vector) {
    platform::device::MsiMessage message{};
    return platform::device::current_cpu_msi(vector, message) && enable_msi_message(device, message);
}

// Compatibility entry point for existing x86 module binaries. The platform
// validates the routing ID and owns all message encoding.
bool enable_msi(const PciDevice& device, uint8_t vector, uint8_t processor_id) {
    platform::device::MsiMessage message{};
    return platform::device::processor_msi(processor_id, vector, message) && enable_msi_message(device, message);
}

}  // namespace pci
