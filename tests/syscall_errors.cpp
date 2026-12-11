#include "syscall.hpp"
#include "syscall_errors.hpp"

int main(uint64_t, uint64_t) {
    long serial = descriptor_open(static_cast<uint32_t>(descriptor_defs::Type::Serial), 0);
    if (serial < 0) return 1;
    const char* error = check_syscall_errors();
    const char* text = error ? error : "syscall errors: raw checks passed\n";
    size_t length = 0;
    while (text[length]) ++length;
    descriptor_write(static_cast<uint32_t>(serial), text, length);
    if (!error) {
        long pid = child("@sys/libc-errors.elf", "", 0, "@sys");
        if (pid > 0) {
            long status = process_wait_child(static_cast<uint32_t>(pid));
            if (status >= 0 && (status & 0xffff) == 0) {
                void* restricted = principal_create(nullptr, 0);
                if (restricted == nullptr || principal_set(restricted) != 0) return 2;
                if (raw_syscall2(SystemCall::MachineSettingsSet, 0, 0) != -NEUTRINO_EACCES ||
                    raw_syscall2(SystemCall::MapAnonymous, 4096, 3) != -NEUTRINO_EACCES ||
                    raw_syscall1(SystemCall::UserFind, 0) != -NEUTRINO_EACCES) return 3;
                const char success[] = "syscall errors: all checks passed\n";
                descriptor_write(static_cast<uint32_t>(serial), success, sizeof(success) - 1);
            }
        }
    }
    for (;;) sleep_ms(1000);
}
