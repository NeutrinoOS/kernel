#pragma once

#include "neutrino_errno.h"

#include <stddef.h>
#include <stdint.h>

enum neutrino_system_call {
    NEUTRINO_SYSTEM_INFO = 2,
    NEUTRINO_EXIT = 3,
    NEUTRINO_SLEEP = 5,
    NEUTRINO_TIME_GET = 6,
    NEUTRINO_CLOCK_GET = 7,
    NEUTRINO_RANDOM_GET = 8,
    NEUTRINO_DESCRIPTOR_OPEN = 9,
    NEUTRINO_DESCRIPTOR_READ = 10,
    NEUTRINO_DESCRIPTOR_WRITE = 11,
    NEUTRINO_DESCRIPTOR_CLOSE = 12,
    NEUTRINO_FILE_OPEN = 19,
    NEUTRINO_FILE_OPEN_FLAGS = 20,
    NEUTRINO_FILE_CREATE = 22,
    NEUTRINO_FILE_CLOSE = 24,
    NEUTRINO_FILE_READ = 25,
    NEUTRINO_FILE_READ_AT = 26,
    NEUTRINO_FILE_WRITE = 27,
    NEUTRINO_FILE_SEEK = 28,
    NEUTRINO_FILE_STAT = 29,
    NEUTRINO_PATH_STAT = 30,
    NEUTRINO_FILE_SYNC = 31,
    NEUTRINO_FILE_REMOVE = 32,
    NEUTRINO_DIRECTORY_OPEN = 35,
    NEUTRINO_DIRECTORY_READ = 38,
    NEUTRINO_DIRECTORY_CLOSE = 39,
    NEUTRINO_DIRECTORY_CREATE = 40,
    NEUTRINO_DIRECTORY_REMOVE = 41,
    NEUTRINO_SYNC = 42,
    NEUTRINO_MAP_ANONYMOUS = 45,
    NEUTRINO_MAP_AT = 46,
    NEUTRINO_MAP_FILE_PRIVATE = 47,
    NEUTRINO_PROTECT_MEMORY = 48,
    NEUTRINO_UNMAP = 49,
    NEUTRINO_THREAD_CREATE = 50,
    NEUTRINO_THREAD_EXIT = 51,
    NEUTRINO_THREAD_JOIN = 52,
    NEUTRINO_THREAD_DETACH = 53,
    NEUTRINO_THREAD_ID = 54,
    NEUTRINO_FUTEX_WAIT = 57,
    NEUTRINO_FUTEX_WAIT_TIMED = 58,
    NEUTRINO_FUTEX_WAKE = 59,
    NEUTRINO_PROCESS_ID = 60,
    NEUTRINO_PROCESS_SET_CWD = 64,
    NEUTRINO_PROCESS_GET_CWD = 65,
    NEUTRINO_PROCESS_SET_LIMITS = 76,
    NEUTRINO_PROCESS_GET_LIMITS = 77,
    NEUTRINO_DYNAMIC_LOAD = 100,
    NEUTRINO_DYNAMIC_SYMBOL = 101,
    NEUTRINO_DYNAMIC_CLOSE = 102,
    NEUTRINO_MEMORY_WRITE_EXECUTE_ENABLE = 103,
};

enum {
    NEUTRINO_MAP_WRITE = 1u << 0,
    NEUTRINO_MAP_EXECUTE = 1u << 1,
    NEUTRINO_DESCRIPTOR_CONSOLE = 0x001u,
    NEUTRINO_STDIN = 0x00010000u,
    NEUTRINO_STDOUT = 0x00010001u,
    NEUTRINO_STDERR = 0x00010002u,
    NEUTRINO_FILE_OPEN_READ = 1u << 0,
    NEUTRINO_FILE_OPEN_WRITE = 1u << 1,
    NEUTRINO_FILE_OPEN_CREATE = 1u << 2,
    NEUTRINO_FILE_OPEN_EXCLUSIVE = 1u << 3,
    NEUTRINO_FILE_OPEN_APPEND = 1u << 4,
    NEUTRINO_FILE_METADATA_DIRECTORY = 1u << 0,
};

struct neutrino_descriptor_wait {
    uint32_t handle;
    uint32_t events;
    uint32_t revents;
    uint32_t reserved;
};

struct neutrino_file_metadata {
    uint64_t size;
    uint64_t modified_nanoseconds;
    uint32_t flags;
    uint32_t reserved;
};

struct neutrino_process_limits {
    uint32_t max_threads;
    uint32_t max_descriptors;
    uint32_t max_file_handles;
    uint32_t max_directory_handles;
    uint64_t max_virtual_bytes;
    uint64_t max_cpu_ticks;
};

struct neutrino_wall_time {
    uint64_t unix_seconds;
    uint32_t nanoseconds;
    uint16_t year;
    uint8_t month;
    uint8_t day;
    uint8_t hour;
    uint8_t minute;
    uint8_t second;
    uint8_t weekday;
    uint8_t reserved[3];
};

enum {
    NEUTRINO_DIRECTORY_ENTRY_DIRECTORY = 1u << 0,
};

struct neutrino_directory_entry {
    char name[64];
    uint32_t flags;
    uint32_t reserved;
    uint64_t size;
};

_Static_assert(sizeof(struct neutrino_wall_time) == 24,
               "Neutrino wall-time ABI mismatch");
_Static_assert(sizeof(struct neutrino_directory_entry) == 80,
               "Neutrino directory-entry ABI mismatch");
_Static_assert(sizeof(struct neutrino_file_metadata) == 24,
               "Neutrino file-metadata ABI mismatch");
_Static_assert(sizeof(struct neutrino_process_limits) == 32,
               "Neutrino process-limits ABI mismatch");

static inline long neutrino_raw_syscall4(long number,
                                         long argument1,
                                         long argument2,
                                         long argument3,
                                         long argument4) {
#if defined(__x86_64__)
    register long r10 __asm__("r10") = argument4;
    long result;
    __asm__ volatile("syscall"
                     : "=a"(result)
                     : "a"(number),
                       "D"(argument1),
                       "S"(argument2),
                       "d"(argument3),
                       "r"(r10)
                     : "rcx", "r11", "memory");
    return result;
#elif defined(__aarch64__)
    register long x0 __asm__("x0") = argument1;
    register long x1 __asm__("x1") = argument2;
    register long x2 __asm__("x2") = argument3;
    register long x3 __asm__("x3") = argument4;
    register long x6 __asm__("x6") = 0;
    register long x7 __asm__("x7") = 0;
    register long x8 __asm__("x8") = number;
    __asm__ volatile("svc #0"
                     : "+r"(x0)
                     : "r"(x1), "r"(x2), "r"(x3), "r"(x6), "r"(x7),
                       "r"(x8)
                     : "cc", "memory");
    return x0;
#else
#error "Neutrino raw syscalls are not implemented for this architecture"
#endif
}

static inline long neutrino_raw_syscall3(long number,
                                         long argument1,
                                         long argument2,
                                         long argument3) {
    return neutrino_raw_syscall4(
        number, argument1, argument2, argument3, 0);
}

static inline long neutrino_raw_syscall2(long number,
                                         long argument1,
                                         long argument2) {
    return neutrino_raw_syscall4(number, argument1, argument2, 0, 0);
}

static inline long neutrino_raw_syscall1(long number, long argument1) {
    return neutrino_raw_syscall4(number, argument1, 0, 0, 0);
}

static inline long neutrino_raw_syscall0(long number) {
    return neutrino_raw_syscall4(number, 0, 0, 0, 0);
}

static inline void neutrino_cpu_relax(void) {
#if defined(__aarch64__)
    __asm__ volatile("yield" ::: "memory");
#else
    __asm__ volatile("pause" ::: "memory");
#endif
}
