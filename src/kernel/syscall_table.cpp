#include "syscall_table.hpp"
#include <neutrino/error.h>

#include "drivers/log/logging.hpp"
#include "drivers/fs/block_cache.hpp"
#include "drivers/fs/mount_manager.hpp"
#include "drivers/driver_registry.hpp"
#include "descriptor.hpp"
#include "capabilities.hpp"
#include "config.hpp"
#include "file_io.hpp"
#include "loader.hpp"
#include "module.hpp"
#include "process.hpp"
#include "random.hpp"
#include "path_util.hpp"
#include "scheduler.hpp"
#include "settings.hpp"
#include "time.hpp"
#include "vm.hpp"
#include "fs/vfs.hpp"
#include "lib/mem.hpp"
#include "string_util.hpp"
#include "sync.hpp"
#include "users.hpp"
#include "version.hpp"
#include "platform/cpu.hpp"
#include "platform/hardware.hpp"
#include "platform/io.hpp"

namespace syscall {

namespace {

constexpr uint64_t kAbiMajor = 3;
constexpr uint64_t kAbiMinor = 0;

class PrincipalRefGuard {
public:
    explicit PrincipalRefGuard(capabilities::Principal* principal)
        : principal_(principal) {}
    ~PrincipalRefGuard() {
        capabilities::principal_release(principal_);
    }
    PrincipalRefGuard(const PrincipalRefGuard&) = delete;
    PrincipalRefGuard& operator=(const PrincipalRefGuard&) = delete;

    capabilities::Principal* release() {
        capabilities::Principal* principal = principal_;
        principal_ = nullptr;
        return principal;
    }

private:
    capabilities::Principal* principal_;
};

class ResourcePairGuard {
public:
    ResourcePairGuard(process::ProcessResources& a,
                      process::ProcessResources& b) {
        first_ = &a;
        second_ = &b;
        if (reinterpret_cast<uintptr_t>(second_) <
            reinterpret_cast<uintptr_t>(first_)) {
            process::ProcessResources* temp = first_;
            first_ = second_;
            second_ = temp;
        }
        first_->lock.lock();
        if (second_ != first_) {
            second_->lock.lock();
        }
    }
    ~ResourcePairGuard() {
        if (second_ != first_) {
            second_->lock.unlock();
        }
        first_->lock.unlock();
    }
    ResourcePairGuard(const ResourcePairGuard&) = delete;
    ResourcePairGuard& operator=(const ResourcePairGuard&) = delete;
private:
    process::ProcessResources* first_;
    process::ProcessResources* second_;
};

class DescriptorPairGuard {
public:
    DescriptorPairGuard(process::ProcessResources& a,
                        process::ProcessResources& b) {
        first_ = &a;
        second_ = &b;
        if (reinterpret_cast<uintptr_t>(second_) <
            reinterpret_cast<uintptr_t>(first_)) {
            process::ProcessResources* temp = first_;
            first_ = second_;
            second_ = temp;
        }
        first_->descriptor_lock.lock();
        if (second_ != first_) {
            second_->descriptor_lock.lock();
        }
    }
    ~DescriptorPairGuard() {
        if (second_ != first_) {
            second_->descriptor_lock.unlock();
        }
        first_->descriptor_lock.unlock();
    }
    DescriptorPairGuard(const DescriptorPairGuard&) = delete;
    DescriptorPairGuard& operator=(const DescriptorPairGuard&) = delete;
private:
    process::ProcessResources* first_;
    process::ProcessResources* second_;
};

struct ProcessStdioConfig {
    uint32_t stdin_handle;
    uint32_t stdout_handle;
    uint32_t stderr_handle;
    uint32_t reserved;
};

struct ProcessSpawnConfig {
    uint64_t cwd_ptr;
    ProcessStdioConfig stdio;
    uint64_t principal_handle;
};

static_assert(sizeof(ProcessSpawnConfig) == 32,
              "ProcessSpawnConfig size mismatch");

void snapshot_cwd(const process::Task& proc,
                  char (&out)[path_util::kMaxPathLength]) {
    sync::LockGuard guard(proc.resources->lock);
    string_util::copy(out, sizeof(out), proc.resources->cwd);
}

bool build_process_path(const process::Task& proc,
                        const char* path,
                        char (&out)[path_util::kMaxPathLength]) {
    char cwd[path_util::kMaxPathLength];
    snapshot_cwd(proc, cwd);
    return path_util::build_absolute_path(cwd, path, out);
}

struct UserInfo {
    uint64_t id_machine;
    uint64_t id_local;
    char name[32];
    uint64_t allowed_caps;
    uint64_t generation;
    uint32_t password_set;
    uint32_t active;
};

static_assert(sizeof(UserInfo) == 72, "UserInfo size mismatch");

struct SystemInfo {
    char sysname[65];
    char nodename[65];
    char release[65];
    char version[65];
    char machine[65];
};

static_assert(sizeof(SystemInfo) == 325, "SystemInfo size mismatch");

constexpr uint64_t kProcessChildFlagStdioConfig = 1ull << 0;
constexpr uint64_t kProcessSpawnFlagPrincipalConfig = 1ull << 1;

[[noreturn]] void halt_forever() {
    platform::cpu::halt();
}

void request_cpu_reset() {
    log_message(LogLevel::Info, "Shutdown: requesting CPU reset");

    if constexpr (platform::hardware::legacy_pc) {
        uint8_t port92 = platform::io::read8(0x92);
        platform::io::write8(0x92, static_cast<uint8_t>(port92 | 0x01));
        platform::io::wait();

        platform::io::write8(0xCF9, 0x02);
        platform::io::wait();
        platform::io::write8(0xCF9, 0x06);
        platform::io::wait();

        for (uint32_t i = 0; i < 0x10000; ++i) {
            if ((platform::io::read8(0x64) & 0x02) == 0) {
                platform::io::write8(0x64, 0xFE);
                break;
            }
            platform::io::wait();
        }
    } else {
        log_message(LogLevel::Warn,
                    "Shutdown: platform reset is not implemented");
    }
}

uint64_t place_args_on_stack(process::Task& child, const char* args) {
    if (args == nullptr) {
        return 0;
    }

    constexpr size_t kMaxArgBytes = 512;
    char arg_copy[kMaxArgBytes];
    process::Task* parent = process::current();
    if (parent == nullptr ||
        !vm::copy_user_string(parent->address_space,
                              args,
                              arg_copy,
                              sizeof(arg_copy))) {
        log_message(LogLevel::Error,
                    "ExecArgs: copy_user_string failed ptr=%llx",
                    static_cast<unsigned long long>(
                        reinterpret_cast<uint64_t>(args)));
        return 0;
    }
    size_t len = string_util::length(arg_copy);
    if (len == 0) {
        return 0;
    }

    AddressSpaceHandle target_address_space = child.address_space;
    if (target_address_space == 0) {
        return 0;
    }
    constexpr size_t kArgRegionBytes = 512;
    vm::Region arg_region = vm::allocate_user_region(target_address_space, kArgRegionBytes);
    if (arg_region.base == 0 || arg_region.length == 0) {
        log_message(LogLevel::Error,
                    "ExecArgs: allocate_user_region failed len=%zu",
                    len + 1);
        return 0;
    }
    if (len + 1 > arg_region.length) {
        len = arg_region.length - 1;
    }

    uint64_t dest = arg_region.base;
    if (!vm::copy_to_user(target_address_space, dest, arg_copy, len + 1)) {
        log_message(LogLevel::Error,
                    "ExecArgs: copy_to_user failed dest=%llx len=%zu",
                    static_cast<unsigned long long>(dest),
                    len + 1);
        return 0;
    }
    char verify_copy[kMaxArgBytes];
    if (vm::copy_from_user(target_address_space, verify_copy, dest, len + 1)) {
        verify_copy[len] = '\0';
    } else {
        log_message(LogLevel::Error,
                    "ExecArgs: copy_from_user verify failed dest=%llx len=%zu",
                    static_cast<unsigned long long>(dest),
                    len + 1);
    }
    return dest;
}

bool mapping_within_limit(const process::Task& proc, size_t length) {
    if (proc.resources == nullptr || length == 0) {
        return false;
    }
    vm::Usage usage = vm::usage(proc.address_space);
    uint64_t limit = proc.resources->limits.max_virtual_bytes;
    return usage.virtual_bytes <= limit &&
           static_cast<uint64_t>(length) <= limit - usage.virtual_bytes;
}

bool require_capability(process::Task& proc,
                        capabilities::CapabilityKind kind,
                        const syscall::SyscallFrame& frame);

bool mapping_flags_allowed(process::Task& proc,
                           uint64_t flags,
                           const syscall::SyscallFrame& frame) {
    constexpr uint64_t kKnownFlags = vm::kMapWrite | vm::kMapExecute;
    if (proc.resources == nullptr || (flags & ~kKnownFlags) != 0) {
        return false;
    }
    if ((flags & kKnownFlags) != kKnownFlags) {
        return true;
    }

    bool explicitly_enabled = false;
    {
        sync::LockGuard guard(proc.resources->lock);
        explicitly_enabled = proc.resources->write_execute_enabled;
    }
    return explicitly_enabled &&
           require_capability(
               proc,
               capabilities::CapabilityKind::MemoryWriteExecute,
               frame);
}

// Validate that all capability handles provided in the architecture-defined
// auxiliary ABI registers correspond to tokens permitting the requested kind.
// Cap the number to avoid large copies from user memory.
bool require_capability(process::Task& proc,
                        capabilities::CapabilityKind kind,
                        const syscall::SyscallFrame& frame) {
    sync::LockGuard resource_guard(proc.resources->lock);
    if (capabilities::principal_allows_or_unconfined(
            proc.resources->principal,
            kind)) {
        return true;
    }
    const uint64_t* user_handles = reinterpret_cast<const uint64_t*>(syscall::capability_handles(frame));
    size_t count = static_cast<size_t>(syscall::capability_handle_count(frame) & 0xFFFF);
    constexpr size_t kMaxHandles = 8;
    if (count > kMaxHandles) {
        count = kMaxHandles;
    }
    if (count == 0) {
        return false;
    }

    uint64_t local_handles[kMaxHandles];
    if (!vm::copy_from_user(proc.address_space,
                            local_handles,
                            reinterpret_cast<uint64_t>(user_handles),
                            count * sizeof(uint64_t))) {
        return false;
    }

    for (size_t i = 0; i < count; ++i) {
        uint64_t h = local_handles[i];
        capabilities::CapabilityToken* tok = capabilities::cap_table_lookup(
            proc.resources->cap_handles,
            capabilities::kMaxProcessCapabilities,
            h,
            true);
        if (tok != nullptr && tok->kind == kind &&
            capabilities::token_valid(*tok)) {
            return true;
        }
    }
    return false;
}

bool prepare_spawn_config(process::Task& parent,
                          const SyscallFrame& frame,
                          uint64_t flags,
                          bool allow_stdio,
                          const char*& cwd,
                          ProcessStdioConfig* stdio,
                          capabilities::Principal*& child_principal) {
    const bool has_stdio =
        allow_stdio && (flags & kProcessChildFlagStdioConfig) != 0;
    const bool has_principal =
        (flags & kProcessSpawnFlagPrincipalConfig) != 0;
    child_principal = nullptr;
    if (!has_stdio && !has_principal) {
        sync::LockGuard guard(parent.resources->lock);
        child_principal = parent.resources->principal;
        return capabilities::principal_add_ref(child_principal);
    }

    auto* config_user =
        reinterpret_cast<const ProcessSpawnConfig*>(syscall::argument(frame, 3));
    if (config_user == nullptr) {
        return false;
    }

    uint64_t cwd_ptr = 0;
    if (!vm::copy_from_user(parent.address_space,
                            &cwd_ptr,
                            reinterpret_cast<uint64_t>(&config_user->cwd_ptr),
                            sizeof(cwd_ptr))) {
        return false;
    }
    cwd = reinterpret_cast<const char*>(cwd_ptr);

    if (has_stdio &&
        (stdio == nullptr ||
         !vm::copy_from_user(parent.address_space,
                             stdio,
                             reinterpret_cast<uint64_t>(&config_user->stdio),
                             sizeof(*stdio)))) {
        return false;
    }

    if (!has_principal) {
        sync::LockGuard guard(parent.resources->lock);
        child_principal = parent.resources->principal;
        return capabilities::principal_add_ref(child_principal);
    }
    // IdentityManage is the kernel's explicit impersonation authority; the
    // same permission is required by PrincipalSet and PrincipalCreate.
    if (!require_capability(parent,
                            capabilities::CapabilityKind::IdentityManage,
                            frame)) {
        return false;
    }
    uint64_t principal_handle = 0;
    if (!vm::copy_from_user(
            parent.address_space,
            &principal_handle,
            reinterpret_cast<uint64_t>(&config_user->principal_handle),
            sizeof(principal_handle))) {
        return false;
    }
    capabilities::Principal* requested =
        capabilities::principal_acquire_from_handle(principal_handle);
    if (requested == nullptr) {
        return false;
    }
    child_principal = requested;
    return true;
}

bool descriptor_type_capability(
    uint32_t type,
    capabilities::CapabilityKind& out_kind) {
    switch (type) {
        case descriptor::kTypeSerial:
            out_kind = capabilities::CapabilityKind::Serial;
            return true;
        case descriptor::kTypeBlockDevice:
        case descriptor::kTypeDisk:
        case descriptor::kTypePartition:
            out_kind = capabilities::CapabilityKind::StorageRawRead;
            return true;
        case descriptor::kTypeNetDevice:
            out_kind = capabilities::CapabilityKind::NetworkManage;
            return true;
        case descriptor::kTypeNetEndpoint:
            out_kind = capabilities::CapabilityKind::Network;
            return true;
        case descriptor::kTypePci:
            out_kind = capabilities::CapabilityKind::Pci;
            return true;
        case descriptor::kTypeAudioOutput:
            out_kind = capabilities::CapabilityKind::Audio;
            return true;
        case descriptor::kTypeCpuStats:
        case descriptor::kTypeCpuInfo:
        case descriptor::kTypeSensor:
            out_kind = capabilities::CapabilityKind::SystemMonitor;
            return true;
        case descriptor::kTypeTaskStats:
            out_kind = capabilities::CapabilityKind::ProcessInspect;
            return true;
        case descriptor::kTypeKernelLog:
            out_kind = capabilities::CapabilityKind::KernelLog;
            return true;
        case descriptor::kTypeGraphicalSession:
        case descriptor::kTypeFramebuffer:
            out_kind = capabilities::CapabilityKind::GraphicalSession;
            return true;
        case descriptor::kTypeKeyboard:
        case descriptor::kTypeMouse:
            out_kind = capabilities::CapabilityKind::InputDevices;
            return true;
        default:
            return false;
    }
}

bool descriptor_handle_is_storage(process::Task& proc, uint32_t handle) {
    uint16_t type = 0;
    {
        sync::LockGuard descriptor_guard(proc.resources->descriptor_lock);
        if (!descriptor::get_type(proc.resources->descriptors, handle, type)) {
            return false;
        }
    }
    return type == descriptor::kTypeBlockDevice ||
           type == descriptor::kTypeDisk ||
           type == descriptor::kTypePartition;
}

bool console_property_requires_settings_access(uint32_t property) {
    return property == static_cast<uint32_t>(
                           descriptor_defs::Property::ConsoleKernelLog) ||
           property == static_cast<uint32_t>(
                           descriptor_defs::Property::ConsoleScale) ||
           property == static_cast<uint32_t>(
                           descriptor_defs::Property::ConsoleFont);
}

bool current_user_settings_identity(process::Task& proc,
                                    uint64_t& machine_id,
                                    uint64_t& local_id) {
    sync::LockGuard guard(proc.resources->lock);
    return capabilities::principal_user_id(proc.resources->principal,
                                           machine_id,
                                           local_id);
}

bool allow_machine_settings_read(process::Task& proc) {
    sync::LockGuard guard(proc.resources->lock);
    capabilities::Principal* principal = proc.resources->principal;
    return principal != nullptr &&
           (capabilities::principal_allows(*principal,
                                           capabilities::CapabilityKind::SystemWriteSettings) ||
            capabilities::principal_allows(*principal,
                                           capabilities::CapabilityKind::SystemReadSettings));
}

uint32_t duplicate_stream_descriptor(process::Task& from,
                                     process::Task& to,
                                     uint32_t handle,
                                     uint16_t target_index) {
    if (handle == descriptor::kInvalidHandle) {
        return descriptor::kInvalidHandle;
    }
    DescriptorPairGuard descriptor_guard(*from.resources, *to.resources);

    uint16_t type = 0;
    if (!descriptor::get_type(from.resources->descriptors, handle, type)) {
        return descriptor::kInvalidHandle;
    }

    uint64_t flags = 0;
    if (!descriptor::get_flags(from.resources->descriptors, handle, false, flags)) {
        return descriptor::kInvalidHandle;
    }
    flags &= (static_cast<uint64_t>(descriptor::Flag::Readable) |
              static_cast<uint64_t>(descriptor::Flag::Writable) |
              static_cast<uint64_t>(descriptor::Flag::Async));

    if (type == descriptor::kTypePipe) {
        descriptor_defs::PipeInfo info{};
        if (descriptor::get_property_trusted(
                from.resources->descriptors,
                handle,
                static_cast<uint32_t>(descriptor_defs::Property::PipeInfo),
                &info,
                sizeof(info)) != 0 ||
            info.id == 0) {
            return descriptor::kInvalidHandle;
        }
        return descriptor::open_at(to,
                                   to.resources->descriptors,
                                   target_index,
                                   descriptor::kTypePipe,
                                   flags,
                                   info.id,
                                   0);
    }

    if (type == descriptor::kTypeNetEndpoint) {
        descriptor_defs::NetEndpointInfo info{};
        if (descriptor::get_property_trusted(
                from.resources->descriptors,
                handle,
                static_cast<uint32_t>(descriptor_defs::Property::NetEndpointInfo),
                &info,
                sizeof(info)) != 0 ||
            info.id == 0) {
            return descriptor::kInvalidHandle;
        }
        uint64_t context =
            info.role == 1
                ? static_cast<uint64_t>(descriptor_defs::kNetEndpointOpenService)
                : 0;
        return descriptor::open_at(to,
                                   to.resources->descriptors,
                                   target_index,
                                   descriptor::kTypeNetEndpoint,
                                   flags,
                                   info.id,
                                   context);
    }

    if (type == descriptor::kTypeVty) {
        descriptor_defs::VtyInfo info{};
        if (descriptor::get_property_trusted(
                from.resources->descriptors,
                handle,
                static_cast<uint32_t>(descriptor_defs::Property::VtyInfo),
                &info,
                sizeof(info)) != 0 ||
            info.id == 0) {
            return descriptor::kInvalidHandle;
        }
        uint32_t previous_vty = to.resources->vty_id;
        to.resources->vty_id = info.id;
        uint32_t duplicate = descriptor::open_at(to,
                                                 to.resources->descriptors,
                                                 target_index,
                                                 descriptor::kTypeVty,
                                                 info.id,
                                                 flags,
                                                 0);
        if (duplicate == descriptor::kInvalidHandle) {
            to.resources->vty_id = previous_vty;
        }
        return duplicate;
    }

    return descriptor::kInvalidHandle;
}

void inherit_standard_descriptors(process::Task& parent,
                                  process::Task& child) {
    for (size_t i = 0; i < 3; ++i) {
        child.resources->standard_descriptors[i] =
            duplicate_stream_descriptor(parent,
                                        child,
                                        parent.resources->standard_descriptors[i],
                                        static_cast<uint16_t>(i));
    }
}

void install_standard_descriptors(process::Task& parent,
                                  process::Task& child,
                                  const ProcessStdioConfig& config) {
    const uint32_t handles[3] = {
        config.stdin_handle,
        config.stdout_handle,
        config.stderr_handle,
    };
    for (size_t i = 0; i < 3; ++i) {
        if (handles[i] == descriptor::kInvalidHandle) {
            continue;
        }
        uint32_t child_handle =
            duplicate_stream_descriptor(parent,
                                        child,
                                        handles[i],
                                        static_cast<uint16_t>(i));
        if (child_handle != descriptor::kInvalidHandle) {
            child.resources->standard_descriptors[i] = child_handle;
        }
    }
}

int64_t copy_settings_output(process::Task& proc, const SyscallFrame& frame,
                             const char* value, size_t length) {
    uint64_t output = syscall::argument(frame, 1);
    uint64_t capacity = syscall::argument(frame, 2);
    if (output == 0) return capacity == 0 ? static_cast<int64_t>(length) : -NEUTRINO_EFAULT;
    if (capacity < length) return -NEUTRINO_ERANGE;
    return vm::copy_to_user(proc.address_space, output, value, length)
               ? static_cast<int64_t>(length) : -NEUTRINO_EFAULT;
}

}  // namespace

Result handle_syscall(SyscallFrame& frame) {
    if (syscall::syscall_number(frame) > static_cast<uint64_t>(SystemCall::MemoryWriteExecuteEnable)) {
        syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ENOSYS);
        return Result::Continue;
    }
    if (process::current() == nullptr &&
        syscall::syscall_number(frame) > static_cast<uint64_t>(SystemCall::AbiMinor)) {
        syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
        return Result::Continue;
    }
    switch (static_cast<SystemCall>(syscall::syscall_number(frame))) {
        case SystemCall::AbiMajor: {
            syscall::result_register(frame) = kAbiMajor;
            return Result::Continue;
        }
        case SystemCall::AbiMinor: {
            syscall::result_register(frame) = kAbiMinor;
            return Result::Continue;
        }
        case SystemCall::SystemInfo: {
            process::Task* proc = process::current();
            if (proc == nullptr || syscall::argument(frame, 0) == 0 ||
                syscall::argument(frame, 1) < sizeof(SystemInfo)) {
                syscall::result_register(frame) = static_cast<uint64_t>(syscall::argument(frame, 0) == 0 ? -NEUTRINO_EFAULT : -NEUTRINO_EINVAL);
                return Result::Continue;
            }

            SystemInfo info{};
            string_util::copy(info.sysname, sizeof(info.sysname), "Neutrino");
            string_util::copy(info.nodename, sizeof(info.nodename), "neutrino");
            string_util::copy(info.release,
                              sizeof(info.release),
                              kernel_version::release());
            string_util::copy(info.version,
                              sizeof(info.version),
                              "Neutrino kernel");
            string_util::copy(info.machine,
                              sizeof(info.machine),
                              platform::hardware::architecture_name);
            if (!vm::copy_to_user(proc->address_space, syscall::argument(frame, 0), &info, sizeof(info))) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EFAULT);
                return Result::Continue;
            }
            syscall::result_register(frame) = 0;
            return Result::Continue;
        }
        case SystemCall::SettingsGet: {
            process::Task* proc = process::current();
            uint64_t machine_id = 0;
            uint64_t local_id = 0;
            if (proc == nullptr ||
                !current_user_settings_identity(*proc, machine_id, local_id)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }

            char key[config::kMaxKeyLength];
            if (!vm::copy_user_string(proc->address_space,
                                      reinterpret_cast<const char*>(syscall::argument(frame, 0)),
                                      key,
                                      sizeof(key))) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EFAULT);
                return Result::Continue;
            }
            char value[config::kMaxValueLength];
            size_t value_length = 0;
            if (!settings::copy_user_string(machine_id,
                                       local_id,
                                       key,
                                       value,
                                       sizeof(value),
                                       value_length)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ENOENT);
                return Result::Continue;
            }
            syscall::result_register(frame) = static_cast<uint64_t>(copy_settings_output(*proc, frame, value, value_length));
            return Result::Continue;
        }
        case SystemCall::SettingsSet: {
            process::Task* proc = process::current();
            uint64_t machine_id = 0;
            uint64_t local_id = 0;
            if (proc == nullptr ||
                !current_user_settings_identity(*proc, machine_id, local_id)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }

            char key[config::kMaxKeyLength];
            char value[config::kMaxValueLength];
            if (!vm::copy_user_string(proc->address_space,
                                      reinterpret_cast<const char*>(syscall::argument(frame, 0)),
                                      key,
                                      sizeof(key)) ||
                !vm::copy_user_string(proc->address_space,
                                      reinterpret_cast<const char*>(syscall::argument(frame, 1)),
                                      value,
                                      sizeof(value))) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EFAULT);
                return Result::Continue;
            }
            syscall::result_register(frame) = settings::set_user_string_and_save(machine_id,
                                                            local_id,
                                                            key,
                                                            value)
                            ? 0
                            : static_cast<uint64_t>(-NEUTRINO_EIO);
            return Result::Continue;
        }
        case SystemCall::MachineSettingsGet: {
            process::Task* proc = process::current();
            if (proc == nullptr || !allow_machine_settings_read(*proc)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }
            char key[config::kMaxKeyLength];
            char value[config::kMaxValueLength];
            size_t value_length = 0;
            if (!vm::copy_user_string(proc->address_space, reinterpret_cast<const char*>(syscall::argument(frame, 0)), key, sizeof(key))) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EFAULT);
            } else if (!settings::copy_string(key, value, sizeof(value), value_length)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ENOENT);
            } else {
                syscall::result_register(frame) = static_cast<uint64_t>(copy_settings_output(*proc, frame, value, value_length));
            }
            return Result::Continue;
        }
        case SystemCall::MachineSettingsSet: {
            process::Task* proc = process::current();
            if (proc == nullptr ||
                !require_capability(*proc,
                                    capabilities::CapabilityKind::SystemWriteSettings,
                                    frame)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }
            char key[config::kMaxKeyLength];
            char value[config::kMaxValueLength];
            if (!vm::copy_user_string(proc->address_space, reinterpret_cast<const char*>(syscall::argument(frame, 0)), key, sizeof(key)) ||
                !vm::copy_user_string(proc->address_space, reinterpret_cast<const char*>(syscall::argument(frame, 1)), value, sizeof(value))) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EFAULT);
                return Result::Continue;
            }
            syscall::result_register(frame) = settings::set_string_and_save(key, value) ? 0 : static_cast<uint64_t>(-NEUTRINO_EIO);
            return Result::Continue;
        }
        case SystemCall::SettingsKeyAt: {
            process::Task* proc = process::current();
            uint64_t machine_id = 0;
            uint64_t local_id = 0;
            if (proc == nullptr || !current_user_settings_identity(*proc, machine_id, local_id)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }
            char key[config::kMaxKeyLength];
            size_t key_length = 0;
            if (!settings::copy_user_key(machine_id, local_id, static_cast<size_t>(syscall::argument(frame, 0)), key, sizeof(key), key_length)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ENOENT);
            } else {
                syscall::result_register(frame) = static_cast<uint64_t>(copy_settings_output(*proc, frame, key, key_length));
            }
            return Result::Continue;
        }
        case SystemCall::MachineSettingsKeyAt: {
            process::Task* proc = process::current();
            if (proc == nullptr || !allow_machine_settings_read(*proc)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }
            char key[config::kMaxKeyLength];
            size_t key_length = 0;
            if (!settings::copy_key(static_cast<size_t>(syscall::argument(frame, 0)), key, sizeof(key), key_length)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ENOENT);
            } else {
                syscall::result_register(frame) = static_cast<uint64_t>(copy_settings_output(*proc, frame, key, key_length));
            }
            return Result::Continue;
        }
        case SystemCall::MachineSettingsAccess: {
            process::Task* proc = process::current();
            if (proc == nullptr || !allow_machine_settings_read(*proc)) {
                syscall::result_register(frame) = 0;
                return Result::Continue;
            }
            sync::LockGuard guard(proc->resources->lock);
            syscall::result_register(frame) = capabilities::principal_allows(
                            *proc->resources->principal,
                            capabilities::CapabilityKind::SystemWriteSettings)
                            ? 2 : 1;
            return Result::Continue;
        }
        case SystemCall::Exit: {
            syscall::result_register(frame) = syscall::argument(frame, 0) & 0xFFFFu;
            process::Task* proc = process::current();
            if (proc != nullptr) {
                process::terminate_group(
                    *proc,
                    static_cast<uint16_t>(syscall::result_register(frame)));
            }
            return Result::Reschedule;
        }
        case SystemCall::Yield: {
            syscall::result_register(frame) = 0;
            return Result::Reschedule;
        }
        case SystemCall::Sleep: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }

            uint64_t duration_ns = syscall::argument(frame, 0);
            uint64_t ticks = timekeeping::ticks_for_duration_ns(duration_ns);
            if (ticks == 0) {
                syscall::result_register(frame) = 0;
                return Result::Continue;
            }

            uint64_t now_ticks = timekeeping::tick_count();
            proc->sleep_until_tick =
                ticks > UINT64_MAX - now_ticks ? UINT64_MAX
                                                : now_ticks + ticks;
            proc->waiting_on = nullptr;
            process::store_state(*proc, process::State::Blocked);
            syscall::result_register(frame) = 0;
            return Result::Reschedule;
        }
        case SystemCall::DescriptorOpen: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            uint32_t type = static_cast<uint32_t>(syscall::argument(frame, 0) & 0xFFFFu);
            capabilities::CapabilityKind required{};
            if (descriptor_type_capability(type, required) &&
                !require_capability(*proc, required, frame)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }
            sync::LockGuard descriptor_guard(
                proc->resources->descriptor_lock);
            uint32_t handle =
                descriptor::open(*proc,
                                 proc->resources->descriptors,
                                 type,
                                 syscall::argument(frame, 1),
                                 syscall::argument(frame, 2),
                                 syscall::argument(frame, 3));
            syscall::result_register(frame) = (handle == descriptor::kInvalidHandle)
                            ? static_cast<uint64_t>(-NEUTRINO_ENODEV)
                            : static_cast<uint64_t>(handle);
            return Result::Continue;
        }
        case SystemCall::DescriptorRead: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            uint32_t handle =
                static_cast<uint32_t>(syscall::argument(frame, 0) & 0xFFFFFFFFu);
            sync::LockGuard descriptor_guard(
                proc->resources->descriptor_lock);
            int64_t result = descriptor::read(*proc,
                                              proc->resources->descriptors,
                                              handle,
                                              syscall::argument(frame, 1),
                                              syscall::argument(frame, 2),
                                              syscall::argument(frame, 3));
            if (result == descriptor::kWouldBlock) {
                syscall::result_register(frame) = static_cast<uint64_t>(static_cast<int64_t>(result));
                return Result::Reschedule;
            }
            syscall::result_register(frame) = static_cast<uint64_t>(static_cast<int64_t>(result));
            return Result::Continue;
        }
        case SystemCall::DescriptorWrite: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            uint32_t handle =
                static_cast<uint32_t>(syscall::argument(frame, 0) & 0xFFFFFFFFu);
            if (descriptor_handle_is_storage(*proc, handle) &&
                 !require_capability(
                     *proc,
                     capabilities::CapabilityKind::StorageRawWrite,
                     frame)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }
            sync::LockGuard descriptor_guard(
                proc->resources->descriptor_lock);
            int64_t result = descriptor::write(*proc,
                                               proc->resources->descriptors,
                                               handle,
                                               syscall::argument(frame, 1),
                                               syscall::argument(frame, 2),
                                               syscall::argument(frame, 3));
            if (result == descriptor::kWouldBlock) {
                syscall::result_register(frame) = static_cast<uint64_t>(static_cast<int64_t>(result));
                return Result::Reschedule;
            }
            syscall::result_register(frame) = static_cast<uint64_t>(static_cast<int64_t>(result));
            return Result::Continue;
        }
        case SystemCall::DescriptorClose: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            sync::LockGuard descriptor_guard(
                proc->resources->descriptor_lock);
            bool ok = descriptor::close(*proc,
                                        proc->resources->descriptors,
                                        static_cast<uint32_t>(syscall::argument(frame, 0) &
                                                               0xFFFFFFFFu));
            syscall::result_register(frame) = ok ? 0 : static_cast<uint64_t>(-NEUTRINO_EBADF);
            return Result::Continue;
        }
        case SystemCall::DescriptorGetType: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            sync::LockGuard descriptor_guard(
                proc->resources->descriptor_lock);
            uint16_t type = 0;
            bool ok = descriptor::get_type(
                proc->resources->descriptors,
                static_cast<uint32_t>(syscall::argument(frame, 0) & 0xFFFFFFFFu),
                type);
            syscall::result_register(frame) =
                ok ? static_cast<uint64_t>(type) : static_cast<uint64_t>(-NEUTRINO_EBADF);
            return Result::Continue;
        }
        case SystemCall::DescriptorTestFlag: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            sync::LockGuard descriptor_guard(
                proc->resources->descriptor_lock);
            bool value = false;
            bool ok = descriptor::test_flag(
                proc->resources->descriptors,
                static_cast<uint32_t>(syscall::argument(frame, 0) & 0xFFFFFFFFu),
                static_cast<uint64_t>(syscall::argument(frame, 1)),
                value);
            if (!ok) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EBADF);
            } else {
                syscall::result_register(frame) = value ? 1 : 0;
            }
            return Result::Continue;
        }
        case SystemCall::DescriptorGetFlags: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            sync::LockGuard descriptor_guard(
                proc->resources->descriptor_lock);
            uint64_t flags = 0;
            bool ok = descriptor::get_flags(
                proc->resources->descriptors,
                static_cast<uint32_t>(syscall::argument(frame, 0) & 0xFFFFFFFFu),
                syscall::argument(frame, 1) != 0,
                flags);
            syscall::result_register(frame) =
                ok ? flags : static_cast<uint64_t>(-NEUTRINO_EBADF);
            return Result::Continue;
        }
        case SystemCall::DescriptorGetProperty: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            uint32_t handle =
                static_cast<uint32_t>(syscall::argument(frame, 0) & 0xFFFFFFFFu);
            sync::LockGuard descriptor_guard(
                proc->resources->descriptor_lock);
            int result = descriptor::get_property(
                *proc,
                proc->resources->descriptors,
                handle,
                static_cast<uint32_t>(syscall::argument(frame, 1) & 0xFFFFFFFFu),
                syscall::argument(frame, 2),
                syscall::argument(frame, 3));
            syscall::result_register(frame) = static_cast<uint64_t>(static_cast<int64_t>(result));
            return Result::Continue;
        }
        case SystemCall::DescriptorSetProperty: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            uint32_t handle =
                static_cast<uint32_t>(syscall::argument(frame, 0) & 0xFFFFFFFFu);
            uint32_t property =
                static_cast<uint32_t>(syscall::argument(frame, 1) & 0xFFFFFFFFu);
            uint16_t type = 0;
            {
                sync::LockGuard descriptor_guard(
                    proc->resources->descriptor_lock);
                (void)descriptor::get_type(proc->resources->descriptors,
                                           handle,
                                           type);
            }
            if (type == descriptor::kTypeConsole &&
                console_property_requires_settings_access(property) &&
                !require_capability(
                    *proc,
                    capabilities::CapabilityKind::SystemWriteSettings,
                    frame)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }
            sync::LockGuard descriptor_guard(
                proc->resources->descriptor_lock);
            int result = descriptor::set_property(
                *proc,
                proc->resources->descriptors,
                handle,
                property,
                syscall::argument(frame, 2),
                syscall::argument(frame, 3));
            syscall::result_register(frame) = static_cast<uint64_t>(static_cast<int64_t>(result));
            return Result::Continue;
        }
        case SystemCall::DescriptorWait: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            sync::LockGuard descriptor_guard(
                proc->resources->descriptor_lock);
            int result = descriptor::wait(*proc,
                                          proc->resources->descriptors,
                                          syscall::argument(frame, 0),
                                          static_cast<size_t>(syscall::argument(frame, 1)));
            if (result == descriptor::kWouldBlock) {
                syscall::result_register(frame) = static_cast<uint64_t>(
                    static_cast<int64_t>(result));
                return Result::Reschedule;
            }
            syscall::result_register(frame) = static_cast<uint64_t>(static_cast<int64_t>(result));
            return Result::Continue;
        }
        case SystemCall::Mount: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            if (!require_capability(
                    *proc,
                    capabilities::CapabilityKind::FilesystemMount,
                    frame) ||
                !require_capability(
                    *proc,
                    capabilities::CapabilityKind::StorageRawRead,
                    frame)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }

            fs::BlockDevice device{};
            if (!descriptor::block_device_from_descriptor(
                    *proc,
                    static_cast<uint32_t>(syscall::argument(frame, 0) & 0xFFFFFFFFu),
                    device)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EBADF);
                return Result::Continue;
            }

            char mount_name[64]{};
            const char* mount_name_ptr = nullptr;
            if (syscall::argument(frame, 1) != 0) {
                if (!vm::copy_user_string(
                        proc->address_space,
                        reinterpret_cast<const char*>(syscall::argument(frame, 1)),
                        mount_name,
                        sizeof(mount_name))) {
                    syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EFAULT);
                    return Result::Continue;
                }
                if (mount_name[0] != '\0') {
                    mount_name_ptr = mount_name;
                }
            }

            bool ok = fs::mount_block_device(device, mount_name_ptr);
            syscall::result_register(frame) = ok ? 0 : static_cast<uint64_t>(-NEUTRINO_EIO);
            return Result::Continue;
        }
        case SystemCall::RescanBlockDevices: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            if (!require_capability(
                    *proc,
                    capabilities::CapabilityKind::StorageManage,
                    frame) ||
                !require_capability(
                    *proc,
                    capabilities::CapabilityKind::FilesystemMount,
                    frame) ||
                !require_capability(
                    *proc,
                    capabilities::CapabilityKind::StorageRawRead,
                    frame)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EIO);
                return Result::Continue;
            }
            size_t mounted = 0;
            bool ok = fs::mount_requested_filesystems(nullptr, nullptr, 0, mounted);
            syscall::result_register(frame) = ok ? 0 : static_cast<uint64_t>(-NEUTRINO_EIO);
            return Result::Continue;
        }
        case SystemCall::FileOpen: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            const char* path = reinterpret_cast<const char*>(syscall::argument(frame, 0));
            int32_t handle = file_io::open_file(*proc, path);
            syscall::result_register(frame) = static_cast<uint64_t>(static_cast<int64_t>(handle));
            return Result::Continue;
        }
        case SystemCall::FileOpenFlags: {
            process::Task* proc = process::current();
            uint32_t flags = static_cast<uint32_t>(syscall::argument(frame, 1));
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            int32_t handle = file_io::open_file(
                *proc,
                reinterpret_cast<const char*>(syscall::argument(frame, 0)),
                flags);
            syscall::result_register(frame) = static_cast<uint64_t>(static_cast<int64_t>(handle));
            return Result::Continue;
        }
        case SystemCall::FileSeek: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            int64_t result = file_io::seek_file(
                *proc,
                static_cast<uint32_t>(syscall::argument(frame, 0)),
                static_cast<int64_t>(syscall::argument(frame, 1)),
                static_cast<uint32_t>(syscall::argument(frame, 2)));
            syscall::result_register(frame) = static_cast<uint64_t>(result);
            return Result::Continue;
        }
        case SystemCall::FileStat:
        case SystemCall::PathStat: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            file_io::Metadata metadata{};
            int64_t status = static_cast<SystemCall>(syscall::syscall_number(frame)) == SystemCall::FileStat
                ? file_io::stat_file(*proc, static_cast<uint32_t>(syscall::argument(frame, 0)), metadata)
                : file_io::stat_path(*proc, reinterpret_cast<const char*>(syscall::argument(frame, 0)), metadata);
            if (status == 0 && !vm::copy_to_user(proc->address_space,
                    syscall::argument(frame, 1), &metadata, sizeof(metadata))) {
                status = -NEUTRINO_EFAULT;
            }
            syscall::result_register(frame) = static_cast<uint64_t>(status);
            return Result::Continue;
        }
        case SystemCall::FileClose: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            bool ok =
                file_io::close_file(*proc, static_cast<uint32_t>(syscall::argument(frame, 0)));
            syscall::result_register(frame) = ok ? 0 : static_cast<uint64_t>(-NEUTRINO_EBADF);
            return Result::Continue;
        }
        case SystemCall::FileSync: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            syscall::result_register(frame) = static_cast<uint64_t>(static_cast<int64_t>(
                file_io::sync_file(*proc, static_cast<uint32_t>(syscall::argument(frame, 0)))));
            return Result::Continue;
        }
        case SystemCall::Sync: {
            process::Task* proc = process::current();
            if (proc != nullptr &&
                !require_capability(*proc,
                                    capabilities::CapabilityKind::StorageManage,
                                    frame)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }
            bool ok = fs::block_cache::flush_all();
            syscall::result_register(frame) = ok ? 0 : static_cast<uint64_t>(-NEUTRINO_EIO);
            return Result::Continue;
        }
        case SystemCall::Shutdown: {
            process::Task* proc = process::current();
            if (proc != nullptr &&
                !require_capability(*proc,
                                    capabilities::CapabilityKind::SystemPower,
                                    frame)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }
            bool ok = fs::block_cache::flush_all();
            log_message(ok ? LogLevel::Info : LogLevel::Error,
                        ok ? "Shutdown: block cache flushed"
                           : "Shutdown: block cache flush failed");
            if (ok) {
                request_cpu_reset();
            }
            log_message(LogLevel::Info, "Shutdown: halted");
            halt_forever();
        }
        case SystemCall::ModuleLoad: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            if (!require_capability(*proc,
                                    capabilities::CapabilityKind::ModuleLoad,
                                    frame)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }

            const char* path_user = reinterpret_cast<const char*>(syscall::argument(frame, 0));
            if (path_user == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EFAULT);
                return Result::Continue;
            }
            char path_input[path_util::kMaxPathLength];
            if (!vm::copy_user_string(proc->address_space,
                                      path_user,
                                      path_input,
                                      sizeof(path_input)) ||
                path_input[0] == '\0') {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EFAULT);
                return Result::Continue;
            }

            char resolved[path_util::kMaxPathLength];
            if (!build_process_path(*proc, path_input, resolved)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ENAMETOOLONG);
                return Result::Continue;
            }

            if (!kernel_module::load_from_file(resolved)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EIO);
                return Result::Continue;
            }
            driver_registry::probe_pci_drivers();
            syscall::result_register(frame) = 0;
            return Result::Continue;
        }
        case SystemCall::ModuleCount: {
            process::Task* proc = process::current();
            if (proc == nullptr ||
                !require_capability(
                    *proc,
                    capabilities::CapabilityKind::SystemMonitor,
                    frame)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }
            syscall::result_register(frame) = static_cast<uint64_t>(kernel_module::loaded_count());
            return Result::Continue;
        }
        case SystemCall::ModuleInfo: {
            process::Task* proc = process::current();
            if (proc == nullptr || syscall::argument(frame, 1) == 0 ||
                !require_capability(
                    *proc,
                    capabilities::CapabilityKind::SystemMonitor,
                    frame)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }

            kernel_module::ModuleInfo info{};
            if (!kernel_module::info_at(static_cast<size_t>(syscall::argument(frame, 0)), info)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ENOENT);
                return Result::Continue;
            }
            if (!vm::copy_to_user(proc->address_space,
                                  syscall::argument(frame, 1),
                                  &info,
                                  sizeof(info))) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EFAULT);
                return Result::Continue;
            }
            syscall::result_register(frame) = 0;
            return Result::Continue;
        }
        case SystemCall::FileRead: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            int64_t result =
                file_io::read_file(*proc,
                                   static_cast<uint32_t>(syscall::argument(frame, 0)),
                                   syscall::argument(frame, 1),
                                   syscall::argument(frame, 2));
            syscall::result_register(frame) = static_cast<uint64_t>(static_cast<int64_t>(result));
            return Result::Continue;
        }
        case SystemCall::FileReadAt: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            int64_t result = file_io::read_file_at(
                *proc,
                static_cast<uint32_t>(syscall::argument(frame, 0)),
                syscall::argument(frame, 1),
                syscall::argument(frame, 2),
                syscall::argument(frame, 3));
            syscall::result_register(frame) = static_cast<uint64_t>(result);
            return Result::Continue;
        }
        case SystemCall::FileWrite: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            int64_t result =
                file_io::write_file(*proc,
                                    static_cast<uint32_t>(syscall::argument(frame, 0)),
                                    syscall::argument(frame, 1),
                                    syscall::argument(frame, 2));
            syscall::result_register(frame) = static_cast<uint64_t>(static_cast<int64_t>(result));
            return Result::Continue;
        }
        case SystemCall::FileCreate: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            const char* path = reinterpret_cast<const char*>(syscall::argument(frame, 0));
            int32_t handle = file_io::create_file(*proc, path);
            syscall::result_register(frame) = static_cast<uint64_t>(static_cast<int64_t>(handle));
            return Result::Continue;
        }
        case SystemCall::ProcessExec: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            if (!require_capability(*proc, capabilities::CapabilityKind::ProcessSpawn, frame)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }
            const char* path_user = reinterpret_cast<const char*>(syscall::argument(frame, 0));
            const char* args = reinterpret_cast<const char*>(syscall::argument(frame, 1));
            uint64_t flags = syscall::argument(frame, 2);
            const char* cwd_user = reinterpret_cast<const char*>(syscall::argument(frame, 3));
            capabilities::Principal* child_principal = nullptr;
            if (!prepare_spawn_config(*proc,
                                      frame,
                                      flags,
                                      false,
                                      cwd_user,
                                      nullptr,
                                      child_principal)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EINVAL);
                return Result::Continue;
            }
            PrincipalRefGuard child_principal_ref(child_principal);

            if (path_user == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EFAULT);
                return Result::Continue;
            }

            char path_input[path_util::kMaxPathLength];
            if (!vm::copy_user_string(proc->address_space,
                                      path_user,
                                      path_input,
                                      sizeof(path_input)) ||
                path_input[0] == '\0') {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EFAULT);
                return Result::Continue;
            }

            char resolved_exec[path_util::kMaxPathLength];
            if (!build_process_path(*proc, path_input, resolved_exec)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ENAMETOOLONG);
                return Result::Continue;
            }

            process::Task* child = process::allocate();
            if (child == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EAGAIN);
                return Result::Continue;
            }

            child->parent = proc;
            child->waiting_on = nullptr;
            child->exit_code = 0;
            child->has_exited = false;
            child->resources->parent_process_id = proc->pid;
            child->resources->process_group_id =
                proc->resources->process_group_id;
            child->resources->session_id = proc->resources->session_id;
            child->resources->vty_id = proc->resources->vty_id;
            child->resources->principal = child_principal_ref.release();
            char child_cwd_buffer[path_util::kMaxPathLength];
            bool child_cwd_valid = false;
            if (cwd_user != nullptr) {
                char cwd_input[path_util::kMaxPathLength];
                if (vm::copy_user_string(proc->address_space,
                                         cwd_user,
                                         cwd_input,
                                         sizeof(cwd_input)) &&
                    cwd_input[0] != '\0') {
                    child_cwd_valid = build_process_path(*proc, cwd_input, child_cwd_buffer);
                }
            }
            if (!child_cwd_valid) {
                snapshot_cwd(*proc, child_cwd_buffer);
            }
            string_util::copy(child->resources->cwd, sizeof(child->resources->cwd), child_cwd_buffer);
            string_util::copy(child->image_path,
                              sizeof(child->image_path),
                              resolved_exec);

            if (!loader::load_file_into_process(resolved_exec, *child)) {
                process::reclaim(*child);
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ENOEXEC);
                return Result::Continue;
            }
            inherit_standard_descriptors(*proc, *child);

            uint64_t arg_ptr = place_args_on_stack(*child, args);

            syscall::initialize_user_frame(child->context,
                                           child->user_ip,
                                           child->user_sp,
                                           arg_ptr);
            syscall::set_argument(
                child->context,
                1,
                flags & ~kProcessSpawnFlagPrincipalConfig);
            child->has_context = true;

            // A child is an independent scheduling entity.  Leave it
            // unassigned so enqueue() can distribute process trees instead
            // of pinning every descendant of init to the same CPU.
            child->preferred_cpu = UINT32_MAX;
            proc->waiting_on = child;
            process::store_state(*proc, process::State::Blocked);
            bool transferred = descriptor::transfer_console_owner(*proc, *child);
            proc->console_transferred = transferred;
            process::store_state(*child, process::State::Ready);
            scheduler::enqueue(child);
            syscall::result_register(frame) = 0;
            return Result::Reschedule;
        }
        case SystemCall::Child: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            if (!require_capability(*proc, capabilities::CapabilityKind::ProcessSpawn, frame)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }

            const char* path_user = reinterpret_cast<const char*>(syscall::argument(frame, 0));
            const char* args = reinterpret_cast<const char*>(syscall::argument(frame, 1));
            uint64_t flags = syscall::argument(frame, 2);
            const char* cwd_user = reinterpret_cast<const char*>(syscall::argument(frame, 3));
            bool has_stdio_config =
                (flags & kProcessChildFlagStdioConfig) != 0;
            ProcessStdioConfig stdio{};
            capabilities::Principal* child_principal = nullptr;
            if (!prepare_spawn_config(*proc,
                                      frame,
                                      flags,
                                      true,
                                      cwd_user,
                                      &stdio,
                                      child_principal)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EINVAL);
                return Result::Continue;
            }
            PrincipalRefGuard child_principal_ref(child_principal);

            if (path_user == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EFAULT);
                return Result::Continue;
            }

            char path_input[path_util::kMaxPathLength];
            if (!vm::copy_user_string(proc->address_space,
                                      path_user,
                                      path_input,
                                      sizeof(path_input)) ||
                path_input[0] == '\0') {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EFAULT);
                return Result::Continue;
            }

            char resolved_exec[path_util::kMaxPathLength];
            if (!build_process_path(*proc, path_input, resolved_exec)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ENAMETOOLONG);
                return Result::Continue;
            }

            process::Task* child = process::allocate();
            if (child == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EAGAIN);
                return Result::Continue;
            }

            child->parent = proc;
            child->waiting_on = nullptr;
            child->exit_code = 0;
            child->has_exited = false;
            child->resources->parent_process_id = proc->pid;
            child->resources->process_group_id =
                proc->resources->process_group_id;
            child->resources->session_id = proc->resources->session_id;
            child->resources->vty_id = proc->resources->vty_id;
            child->resources->principal = child_principal_ref.release();
            char child_cwd_buffer[path_util::kMaxPathLength];
            bool child_cwd_valid = false;
            if (cwd_user != nullptr) {
                char cwd_input[path_util::kMaxPathLength];
                if (vm::copy_user_string(proc->address_space,
                                         cwd_user,
                                         cwd_input,
                                         sizeof(cwd_input)) &&
                    cwd_input[0] != '\0') {
                    child_cwd_valid = build_process_path(*proc, cwd_input, child_cwd_buffer);
                }
            }
            if (!child_cwd_valid) {
                snapshot_cwd(*proc, child_cwd_buffer);
            }
            string_util::copy(child->resources->cwd, sizeof(child->resources->cwd), child_cwd_buffer);
            string_util::copy(child->image_path,
                              sizeof(child->image_path),
                              resolved_exec);

            if (!loader::load_file_into_process(resolved_exec, *child)) {
                process::reclaim(*child);
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ENOEXEC);
                return Result::Continue;
            }
            inherit_standard_descriptors(*proc, *child);
            if (has_stdio_config) {
                install_standard_descriptors(*proc, *child, stdio);
            }

            uint64_t arg_ptr = place_args_on_stack(*child, args);

            syscall::initialize_user_frame(child->context,
                                           child->user_ip,
                                           child->user_sp,
                                           arg_ptr);
            syscall::set_argument(
                child->context,
                1,
                flags & ~(kProcessChildFlagStdioConfig |
                          kProcessSpawnFlagPrincipalConfig));
            child->has_context = true;

            // Asynchronous children need independent CPU placement too;
            // inheriting the parent's assignment collapses the entire
            // desktop session onto one run queue.
            child->preferred_cpu = UINT32_MAX;
            process::store_state(*child, process::State::Ready);
            scheduler::enqueue(child);

            syscall::result_register(frame) = static_cast<uint64_t>(child->tid);
            return Result::Continue;
        }
        case SystemCall::ProcessSetCwd: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }

            const char* path_user = reinterpret_cast<const char*>(syscall::argument(frame, 0));
            if (path_user == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EFAULT);
                return Result::Continue;
            }

            char path_input[path_util::kMaxPathLength];
            if (!vm::copy_user_string(proc->address_space,
                                      path_user,
                                      path_input,
                                      sizeof(path_input)) ||
                path_input[0] == '\0') {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EFAULT);
                return Result::Continue;
            }

            char resolved[path_util::kMaxPathLength];
            if (!build_process_path(*proc, path_input, resolved)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ENAMETOOLONG);
                return Result::Continue;
            }

            {
                sync::LockGuard guard(proc->resources->lock);
                string_util::copy(proc->resources->cwd,
                                  sizeof(proc->resources->cwd),
                                  resolved);
            }
            syscall::result_register(frame) = 0;
            return Result::Continue;
        }
        case SystemCall::ProcessGetCwd: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }

            char* buffer = reinterpret_cast<char*>(syscall::argument(frame, 0));
            uint64_t buffer_size = syscall::argument(frame, 1);
            if (buffer == nullptr || buffer_size == 0) {
                syscall::result_register(frame) = static_cast<uint64_t>(buffer == nullptr ? -NEUTRINO_EFAULT : -NEUTRINO_EINVAL);
                return Result::Continue;
            }

            char cwd[path_util::kMaxPathLength];
            snapshot_cwd(*proc, cwd);
            char user_cwd[path_util::kMaxPathLength];
            if (!path_util::build_user_path(cwd, user_cwd)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ERANGE);
                return Result::Continue;
            }
            size_t cwd_len = string_util::length(user_cwd);
            if (cwd_len + 1 > buffer_size) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ERANGE);
                return Result::Continue;
            }

            if (!vm::copy_to_user(proc->address_space,
                                  reinterpret_cast<uint64_t>(buffer),
                                  user_cwd,
                                  cwd_len)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EFAULT);
                return Result::Continue;
            }
            const char terminator = '\0';
            if (!vm::copy_to_user(proc->address_space,
                                  reinterpret_cast<uint64_t>(buffer) + cwd_len,
                                  &terminator,
                                  sizeof(terminator))) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EFAULT);
                return Result::Continue;
            }
            syscall::result_register(frame) = static_cast<uint64_t>(cwd_len);
            return Result::Continue;
        }
        case SystemCall::DirectoryOpen: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            const char* path = reinterpret_cast<const char*>(syscall::argument(frame, 0));
            int32_t handle = file_io::open_directory(*proc, path);
            syscall::result_register(frame) = static_cast<uint64_t>(static_cast<int64_t>(handle));
            return Result::Continue;
        }
        case SystemCall::DirectoryRead: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            int64_t result =
                file_io::read_directory(*proc,
                                        static_cast<uint32_t>(syscall::argument(frame, 0)),
                                        syscall::argument(frame, 1));
            syscall::result_register(frame) = static_cast<uint64_t>(static_cast<int64_t>(result));
            return Result::Continue;
        }
        case SystemCall::DirectoryClose: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            bool ok = file_io::close_directory(*proc,
                                               static_cast<uint32_t>(syscall::argument(frame, 0)));
            syscall::result_register(frame) = ok ? 0 : static_cast<uint64_t>(-NEUTRINO_EBADF);
            return Result::Continue;
        }
        case SystemCall::DirectoryOpenRoot: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            int32_t handle = file_io::open_directory_root(*proc);
            syscall::result_register(frame) = static_cast<uint64_t>(static_cast<int64_t>(handle));
            return Result::Continue;
        }
        case SystemCall::DirectoryOpenAt: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            uint32_t parent = static_cast<uint32_t>(syscall::argument(frame, 0));
            const char* name = reinterpret_cast<const char*>(syscall::argument(frame, 1));
            int32_t handle = file_io::open_directory_at(*proc, parent, name);
            syscall::result_register(frame) = static_cast<uint64_t>(static_cast<int64_t>(handle));
            return Result::Continue;
        }
        case SystemCall::FileOpenAt: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            uint32_t parent = static_cast<uint32_t>(syscall::argument(frame, 0));
            const char* name = reinterpret_cast<const char*>(syscall::argument(frame, 1));
            int32_t handle = file_io::open_file_at(*proc, parent, name);
            syscall::result_register(frame) = static_cast<uint64_t>(static_cast<int64_t>(handle));
            return Result::Continue;
        }
        case SystemCall::FileCreateAt: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            uint32_t parent = static_cast<uint32_t>(syscall::argument(frame, 0));
            const char* name = reinterpret_cast<const char*>(syscall::argument(frame, 1));
            int32_t handle = file_io::create_file_at(*proc, parent, name);
            syscall::result_register(frame) = static_cast<uint64_t>(static_cast<int64_t>(handle));
            return Result::Continue;
        }
        case SystemCall::DirectoryCreate: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            const char* path = reinterpret_cast<const char*>(syscall::argument(frame, 0));
            syscall::result_register(frame) = static_cast<uint64_t>(static_cast<int64_t>(file_io::create_directory(*proc, path)));
            return Result::Continue;
        }
        case SystemCall::FileRemove: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            const char* path = reinterpret_cast<const char*>(syscall::argument(frame, 0));
            syscall::result_register(frame) = static_cast<uint64_t>(
                static_cast<int64_t>(file_io::remove_file_with_error(
                    *proc, path)));
            return Result::Continue;
        }
        case SystemCall::FileGetAcl: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            syscall::result_register(frame) = static_cast<uint64_t>(file_io::get_acl(
                *proc,
                reinterpret_cast<const char*>(syscall::argument(frame, 0)),
                syscall::argument(frame, 1),
                syscall::argument(frame, 2)));
            return Result::Continue;
        }
        case SystemCall::FileSetAcl: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            syscall::result_register(frame) = static_cast<uint64_t>(static_cast<int64_t>(file_io::set_acl(
                            *proc,
                            reinterpret_cast<const char*>(syscall::argument(frame, 0)),
                            syscall::argument(frame, 1),
                            syscall::argument(frame, 2))));
            return Result::Continue;
        }
        case SystemCall::DirectoryRemove: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            const char* path = reinterpret_cast<const char*>(syscall::argument(frame, 0));
            syscall::result_register(frame) = static_cast<uint64_t>(
                static_cast<int64_t>(file_io::remove_directory_with_error(
                    *proc, path)));
            return Result::Continue;
        }
        case SystemCall::TimeGet: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                log_message(LogLevel::Warn,
                            "TimeGet: no current process");
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EINVAL);
                return Result::Continue;
            }

            auto* out_time =
                reinterpret_cast<NeutrinoWallTime*>(syscall::argument(frame, 0));
            uint64_t out_size = syscall::argument(frame, 1);
            if (out_time == nullptr || out_size < sizeof(NeutrinoWallTime)) {
                log_message(LogLevel::Warn,
                            "TimeGet: invalid output ptr=%llx size=%llu expected=%zu",
                            static_cast<unsigned long long>(syscall::argument(frame, 0)),
                            static_cast<unsigned long long>(out_size),
                            sizeof(NeutrinoWallTime));
                syscall::result_register(frame) = static_cast<uint64_t>(out_time == nullptr ? -NEUTRINO_EFAULT : -NEUTRINO_EINVAL);
                return Result::Continue;
            }

            NeutrinoWallTime snapshot{};
            if (!timekeeping::snapshot(snapshot)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EIO);
                return Result::Continue;
            }
            if (!vm::copy_to_user(proc->address_space,
                                  reinterpret_cast<uint64_t>(out_time),
                                  &snapshot,
                                  sizeof(snapshot))) {
                log_message(LogLevel::Warn,
                            "TimeGet: copy_to_user failed pid=%u address_space=%llx ptr=%llx size=%zu",
                            static_cast<unsigned>(proc->tid),
                            static_cast<unsigned long long>(proc->address_space),
                            static_cast<unsigned long long>(syscall::argument(frame, 0)),
                            sizeof(snapshot));
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EFAULT);
                return Result::Continue;
            }

            syscall::result_register(frame) = 0;
            return Result::Continue;
        }
        case SystemCall::ClockGet: {
            if (syscall::argument(frame, 0) == 0) {
                syscall::result_register(frame) = timekeeping::nanoseconds_since_boot();
                return Result::Continue;
            }
            if (syscall::argument(frame, 0) == 1) {
                NeutrinoWallTime snapshot{};
                if (!timekeeping::snapshot(snapshot) ||
                    snapshot.unix_seconds >
                        (UINT64_MAX - snapshot.nanoseconds) / 1000000000ull) {
                    syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EIO);
                    return Result::Continue;
                }
                syscall::result_register(frame) = snapshot.unix_seconds * 1000000000ull +
                            snapshot.nanoseconds;
                return Result::Continue;
            }
            syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EINVAL);
            return Result::Continue;
        }
        case SystemCall::RandomGet: {
            process::Task* proc = process::current();
            uint64_t user_address = syscall::argument(frame, 0);
            size_t length = static_cast<size_t>(syscall::argument(frame, 1));
            constexpr size_t kMaxRandomRequest = 1024 * 1024;
            if (proc == nullptr || length > kMaxRandomRequest ||
                (length != 0 && user_address == 0)) {
                syscall::result_register(frame) = static_cast<uint64_t>(length > kMaxRandomRequest ? -NEUTRINO_EINVAL : -NEUTRINO_EFAULT);
                return Result::Continue;
            }
            if (length != 0 &&
                !vm::validate_user_buffer(proc->address_space,
                                          user_address,
                                          length,
                                          true)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EFAULT);
                return Result::Continue;
            }

            uint8_t buffer[64];
            size_t offset = 0;
            while (offset < length) {
                size_t chunk = length - offset;
                if (chunk > sizeof(buffer)) {
                    chunk = sizeof(buffer);
                }
                if (!kernel_random::secure_fill(buffer, chunk)) {
                    memset(buffer, 0, sizeof(buffer));
                    syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EIO);
                    return Result::Continue;
                }
                if (!vm::copy_to_user(proc->address_space,
                                      user_address + offset,
                                      buffer,
                                      chunk)) {
                    memset(buffer, 0, sizeof(buffer));
                    syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EFAULT);
                    return Result::Continue;
                }
                offset += chunk;
            }
            memset(buffer, 0, sizeof(buffer));
            syscall::result_register(frame) = length;
            return Result::Continue;
        }
        case SystemCall::MapAnonymous: {
            process::Task* proc = process::current();
            uint64_t flags = syscall::argument(frame, 1);
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            if ((flags & ~(vm::kMapWrite | vm::kMapExecute)) != 0 ||
                syscall::argument(frame, 0) == 0) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EINVAL);
                return Result::Continue;
            }
            if (proc == nullptr ||
                !mapping_flags_allowed(*proc, flags, frame)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }
            size_t length = static_cast<size_t>(syscall::argument(frame, 0));
            uint64_t addr =
                mapping_within_limit(*proc, length)
                    ? vm::map_anonymous(proc->address_space, length, flags)
                    : 0;
            if ((flags & (vm::kMapWrite | vm::kMapExecute)) ==
                (vm::kMapWrite | vm::kMapExecute)) {
                log_message(LogLevel::Debug,
                            "W+X: pid=%u anonymous len=%zu result=%llx",
                            proc->pid,
                            length,
                            static_cast<unsigned long long>(addr));
            }
            syscall::result_register(frame) = (addr == 0) ? static_cast<uint64_t>(-NEUTRINO_ENOMEM) : addr;
            return Result::Continue;
        }
        case SystemCall::DynamicLoad: {
            process::Task* proc = process::current();
            char path[path_util::kMaxPathLength];
            if (proc == nullptr || syscall::argument(frame, 0) == 0 ||
                !vm::copy_user_string(proc->address_space,
                                      reinterpret_cast<const char*>(syscall::argument(frame, 0)),
                                      path,
                                      sizeof(path))) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EFAULT);
                return Result::Continue;
            }
            uint64_t address = loader::dynamic_load(*proc, path);
            syscall::result_register(frame) = address != 0 ? address : static_cast<uint64_t>(-NEUTRINO_ENOENT);
            return Result::Continue;
        }
        case SystemCall::DynamicSymbol: {
            process::Task* proc = process::current();
            char symbol[256];
            if (proc == nullptr || syscall::argument(frame, 1) == 0 ||
                !vm::copy_user_string(proc->address_space,
                                      reinterpret_cast<const char*>(syscall::argument(frame, 1)),
                                      symbol,
                                      sizeof(symbol))) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EFAULT);
                return Result::Continue;
            }
            uint64_t address = loader::dynamic_symbol(*proc, syscall::argument(frame, 0), symbol);
            syscall::result_register(frame) = address != 0 ? address : static_cast<uint64_t>(-NEUTRINO_ENOENT);
            return Result::Continue;
        }
        case SystemCall::DynamicClose: {
            process::Task* proc = process::current();
            syscall::result_register(frame) = proc != nullptr && loader::dynamic_close(*proc, syscall::argument(frame, 0))
                            ? 0
                            : static_cast<uint64_t>(-NEUTRINO_EBADF);
            return Result::Continue;
        }
        case SystemCall::MapAt: {
            process::Task* proc = process::current();
            uint64_t flags = syscall::argument(frame, 2);
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            if ((flags & ~(vm::kMapWrite | vm::kMapExecute)) != 0 ||
                syscall::argument(frame, 1) == 0) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EINVAL);
                return Result::Continue;
            }
            if (syscall::argument(frame, 0) != 0 &&
                ((syscall::argument(frame, 0) & 4095u) != 0 ||
                 !vm::is_user_range(syscall::argument(frame, 0), syscall::argument(frame, 1)))) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EINVAL);
                return Result::Continue;
            }
            if (proc == nullptr ||
                !mapping_flags_allowed(*proc, flags, frame)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }
            size_t length = static_cast<size_t>(syscall::argument(frame, 1));
            uint64_t addr =
                mapping_within_limit(*proc, length)
                    ? vm::map_at(
                          proc->address_space, syscall::argument(frame, 0), length, flags)
                    : 0;
            syscall::result_register(frame) = (addr == 0) ? static_cast<uint64_t>(-NEUTRINO_ENOMEM) : addr;
            return Result::Continue;
        }
        case SystemCall::Unmap: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            bool ok = vm::unmap_region(proc->address_space,
                                       syscall::argument(frame, 0),
                                       static_cast<size_t>(syscall::argument(frame, 1)));
            syscall::result_register(frame) = ok ? 0 : static_cast<uint64_t>(-NEUTRINO_EINVAL);
            return Result::Continue;
        }
        case SystemCall::ProtectMemory: {
            process::Task* proc = process::current();
            uint64_t flags = syscall::argument(frame, 2);
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            if ((flags & ~(vm::kMapWrite | vm::kMapExecute)) != 0 ||
                syscall::argument(frame, 1) == 0) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EINVAL);
                return Result::Continue;
            }
            if (!mapping_flags_allowed(*proc, flags, frame)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }
            if (proc == nullptr || syscall::argument(frame, 1) == 0 ||
                !mapping_flags_allowed(*proc, flags, frame) ||
                !vm::set_user_region_writable(
                    proc->address_space, syscall::argument(frame, 0), syscall::argument(frame, 1),
                    (flags & vm::kMapWrite) != 0) ||
                !vm::set_user_region_executable(
                    proc->address_space, syscall::argument(frame, 0), syscall::argument(frame, 1),
                    (flags & vm::kMapExecute) != 0)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EINVAL);
                if (proc != nullptr &&
                    (flags & (vm::kMapWrite | vm::kMapExecute)) ==
                        (vm::kMapWrite | vm::kMapExecute)) {
                    log_message(LogLevel::Error,
                                "W+X: pid=%u protect addr=%llx len=%llu failed",
                                proc->pid,
                                static_cast<unsigned long long>(syscall::argument(frame, 0)),
                                static_cast<unsigned long long>(syscall::argument(frame, 1)));
                }
                return Result::Continue;
            }
            if ((flags & (vm::kMapWrite | vm::kMapExecute)) ==
                (vm::kMapWrite | vm::kMapExecute)) {
                log_message(LogLevel::Debug,
                            "W+X: pid=%u protect addr=%llx len=%llu succeeded",
                            proc->pid,
                            static_cast<unsigned long long>(syscall::argument(frame, 0)),
                            static_cast<unsigned long long>(syscall::argument(frame, 1)));
            }
            syscall::result_register(frame) = 0;
            return Result::Continue;
        }
        case SystemCall::MapFilePrivate: {
            process::Task* proc = process::current();
            uint64_t flags = syscall::argument(frame, 3);
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            if ((flags & ~(vm::kMapWrite | vm::kMapExecute)) != 0 ||
                syscall::argument(frame, 2) == 0) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EINVAL);
                return Result::Continue;
            }
            if (proc == nullptr ||
                !mapping_flags_allowed(*proc, flags, frame)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }
            size_t length = static_cast<size_t>(syscall::argument(frame, 2));
            int64_t addr =
                mapping_within_limit(*proc, length)
                    ? file_io::map_file_private(
                          *proc,
                          static_cast<uint32_t>(syscall::argument(frame, 0)),
                          syscall::argument(frame, 1),
                          length,
                          flags)
                    : -NEUTRINO_ENOMEM;
            syscall::result_register(frame) = static_cast<uint64_t>(addr);
            return Result::Continue;
        }
        case SystemCall::MemoryWriteExecuteEnable: {
            process::Task* proc = process::current();
            if (proc == nullptr ||
                !require_capability(
                    *proc,
                    capabilities::CapabilityKind::MemoryWriteExecute,
                    frame)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }
            {
                sync::LockGuard guard(proc->resources->lock);
                proc->resources->write_execute_enabled = true;
            }
            syscall::result_register(frame) = 0;
            return Result::Continue;
        }
        case SystemCall::ThreadCreate: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            process::Task* thread = process::create_user_thread(
                *proc,
                syscall::argument(frame, 0),
                syscall::argument(frame, 1),
                static_cast<size_t>(syscall::argument(frame, 2)),
                syscall::argument(frame, 3));
            syscall::result_register(frame) = thread != nullptr
                            ? static_cast<uint64_t>(thread->tid)
                            : static_cast<uint64_t>(-NEUTRINO_EAGAIN);
            return Result::Continue;
        }
        case SystemCall::ThreadExit: {
            syscall::result_register(frame) = syscall::argument(frame, 0) & 0xFFFFu;
            return Result::Unschedule;
        }
        case SystemCall::ThreadJoin: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            int64_t result = -NEUTRINO_EFAULT;
            bool blocked = false;
            if (!process::join_thread(*proc,
                                      static_cast<uint32_t>(syscall::argument(frame, 0)),
                                      result,
                                      blocked)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EINVAL);
                return Result::Continue;
            }
            if (blocked) {
                syscall::result_register(frame) = 0;
                return Result::Reschedule;
            }
            syscall::result_register(frame) = static_cast<uint64_t>(result);
            return Result::Continue;
        }
        case SystemCall::ThreadDetach: {
            process::Task* proc = process::current();
            syscall::result_register(frame) = proc != nullptr && process::detach_thread(
                            *proc, static_cast<uint32_t>(syscall::argument(frame, 0)))
                            ? 0
                            : static_cast<uint64_t>(-NEUTRINO_EINVAL);
            return Result::Continue;
        }
        case SystemCall::FutexWait: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            int64_t result = process::futex_wait(
                *proc,
                syscall::argument(frame, 0),
                static_cast<uint32_t>(syscall::argument(frame, 1)));
            syscall::result_register(frame) = static_cast<uint64_t>(result);
            return result == 0 ? Result::Reschedule : Result::Continue;
        }
        case SystemCall::FutexWake: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            uint64_t address = syscall::argument(frame, 0);
            if ((address & 3u) != 0 || !vm::is_user_range(address, sizeof(uint32_t))) {
                syscall::result_register(frame) = static_cast<uint64_t>(
                    (address & 3u) != 0 ? -NEUTRINO_EINVAL : -NEUTRINO_EFAULT);
                return Result::Continue;
            }
            syscall::result_register(frame) = process::futex_wake(
                *proc,
                syscall::argument(frame, 0),
                static_cast<size_t>(syscall::argument(frame, 1)));
            return Result::Continue;
        }
        case SystemCall::FutexWaitTimed: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            int64_t result = process::futex_wait_timed(
                *proc,
                syscall::argument(frame, 0),
                static_cast<uint32_t>(syscall::argument(frame, 1)),
                syscall::argument(frame, 2));
            syscall::result_register(frame) = static_cast<uint64_t>(result);
            return result == 0 ? Result::Reschedule : Result::Continue;
        }
        case SystemCall::ThreadId: {
            process::Task* proc = process::current();
            syscall::result_register(frame) = proc != nullptr ? proc->tid : 0;
            return Result::Continue;
        }
        case SystemCall::ProcessId: {
            process::Task* proc = process::current();
            syscall::result_register(frame) = proc != nullptr ? proc->pid : 0;
            return Result::Continue;
        }
        case SystemCall::ThreadSetTls: {
            process::Task* proc = process::current();
            syscall::result_register(frame) =
                proc != nullptr && process::set_thread_tls(*proc, syscall::argument(frame, 0))
                    ? 0
                    : static_cast<uint64_t>(-NEUTRINO_EINVAL);
            return Result::Continue;
        }
        case SystemCall::ThreadGetTls: {
            process::Task* proc = process::current();
            syscall::result_register(frame) = proc != nullptr ? proc->fs_base : 0;
            return Result::Continue;
        }
        case SystemCall::ProcessEventSend: {
            process::Task* proc = process::current();
            process::Task* target =
                process::find_by_tid(static_cast<uint32_t>(syscall::argument(frame, 0)));
            if (proc == nullptr || target == nullptr ||
                (target->pid != proc->pid &&
                 !require_capability(
                     *proc,
                     capabilities::CapabilityKind::ProcessControl,
                     frame))) {
                syscall::result_register(frame) = static_cast<uint64_t>(target == nullptr ? -NEUTRINO_ESRCH : -NEUTRINO_EACCES);
                return Result::Continue;
            }
            process::ProcessEvent event{
                .type = static_cast<uint32_t>(syscall::argument(frame, 1)),
                .sender_process_id = proc->pid,
                .value = syscall::argument(frame, 2),
            };
            syscall::result_register(frame) =
                process::send_event(*proc, target->tid, event)
                    ? 0
                    : static_cast<uint64_t>(-NEUTRINO_EAGAIN);
            return Result::Continue;
        }
        case SystemCall::ProcessEventReceive: {
            process::Task* proc = process::current();
            if (proc == nullptr || syscall::argument(frame, 0) == 0) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EFAULT);
                return Result::Continue;
            }
            process::ProcessEvent event{};
            int64_t result = process::receive_event(
                *proc,
                event,
                (syscall::argument(frame, 1) & 1u) != 0);
            if (result == 0 &&
                !vm::copy_to_user(proc->address_space,
                                  syscall::argument(frame, 0),
                                  &event,
                                  sizeof(event))) {
                result = -NEUTRINO_EFAULT;
            }
            syscall::result_register(frame) = static_cast<uint64_t>(result);
            return result == 1 ? Result::Reschedule : Result::Continue;
        }
        case SystemCall::ProcessControl: {
            process::Task* proc = process::current();
            process::Task* target =
                process::find_by_tid(static_cast<uint32_t>(syscall::argument(frame, 0)));
            uint32_t action = static_cast<uint32_t>(syscall::argument(frame, 1));
            if (proc == nullptr || target == nullptr ||
                (target->pid != proc->pid &&
                 !require_capability(
                     *proc,
                     capabilities::CapabilityKind::ProcessControl,
                     frame)) ||
                !process::control_group(
                    *proc,
                    target->tid,
                    action,
                    static_cast<uint16_t>(syscall::argument(frame, 2)))) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EINVAL);
                return Result::Continue;
            }
            syscall::result_register(frame) = 0;
            return target->pid == proc->pid &&
                           (action == 1 || action == 2)
                       ? Result::Reschedule
                       : Result::Continue;
        }
        case SystemCall::ProcessWaitChild: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            int64_t result = process::wait_child(
                *proc,
                static_cast<uint32_t>(syscall::argument(frame, 0)),
                (syscall::argument(frame, 1) & 1u) != 0);
            syscall::result_register(frame) = static_cast<uint64_t>(result);
            return result == 0 ? Result::Reschedule : Result::Continue;
        }
        case SystemCall::ProcessSetGroup: {
            process::Task* proc = process::current();
            process::Task* target =
                syscall::argument(frame, 0) == 0
                    ? proc
                    : process::find_by_tid(
                          static_cast<uint32_t>(syscall::argument(frame, 0)));
            bool own_child =
                proc != nullptr && target != nullptr &&
                target->resources != nullptr &&
                target->resources->parent_process_id == proc->pid;
            if (proc == nullptr || target == nullptr ||
                (target->pid != proc->pid && !own_child &&
                 !require_capability(
                     *proc,
                     capabilities::CapabilityKind::ProcessControl,
                     frame))) {
                syscall::result_register(frame) = static_cast<uint64_t>(target == nullptr ? -NEUTRINO_ESRCH : -NEUTRINO_EACCES);
                return Result::Continue;
            }
            syscall::result_register(frame) = process::set_process_group(
                            *proc,
                            target->tid,
                            static_cast<uint32_t>(syscall::argument(frame, 1)))
                            ? 0
                            : static_cast<uint64_t>(-NEUTRINO_EPERM);
            return Result::Continue;
        }
        case SystemCall::ProcessGetGroup:
        case SystemCall::ProcessGetSession: {
            SystemCall operation = static_cast<SystemCall>(syscall::result_register(frame));
            process::Task* proc = process::current();
            process::Task* target =
                syscall::argument(frame, 0) == 0
                    ? proc
                    : process::find_by_tid(
                          static_cast<uint32_t>(syscall::argument(frame, 0)));
            if (proc == nullptr || target == nullptr ||
                (target->pid != proc->pid &&
                 !require_capability(
                     *proc,
                     capabilities::CapabilityKind::ProcessInspect,
                     frame))) {
                syscall::result_register(frame) = static_cast<uint64_t>(target == nullptr ? -NEUTRINO_ESRCH : -NEUTRINO_EACCES);
                return Result::Continue;
            }
            syscall::result_register(frame) =
                operation == SystemCall::ProcessGetGroup
                    ? process::process_group_id(*target)
                    : process::session_id(*target);
            return Result::Continue;
        }
        case SystemCall::ProcessCreateSession: {
            process::Task* proc = process::current();
            syscall::result_register(frame) =
                proc != nullptr && process::create_session(*proc)
                    ? static_cast<uint64_t>(proc->pid)
                    : static_cast<uint64_t>(-NEUTRINO_EPERM);
            return Result::Continue;
        }
        case SystemCall::ProcessSetForeground: {
            process::Task* proc = process::current();
            syscall::result_register(frame) =
                proc != nullptr &&
                        process::set_foreground_group(
                            *proc,
                            static_cast<uint32_t>(syscall::argument(frame, 0)))
                    ? 0
                    : static_cast<uint64_t>(-NEUTRINO_EPERM);
            return Result::Continue;
        }
        case SystemCall::ProcessGetForeground: {
            process::Task* proc = process::current();
            syscall::result_register(frame) =
                proc != nullptr
                    ? process::foreground_group(*proc)
                    : static_cast<uint64_t>(-NEUTRINO_EIO);
            return Result::Continue;
        }
        case SystemCall::ProcessSetLimits:
        case SystemCall::ProcessGetLimits:
        case SystemCall::ProcessGetUsage: {
            process::Task* proc = process::current();
            process::Task* target =
                syscall::argument(frame, 0) == 0
                    ? proc
                    : process::find_by_tid(
                          static_cast<uint32_t>(syscall::argument(frame, 0)));
            SystemCall operation = static_cast<SystemCall>(syscall::result_register(frame));
            bool external =
                proc != nullptr && target != nullptr &&
                target->pid != proc->pid;
            capabilities::CapabilityKind permission =
                operation == SystemCall::ProcessSetLimits
                    ? capabilities::CapabilityKind::ProcessControl
                    : capabilities::CapabilityKind::ProcessInspect;
            if (proc == nullptr || target == nullptr || syscall::argument(frame, 1) == 0 ||
                (external &&
                 !require_capability(*proc, permission, frame))) {
                syscall::result_register(frame) = static_cast<uint64_t>(target == nullptr ? -NEUTRINO_ESRCH :
                    syscall::argument(frame, 1) == 0 ? -NEUTRINO_EFAULT : -NEUTRINO_EACCES);
                return Result::Continue;
            }
            if (operation == SystemCall::ProcessSetLimits) {
                process::ProcessLimits requested{};
                process::ProcessLimits current{};
                if (!vm::copy_from_user(proc->address_space,
                                        &requested,
                                        syscall::argument(frame, 1),
                                        sizeof(requested))) {
                    syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EFAULT);
                    return Result::Continue;
                }
                if (!process::get_limits(*target, current) ||
                    (!external &&
                     (requested.max_threads > current.max_threads ||
                      requested.max_descriptors >
                          current.max_descriptors ||
                      requested.max_file_handles >
                          current.max_file_handles ||
                      requested.max_directory_handles >
                          current.max_directory_handles ||
                      requested.max_virtual_bytes >
                          current.max_virtual_bytes ||
                      requested.max_cpu_ticks >
                          current.max_cpu_ticks)) ||
                    !process::set_limits(*target, requested)) {
                    syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EINVAL);
                } else {
                    syscall::result_register(frame) = 0;
                }
                return Result::Continue;
            }
            if (operation == SystemCall::ProcessGetLimits) {
                process::ProcessLimits limits{};
                syscall::result_register(frame) =
                    process::get_limits(*target, limits) &&
                            vm::copy_to_user(proc->address_space,
                                             syscall::argument(frame, 1),
                                             &limits,
                                             sizeof(limits))
                        ? 0
                        : static_cast<uint64_t>(-NEUTRINO_EFAULT);
                return Result::Continue;
            }
            process::ProcessUsage usage{};
            syscall::result_register(frame) =
                process::get_usage(*target, usage) &&
                        vm::copy_to_user(proc->address_space,
                                         syscall::argument(frame, 1),
                                         &usage,
                                         sizeof(usage))
                    ? 0
                    : static_cast<uint64_t>(-NEUTRINO_EFAULT);
            return Result::Continue;
        }
        case SystemCall::ProcessTrace: {
            process::Task* proc = process::current();
            if (proc == nullptr ||
                !require_capability(
                    *proc,
                    capabilities::CapabilityKind::ProcessTrace,
                    frame)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }
            uint32_t target = static_cast<uint32_t>(syscall::argument(frame, 0));
            uint32_t operation = static_cast<uint32_t>(syscall::argument(frame, 1));
            bool ok = false;
            switch (operation) {
                case 1:
                    ok = process::trace_attach(*proc, target);
                    break;
                case 2:
                    ok = process::trace_detach(*proc, target);
                    break;
                case 3:
                    ok = process::trace_read_memory(
                        *proc, target, syscall::argument(frame, 2), syscall::argument(frame, 3), syscall::argument(frame, 4));
                    break;
                case 4:
                    ok = process::trace_write_memory(
                        *proc, target, syscall::argument(frame, 2), syscall::argument(frame, 3), syscall::argument(frame, 4));
                    break;
                case 5:
                    ok = process::trace_get_registers(
                        *proc, target, syscall::argument(frame, 3), syscall::argument(frame, 4));
                    break;
                case 6:
                    ok = process::trace_stopped(*proc, target);
                    break;
                default:
                    break;
            }
            syscall::result_register(frame) = ok ? 0 : static_cast<uint64_t>(-NEUTRINO_EINVAL);
            return Result::Continue;
        }
        case SystemCall::ChangeSlot: {
            process::Task* proc = process::current();
            if (proc == nullptr ||
                !require_capability(
                    *proc,
                    capabilities::CapabilityKind::GraphicalSession,
                    frame)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }
            uint32_t slot = static_cast<uint32_t>(syscall::argument(frame, 0));
            syscall::result_register(frame) = descriptor::framebuffer_activate_for_process(*proc,
                                                                      slot)
                            ? 0
                            : static_cast<uint64_t>(-NEUTRINO_EINVAL);
            return Result::Continue;
        }
        case SystemCall::PrincipalCreate: {
            process::Task* proc = process::current();
            if (proc == nullptr ||
                !require_capability(*proc,
                                    capabilities::CapabilityKind::IdentityManage,
                                    frame)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }
            users::User* backing_user = users::from_handle(syscall::argument(frame, 0));
            if (syscall::argument(frame, 0) != 0 && backing_user == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EINVAL);
                return Result::Continue;
            }
            uint64_t allowed_mask = syscall::argument(frame, 1);
            capabilities::Principal* principal =
                capabilities::create_principal(backing_user, allowed_mask);
            syscall::result_register(frame) = principal != nullptr ? capabilities::principal_handle(principal)
                : static_cast<uint64_t>(-NEUTRINO_ENOMEM);
            return Result::Continue;
        }
        case SystemCall::PrincipalSet: {
            process::Task* proc = process::current();
            if (proc == nullptr ||
                !require_capability(*proc,
                                    capabilities::CapabilityKind::IdentityManage,
                                    frame)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }
            auto* principal =
                capabilities::principal_acquire_from_handle(syscall::argument(frame, 0));
            if (principal == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EINVAL);
                return Result::Continue;
            }
            sync::LockGuard resource_guard(proc->resources->lock);
            if (proc->resources->principal != nullptr) {
                capabilities::principal_release(proc->resources->principal);
            }
            proc->resources->principal = principal;
            capabilities::cap_table_clear(proc->resources->cap_handles,
                                          capabilities::kMaxProcessCapabilities);
            syscall::result_register(frame) = 0;
            return Result::Continue;
        }
        case SystemCall::CapabilityGrant: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            capabilities::CapabilityKind kind{};
            if (!capabilities::capability_from_value(syscall::argument(frame, 0), kind)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EINVAL);
                return Result::Continue;
            }
            sync::LockGuard resource_guard(proc->resources->lock);
            if (proc->resources->principal == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }
            capabilities::CapabilityToken* token =
                capabilities::issue_token(*proc->resources->principal, kind);
            if (token == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ENOMEM);
                return Result::Continue;
            }
            uint64_t handle = 0;
            if (!capabilities::cap_table_insert(proc->resources->cap_handles,
                                                capabilities::kMaxProcessCapabilities,
                                                token,
                                                handle)) {
                capabilities::discard_unreferenced_token(token);
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EMFILE);
                return Result::Continue;
            }
            syscall::result_register(frame) = handle;
            return Result::Continue;
        }
        case SystemCall::CapabilityPass: {
            process::Task* proc = process::current();
            if (proc == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            process::Task* child = process::find_by_tid(static_cast<uint32_t>(syscall::argument(frame, 0)));
            const uint64_t* user_handles = reinterpret_cast<const uint64_t*>(syscall::argument(frame, 1));
            size_t handle_count = static_cast<size_t>(syscall::argument(frame, 2) & 0xFFFF);
            constexpr size_t kMaxHandles = 8;
            if (handle_count > kMaxHandles) {
                handle_count = kMaxHandles;
            }
            if (child == nullptr || !child->has_context) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ESRCH);
                return Result::Continue;
            }
            bool own_child = child->resources != nullptr &&
                             child->resources->parent_process_id == proc->pid;
            if (!own_child &&
                !require_capability(
                    *proc,
                    capabilities::CapabilityKind::ProcessControl,
                    frame)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }
            ResourcePairGuard resource_guard(*proc->resources,
                                             *child->resources);
            uint64_t local_handles[kMaxHandles];
            if (handle_count > 0) {
                if (!vm::copy_from_user(proc->address_space,
                                        local_handles,
                                        reinterpret_cast<uint64_t>(user_handles),
                                        handle_count * sizeof(uint64_t))) {
                    syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EFAULT);
                    return Result::Continue;
                }
                if (!capabilities::cap_table_copy_handles(
                        child->resources->cap_handles,
                        capabilities::kMaxProcessCapabilities,
                        proc->resources->cap_handles,
                        capabilities::kMaxProcessCapabilities,
                        local_handles,
                        handle_count)) {
                    syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EINVAL);
                    return Result::Continue;
                }
            }
            syscall::result_register(frame) = 0;
            return Result::Continue;
        }
        case SystemCall::UserCreate: {
            process::Task* proc = process::current();
            if (proc == nullptr ||
                !require_capability(*proc,
                                    capabilities::CapabilityKind::IdentityManage,
                                    frame)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }
            char name[32];
            if (!vm::copy_user_string(proc->address_space,
                                      reinterpret_cast<const char*>(syscall::argument(frame, 0)),
                                      name,
                                      sizeof(name))) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EFAULT);
                return Result::Continue;
            }
            uint64_t caps = syscall::argument(frame, 1);
            users::User* user = users::create(name, caps);
            syscall::result_register(frame) = user != nullptr ? users::handle_for(user)
                : static_cast<uint64_t>(-NEUTRINO_EIO);
            return Result::Continue;
        }
        case SystemCall::UserFind: {
            process::Task* proc = process::current();
            if (proc == nullptr ||
                !require_capability(*proc,
                                    capabilities::CapabilityKind::IdentityManage,
                                    frame)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }
            char name[32];
            if (!vm::copy_user_string(proc->address_space,
                                      reinterpret_cast<const char*>(syscall::argument(frame, 0)),
                                      name,
                                      sizeof(name))) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EFAULT);
                return Result::Continue;
            }
            users::User* user = users::find(name);
            syscall::result_register(frame) = user != nullptr ? users::handle_for(user)
                : static_cast<uint64_t>(-NEUTRINO_ENOENT);
            return Result::Continue;
        }
        case SystemCall::UserBumpGeneration: {
            process::Task* proc = process::current();
            if (proc == nullptr ||
                !require_capability(*proc,
                                    capabilities::CapabilityKind::IdentityManage,
                                    frame)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }
            auto* user = users::from_handle(syscall::argument(frame, 0));
            if (user != nullptr) {
                users::bump_generation(*user);
                syscall::result_register(frame) = 0;
            } else {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EINVAL);
            }
            return Result::Continue;
        }
        case SystemCall::UserSetPassword: {
            process::Task* proc = process::current();
            if (proc == nullptr ||
                !require_capability(*proc,
                                    capabilities::CapabilityKind::IdentityManage,
                                    frame)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }
            auto* user = users::from_handle(syscall::argument(frame, 0));
            const auto* user_salt = reinterpret_cast<const uint8_t*>(syscall::argument(frame, 1));
            const auto* user_hash = reinterpret_cast<const uint8_t*>(syscall::argument(frame, 2));
            uint32_t iterations = static_cast<uint32_t>(syscall::argument(frame, 3));
            uint8_t salt[16];
            uint8_t hash[32];
            if (user == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EINVAL);
            } else if (!vm::copy_from_user(proc->address_space, salt, reinterpret_cast<uint64_t>(user_salt), sizeof(salt)) ||
                       !vm::copy_from_user(proc->address_space, hash, reinterpret_cast<uint64_t>(user_hash), sizeof(hash))) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EFAULT);
            } else {
                syscall::result_register(frame) = users::set_password(*user, salt, hash, iterations)
                    ? 0 : static_cast<uint64_t>(-NEUTRINO_EINVAL);
            }
            return Result::Continue;
        }
        case SystemCall::UserInfo: {
            process::Task* proc = process::current();
            if (proc == nullptr ||
                !require_capability(*proc,
                                    capabilities::CapabilityKind::IdentityManage,
                                    frame)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EACCES);
                return Result::Continue;
            }
            auto* user = users::from_handle(syscall::argument(frame, 0));
            auto* user_info = reinterpret_cast<syscall::UserInfo*>(syscall::argument(frame, 1));
            if (user == nullptr || user_info == nullptr) {
                syscall::result_register(frame) = static_cast<uint64_t>(user_info == nullptr ? -NEUTRINO_EFAULT : -NEUTRINO_EINVAL);
                return Result::Continue;
            }
            users::UserInfo snapshot{};
            if (!users::snapshot_info(*user, snapshot)) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EIO);
                return Result::Continue;
            }
            syscall::UserInfo info{};
            info.id_machine = snapshot.id_machine;
            info.id_local = snapshot.id_local;
            for (size_t i = 0; i < sizeof(info.name); ++i) {
                info.name[i] = snapshot.name[i];
                if (snapshot.name[i] == '\0') {
                    break;
                }
            }
            info.allowed_caps = snapshot.allowed_caps;
            info.generation = snapshot.generation;
            info.password_set = snapshot.password_set;
            info.active = snapshot.active;
            if (!vm::copy_to_user(proc->address_space,
                                  reinterpret_cast<uint64_t>(user_info),
                                  &info,
                                  sizeof(info))) {
                syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_EFAULT);
            } else {
                syscall::result_register(frame) = 0;
            }
            return Result::Continue;
        }
        default: {
            log_message(LogLevel::Warn,
                        "Unhandled syscall %llx",
                        syscall::syscall_number(frame));
            syscall::result_register(frame) = static_cast<uint64_t>(-NEUTRINO_ENOSYS);
            return Result::Continue;
        }
    }
}

}  // namespace syscall
