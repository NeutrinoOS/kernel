#pragma once

#include <stddef.h>

namespace smp {

void init();
void release_aps();
size_t cpu_count();
size_t online_cpus();

}  // namespace smp
