#pragma once

namespace cpu {

constexpr unsigned int kFpuStateSize = 512;
constexpr unsigned int kFpuStateAlign = 16;
constexpr unsigned int kCpuFeatureWordCount = 4;

struct FeatureState {
    bool mmx;
    bool sse;
    bool sse2;
    bool pge;
    bool pcid;
};

}  // namespace cpu
