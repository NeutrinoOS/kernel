#pragma once

#include <stdint.h>

namespace platform::elf {

inline constexpr bool relocatable_modules_supported = false;

inline constexpr uint16_t machine = 183;
inline constexpr uint32_t absolute64 = 257;
inline constexpr uint32_t global_data = 1025;
inline constexpr uint32_t jump_slot = 1026;
inline constexpr uint32_t relative = 1027;

}  // namespace platform::elf
