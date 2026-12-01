#pragma once

namespace cpu {

// Thirty-two 128-bit SIMD registers followed by FPSR and FPCR. Keep the
// object a multiple of its required alignment so it can be embedded in task
// structures and arrays without weakening the alignment of later elements.
constexpr unsigned int kFpuStateSize = 528;
constexpr unsigned int kFpuStateAlign = 16;
constexpr unsigned int kCpuFeatureWordCount = 4;

struct FeatureState {
    bool fp_simd;
    bool aes;
    bool rng;
};

}  // namespace cpu
