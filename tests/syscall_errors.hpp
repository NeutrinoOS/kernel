#pragma once

// Run in a real userspace task so immediate and scheduler-completed results
// cross the production architecture entry/return path.
static const char* check_syscall_errors() {
    if (abi_major() != 3 || abi_minor() != 0) return "error ABI version";
    if (raw_syscall0(static_cast<SystemCall>(0xffff)) != -NEUTRINO_ENOSYS)
        return "unknown syscall errno";
    if (file_open(nullptr) != -NEUTRINO_EFAULT) return "file path fault errno";
    if (file_open("") != -NEUTRINO_ENOENT) return "empty path errno";
    if (file_open("@sys/no-such-error-test-file") != -NEUTRINO_ENOENT)
        return "missing file errno";
    if (file_open("@sys") != -NEUTRINO_EISDIR) return "file is directory errno";
    if (file_close(0xffffffffu) != -NEUTRINO_EBADF) return "file close errno";
    if (file_sync(0xffffffffu) != -NEUTRINO_EBADF) return "file sync errno";
    char buffer[512];
    if (file_read(0xffffffffu, buffer, 1) != -NEUTRINO_EBADF)
        return "file read errno";
    if (descriptor_read(0xffffffffu, buffer, 1) != -NEUTRINO_EBADF)
        return "descriptor read errno";
    if (directory_close(0xffffffffu) != -NEUTRINO_EBADF)
        return "directory close errno";
    if (raw_syscall2(SystemCall::MapAnonymous, 0, 0) != -NEUTRINO_EINVAL)
        return "zero map errno";
    if (raw_syscall2(SystemCall::MapAnonymous, 4096, 0x100) != -NEUTRINO_EINVAL)
        return "map flags errno";
    if (raw_syscall4(SystemCall::MapFilePrivate, 0xffffffffu, 0, 4096, 0)
        != -NEUTRINO_EBADF) return "file mapping handle errno";
    if (raw_syscall2(SystemCall::FileOpenFlags, reinterpret_cast<long>("@sys"), 0)
        != -NEUTRINO_EINVAL) return "open flags errno";
    if (raw_syscall2(SystemCall::ProcessGetCwd, reinterpret_cast<long>(buffer), 1)
        != -NEUTRINO_ERANGE) return "cwd short buffer errno";
    if (random_get(nullptr, 1) != -NEUTRINO_EFAULT) return "random pointer errno";
    if (random_get(buffer, 1024 * 1024 + 1) != -NEUTRINO_EINVAL)
        return "random length errno";
    alignas(4) uint32_t word = 1;
    if (futex_wait(&word, 0) != -NEUTRINO_EAGAIN) return "futex mismatch errno";
    if (futex_wait(nullptr, 0) != -NEUTRINO_EFAULT) return "futex pointer errno";
    if (futex_wait(reinterpret_cast<uint32_t*>(reinterpret_cast<uintptr_t>(&word) + 1), 0)
        != -NEUTRINO_EINVAL) return "futex alignment errno";
    if (raw_syscall3(SystemCall::FutexWaitTimed, reinterpret_cast<long>(&word), 0, 0)
        != -NEUTRINO_EAGAIN) return "futex mismatch precedes timeout";
    if (raw_syscall3(SystemCall::FutexWaitTimed, reinterpret_cast<long>(&word), 1, 0)
        != -NEUTRINO_ETIMEDOUT) return "immediate futex timeout errno";
    if (raw_syscall3(SystemCall::FutexWaitTimed, reinterpret_cast<long>(&word), 1, 1000000)
        != -NEUTRINO_ETIMEDOUT) return "scheduled futex timeout errno";
    if (process_wait_child(0xffffffffu, true) != -NEUTRINO_ECHILD)
        return "missing child errno";
    const long flags = static_cast<long>(descriptor_defs::Flag::Readable) |
                       static_cast<long>(descriptor_defs::Flag::Writable) |
                       static_cast<long>(descriptor_defs::Flag::Async);
    long pipe = pipe_open_new(flags);
    if (pipe < 0) return "error test pipe open";
    long result = descriptor_read(static_cast<uint32_t>(pipe), buffer, 1);
    descriptor_close(static_cast<uint32_t>(pipe));
    if (result != -NEUTRINO_EAGAIN) return "nonblocking pipe errno";
    return nullptr;
}
