// Runs as PID 1 under the production kernel, through the normal ELF loader.
#include "syscall.hpp"
#include "../syscall_errors.hpp"

namespace {
uint32_t serial_handle;
uint32_t stop_worker;
uint64_t progress;
uint64_t tls_cookie;

void message(const char* text) {
    size_t length = 0;
    while (text[length]) ++length;
    descriptor_write(serial_handle, text, length);
}

[[noreturn]] void fail(const char* reason) {
    message("ARM64 userspace FAIL: ");
    message(reason);
    message("\n");
    for (;;) sleep_ms(1000);
}

long run_media_tool(const char* path, const char* arguments, char* capture = nullptr, size_t capacity = 0) {
    size_t captured = 0;
    const uint64_t flags = static_cast<uint64_t>(descriptor_defs::Flag::Readable) |
                           static_cast<uint64_t>(descriptor_defs::Flag::Writable) |
                           static_cast<uint64_t>(descriptor_defs::Flag::Async);
    const long pipe = pipe_open_new(flags);
    if (pipe < 0) fail("media output pipe");
    const ProcessStdioConfig stdio{kInvalidDescriptor, static_cast<uint32_t>(pipe), static_cast<uint32_t>(pipe), 0};
    const long pid = child_with_stdio(path, arguments, 0, "@sys", &stdio);
    if (pid < 0) fail("media child spawn");
    long status = -NEUTRINO_EAGAIN;
    for (size_t attempt = 0; attempt < 3000; ++attempt) {
        char output[512];
        long length;
        while ((length = descriptor_read(static_cast<uint32_t>(pipe), output, sizeof(output))) > 0) {
            descriptor_write(serial_handle, output, static_cast<size_t>(length));
            if (capture != nullptr) {
                for (long i = 0; i < length; ++i) {
                    if (captured + 1 >= capacity) fail("media output capture overflow");
                    capture[captured++] = output[i];
                }
                capture[captured] = '\0';
            }
        }
        if (status != -NEUTRINO_EAGAIN) {
            descriptor_close(static_cast<uint32_t>(pipe));
            return status < 0 ? -1 : status & 0xffff;
        }
        status = process_wait_child(static_cast<uint32_t>(pid), true);
        if (status == -NEUTRINO_EAGAIN) sleep_ms(10);
    }
    fail("media child timeout");
}

void worker(void*) {
    if (thread_get_tls() != &tls_cookie) fail("thread TLS");
    asm volatile("movi v31.16b, #0xa5" ::: "v31");
    while (!__atomic_load_n(&stop_worker, __ATOMIC_ACQUIRE)) {
        __atomic_fetch_add(&progress, uint64_t{1}, __ATOMIC_RELAXED);
    }
    uint64_t simd = 0;
    asm volatile("umov %0, v31.d[0]" : "=r"(simd));
    if (simd != 0xa5a5a5a5a5a5a5a5ull) fail("worker SIMD context");
    thread_exit(7);
}

int check_smp() {
    const long stats = descriptor_open(static_cast<uint32_t>(descriptor_defs::Type::CpuStats), 0);
    descriptor_defs::CpuUsage before[16]{}, after[16]{};
    const long bytes = stats < 0 ? -1 : descriptor_read(static_cast<uint32_t>(stats), before, sizeof(before));
    if (bytes <= 0 || bytes % sizeof(before[0]) != 0) fail("SMP CPU statistics");
    const size_t count = static_cast<size_t>(bytes) / sizeof(before[0]);
    long tids[32]{};
    // PID 1's threads are deliberately pinned by the shared scheduler. Run
    // this probe in a child so it exercises application threads on every CPU.
    for (auto& tid : tids) {
        tid = thread_create_tls(worker, nullptr, &tls_cookie);
        if (tid < 0) fail("SMP thread create");
    }
    if (sleep_ms(250) < 0) fail("SMP sleep");
    __atomic_store_n(&stop_worker, 1u, __ATOMIC_RELEASE);
    for (long tid : tids) {
        const long result = thread_join(static_cast<uint32_t>(tid));
        if (result != 7) {
            char diagnostic[] = "join tid=00000000 result=0000000000000000\n";
            const char digits[] = "0123456789abcdef";
            for (size_t i = 0; i < 8; ++i) diagnostic[9 + i] = digits[(static_cast<uint64_t>(tid) >> ((7 - i) * 4)) & 15];
            for (size_t i = 0; i < 16; ++i) diagnostic[25 + i] = digits[(static_cast<uint64_t>(result) >> ((15 - i) * 4)) & 15];
            message(diagnostic);
            fail("SMP thread join");
        }
    }
    if (descriptor_read(static_cast<uint32_t>(stats), after, sizeof(after)) != bytes) fail("SMP CPU count changed");
    for (size_t i = 0; i < count; ++i) {
        if (after[i].user_ticks <= before[i].user_ticks) fail("CPU did not execute EL0 work");
    }
    descriptor_close(static_cast<uint32_t>(stats));
    message("ARM64 userspace: all CPUs executed threaded EL0 work\n");
    return 0;
}

}

int main(uint64_t, uint64_t) {
    const long handle = descriptor_open(static_cast<uint32_t>(descriptor_defs::Type::Serial), 0);
    if (handle < 0) return 1;
    serial_handle = static_cast<uint32_t>(handle);
    if (process_id() != 1) return check_smp();
    message("ARM64 userspace: entered EL0\n");
    if (const char* error = check_syscall_errors()) fail(error);
    message("ARM64 userspace: syscall error contract ok\n");
    // This image needs secure randomness for credential generation and TLS.
    // Test the userspace syscall, including partial words and kernel chunks.
    uint8_t random_first[513]{}, random_second[513]{};
    if (random_get(random_first, sizeof(random_first)) != sizeof(random_first) ||
        random_get(random_second, sizeof(random_second)) != sizeof(random_second)) {
        fail("secure random source unavailable");
    }
    bool random_nonzero = false, random_different = false;
    for (size_t i = 0; i < sizeof(random_first); ++i) {
        random_nonzero |= random_first[i] != 0;
        random_different |= random_first[i] != random_second[i];
    }
    if (!random_nonzero || !random_different) fail("secure random output");
    message("ARM64 userspace: secure random syscall ok\n");

    NeutrinoWallTime first_time{};
    if (time_get(&first_time) != 0 || first_time.year < 1970 ||
        first_time.month == 0 || first_time.month > 12 || first_time.nanoseconds >= 1000000000u) {
        fail("wall clock initialization");
    }
    for (size_t i = 0; i < 2048; ++i) {
        NeutrinoWallTime current{};
        if (time_get(&current) != 0 || current.unix_seconds < first_time.unix_seconds ||
            current.nanoseconds >= 1000000000u) fail("repeated wall clock reads");
    }
    if (sleep_ms(20) < 0) fail("wall clock sleep");
    NeutrinoWallTime later_time{};
    if (time_get(&later_time) != 0 ||
        later_time.unix_seconds * 1000000000ull + later_time.nanoseconds <=
            first_time.unix_seconds * 1000000000ull + first_time.nanoseconds) {
        fail("wall clock advancement");
    }
    const long realtime = raw_syscall1(SystemCall::ClockGet, 1);
    if (realtime < 0 || static_cast<uint64_t>(realtime) < later_time.unix_seconds * 1000000000ull + later_time.nanoseconds) {
        fail("realtime clock syscall");
    }
    message("ARM64 userspace: wall clock, repeated reads and realtime syscall ok\n");


    const uint64_t net_flags = static_cast<uint64_t>(descriptor_defs::Flag::Readable) |
                               static_cast<uint64_t>(descriptor_defs::Flag::Writable) |
                               static_cast<uint64_t>(descriptor_defs::Flag::Async);
    const long network = net_device_open(0, net_flags);
    descriptor_defs::NetDeviceInfo info{};
    if (network < 0 || net_device_get_info(static_cast<uint32_t>(network), &info) < 0 ||
        (info.flags & descriptor_defs::kNetDeviceFlagUp) == 0) fail("network link");
    // Raw ARP to QEMU's user-network gateway verifies both device DMA paths;
    // successful PCI enumeration or driver initialization alone is insufficient.
    uint8_t request[42]{};
    for (size_t i = 0; i < 6; ++i) {
        request[i] = 0xff;
        request[6 + i] = info.mac[i];
        request[22 + i] = info.mac[i];
    }
    request[12] = 8; request[13] = 6;
    request[15] = 1; request[16] = 8; request[18] = 6; request[19] = 4; request[21] = 1;
    request[28] = 10; request[30] = 2; request[31] = 15;
    request[38] = 10; request[40] = 2; request[41] = 2;
    if (descriptor_write(static_cast<uint32_t>(network), request, sizeof(request)) != sizeof(request)) {
        fail("network transmit");
    }
    bool replied = false;
    for (size_t attempt = 0; attempt < 500 && !replied; ++attempt) {
        uint8_t response[1600]{};
        const long length = descriptor_read(static_cast<uint32_t>(network), response, sizeof(response));
        if (length >= 42 && response[12] == 8 && response[13] == 6 &&
            response[20] == 0 && response[21] == 2 && response[28] == 10 &&
            response[29] == 0 && response[30] == 2 && response[31] == 2) {
            replied = true;
            for (size_t i = 0; i < 6; ++i) if (response[32 + i] != info.mac[i]) replied = false;
        }
        if (!replied) sleep_ms(10);
    }
    descriptor_close(static_cast<uint32_t>(network));
    if (!replied) fail("network receive/ARP reply");
    message("ARM64 userspace: e1000e DMA transmit/receive ARP round trip ok\n");

    // Anonymous memory is demand-paged; touch each page directly from EL0.
    auto* memory = static_cast<volatile uint8_t*>(map_anonymous(3 * 4096, 1));
    if (!memory) fail("anonymous map");
    for (size_t i = 0; i < 3; ++i) memory[i * 4096] = static_cast<uint8_t>(i + 41);
    for (size_t i = 0; i < 3; ++i) {
        if (memory[i * 4096] != i + 41) fail("demand paging");
    }
    if (unmap(const_cast<uint8_t*>(memory), 3 * 4096) < 0) fail("unmap");
    message("ARM64 userspace: demand paging ok\n");

    asm volatile("movi v31.16b, #0x5a" ::: "v31");
    const long tid = thread_create_tls(worker, nullptr, &tls_cookie);
    if (tid < 0) fail("thread create");
    // A worker with no syscalls must be preempted before this sleep can end.
    if (sleep_ms(30) < 0) fail("sleep");
    if (__atomic_load_n(&progress, __ATOMIC_RELAXED) == 0) fail("worker not scheduled");
    uint64_t simd = 0;
    asm volatile("umov %0, v31.d[0]" : "=r"(simd));
    if (simd != 0x5a5a5a5a5a5a5a5aull) fail("SIMD context");
    __atomic_store_n(&stop_worker, 1u, __ATOMIC_RELEASE);
    if (thread_join(static_cast<uint32_t>(tid)) != 7) fail("thread join");
    message("ARM64 userspace: preemption, sleep, TLS and SIMD ok\n");

    const char path[] = "@sys/arm64-test.txt";
    const char data[] = "ARM64 RAM overlay round trip";
    const long output = file_create(path);
    if (output < 0 || file_write(static_cast<uint32_t>(output), data, sizeof(data)) != sizeof(data)) {
        fail("file write");
    }
    if (file_sync(static_cast<uint32_t>(output)) < 0) fail("file sync");
    file_close(static_cast<uint32_t>(output));
    const long input = file_open(path);
    char readback[sizeof(data)]{};
    if (input < 0 || file_read(static_cast<uint32_t>(input), readback, sizeof(readback)) != sizeof(data)) {
        fail("file read");
    }
    for (size_t i = 0; i < sizeof(data); ++i) if (readback[i] != data[i]) fail("file contents");
    file_close(static_cast<uint32_t>(input));
    if (file_remove(path) < 0) fail("file remove");
    message("ARM64 userspace: filesystem write/read/remove ok\n");
    const char marker[] = "ARM64 persistent root verified";
    const long saved = file_create("@sys/arm64-persistent.txt");
    if (saved < 0 || file_write(static_cast<uint32_t>(saved), marker, sizeof(marker) - 1) != sizeof(marker) - 1 ||
        file_sync(static_cast<uint32_t>(saved)) < 0) fail("persistent marker");
    file_close(static_cast<uint32_t>(saved));
    if (run_media_tool("@sys/binary/arm64-smoke.elf", "") != 0) fail("SMP child probe");
    // Exercise the normal dynamic loader when the selected image has FFmpeg.
    const long probe = file_open("@sys/binary/ffprobe.elf");
    if (probe >= 0) {
        file_close(static_cast<uint32_t>(probe));
        if (run_media_tool("@sys/binary/ffmpeg.elf", "-version") != 0) {
            fail("FFmpeg launch/version");
        }
        const uint8_t gif[] = {0x47, 0x49, 0x46, 0x38, 0x39, 0x61, 0x01, 0x00, 0x01, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0x2c, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00, 0x02, 0x01, 0x4c, 0x00, 0x3b};
        const long fixture = file_create("@sys/arm64-probe.gif");
        if (fixture < 0 || file_write(static_cast<uint32_t>(fixture), gif, sizeof(gif)) != sizeof(gif)) {
            fail("FFprobe fixture");
        }
        file_close(static_cast<uint32_t>(fixture));
        // Probe to stdout: the SDK currently rejects O_TRUNC file opens.
        char dimensions[8]{};
        if (run_media_tool("@sys/binary/ffprobe.elf", "-v error -show_entries frame=width,height -of csv=p=0 @sys/arm64-probe.gif", dimensions, sizeof(dimensions)) != 0) {
            fail("FFprobe GIF decoding");
        }
        if (dimensions[0] != '1' || dimensions[1] != ',' || dimensions[2] != '1' ||
            dimensions[3] != '\n' || dimensions[4] != '\0') {
            fail("FFprobe decoded dimensions");
        }
        message("ARM64 userspace: FFmpeg launch and FFprobe GIF decoding ok\n");
    }
    message("ARM64 userspace: all checks passed\n");
    for (;;) sleep_ms(1000);
}
