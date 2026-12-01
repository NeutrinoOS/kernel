#pragma once

#include <stdint.h>

namespace platform::entropy {

bool secure_available();
bool random32(uint32_t& value);
bool random64(uint64_t& value);

}  // namespace platform::entropy
