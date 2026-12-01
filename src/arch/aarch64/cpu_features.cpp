#include "platform/features.hpp"

#include <stddef.h>
#include <stdint.h>

#include "lib/mem.hpp"

namespace {

extern "C" void aarch64_fpu_zero();
extern "C" void aarch64_fpu_save(void* state);
extern "C" void aarch64_fpu_restore(const void* state);

cpu::FeatureState g_features{};
descriptor_defs::CpuInfo g_info{};
uint64_t g_cpu_features[cpu::kCpuFeatureWordCount]{};
alignas(cpu::kFpuStateAlign) uint8_t g_initial_fpu_state[cpu::kFpuStateSize]{};
bool g_initial_fpu_state_ready = false;

constexpr uint64_t kCpacrFpEnable = 3ull << 20;

bool is_aligned(const void* ptr, size_t alignment) {
    return (reinterpret_cast<uintptr_t>(ptr) & (alignment - 1)) == 0;
}

void copy_string(char* destination, size_t capacity, const char* source) {
    if (capacity == 0) {
        return;
    }
    size_t i = 0;
    while (i + 1 < capacity && source[i] != '\0') {
        destination[i] = source[i];
        ++i;
    }
    destination[i] = '\0';
}

void set_feature(bool present, descriptor_defs::CpuFeature feature) {
    const uint32_t number = static_cast<uint32_t>(feature);
    if (present && number / 64 < cpu::kCpuFeatureWordCount) {
        g_cpu_features[number / 64] |= 1ull << (number % 64);
    }
}

const char* implementer_name(uint8_t implementer) {
    switch (implementer) {
        case 0x41: return "ARM";
        case 0x42: return "Broadcom";
        case 0x43: return "Cavium";
        case 0x46: return "Fujitsu";
        case 0x4e: return "NVIDIA";
        case 0x50: return "APM";
        case 0x51: return "Qualcomm";
        case 0x61: return "Apple";
        default: return "unknown";
    }
}

cpu::FeatureState detect_features() {
    uint64_t pfr0 = 0;
    uint64_t isar0 = 0;
    asm volatile("mrs %0, id_aa64pfr0_el1" : "=r"(pfr0));
    asm volatile("mrs %0, id_aa64isar0_el1" : "=r"(isar0));

    cpu::FeatureState state{};
    const uint64_t fp = (pfr0 >> 16) & 0xf;
    const uint64_t simd = (pfr0 >> 20) & 0xf;
    state.fp_simd = fp != 0xf && simd != 0xf;
    const uint64_t aes = (isar0 >> 4) & 0xf;
    state.aes = aes != 0 && aes != 0xf;
    state.rng = ((isar0 >> 60) & 0xf) == 1;
    return state;
}

void detect_cpu_info() {
    memset(&g_info, 0, sizeof(g_info));
    memset(g_cpu_features, 0, sizeof(g_cpu_features));
    copy_string(g_info.architecture, sizeof(g_info.architecture), "aarch64");
    copy_string(g_info.model_name, sizeof(g_info.model_name),
                "AArch64 processor");
    g_info.feature_count = descriptor_defs::kCpuFeatureCount;

    uint64_t midr = 0;
    asm volatile("mrs %0, midr_el1" : "=r"(midr));
    copy_string(g_info.vendor_id, sizeof(g_info.vendor_id),
                implementer_name(static_cast<uint8_t>(midr >> 24)));
    g_info.family = static_cast<uint32_t>((midr >> 16) & 0xf);
    g_info.model = static_cast<uint32_t>((midr >> 4) & 0xfff);
    g_info.stepping = static_cast<uint32_t>(midr & 0xf);

    set_feature(g_features.fp_simd, descriptor_defs::kCpuFeatureFpu);
    set_feature(g_features.aes, descriptor_defs::kCpuFeatureAes);
    set_feature(true, descriptor_defs::kCpuFeatureNx);
    set_feature(true, descriptor_defs::kCpuFeatureSyscall);
}

bool enable_fp_simd() {
    const cpu::FeatureState local = detect_features();
    if (!local.fp_simd) {
        return false;
    }
    uint64_t cpacr = 0;
    asm volatile("mrs %0, cpacr_el1" : "=r"(cpacr));
    cpacr |= kCpacrFpEnable;
    asm volatile("msr cpacr_el1, %0\nisb" : : "r"(cpacr) : "memory");
    return true;
}

}  // namespace

namespace cpu {

const FeatureState& feature_state() {
    return g_features;
}

const descriptor_defs::CpuInfo& info() {
    return g_info;
}

bool has_feature(descriptor_defs::CpuFeature feature) {
    const uint32_t number = static_cast<uint32_t>(feature);
    return number / 64 < kCpuFeatureWordCount &&
           (g_cpu_features[number / 64] & (1ull << (number % 64))) != 0;
}

bool init_boot_features() {
    g_features = detect_features();
    detect_cpu_info();
    if (!enable_fp_simd()) {
        return false;
    }
    aarch64_fpu_zero();
    aarch64_fpu_save(g_initial_fpu_state);
    g_initial_fpu_state_ready = true;
    return true;
}

void init_current_cpu_features() {
    (void)enable_fp_simd();
}

void init_fpu_state(void* state) {
    if (state == nullptr || !is_aligned(state, kFpuStateAlign)) {
        return;
    }
    if (g_initial_fpu_state_ready) {
        memcpy(state, g_initial_fpu_state, kFpuStateSize);
    } else {
        memset(state, 0, kFpuStateSize);
    }
}

void save_fpu_state(void* state) {
    if (state != nullptr && is_aligned(state, kFpuStateAlign)) {
        aarch64_fpu_save(state);
    }
}

void restore_fpu_state(const void* state) {
    if (state != nullptr && is_aligned(state, kFpuStateAlign)) {
        aarch64_fpu_restore(state);
    }
}

bool kernel_fpu_begin() {
    // Kernel objects are built with -mgeneral-regs-only, and the AArch64
    // memory backend currently uses its scalar implementation. Do not expose
    // an FP-enabled kernel section until the scheduler has an architecture-
    // neutral way to identify and preserve the active task state.
    return false;
}

void kernel_fpu_end() {}

}  // namespace cpu
