#pragma once

#include <stdint.h>

namespace platform::elf {

inline constexpr bool relocatable_modules_supported = true;

inline constexpr uint16_t machine = 62;
inline constexpr uint32_t absolute64 = 1;
inline constexpr uint32_t global_data = 6;
inline constexpr uint32_t jump_slot = 7;
inline constexpr uint32_t relative = 8;

}  // namespace platform::elf
