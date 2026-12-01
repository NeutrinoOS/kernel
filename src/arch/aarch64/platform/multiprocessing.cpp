#include "platform/multiprocessing.hpp"

namespace smp {

// The first production AArch64 boot remains intentionally single-core. PSCI
// CPU_ON and per-CPU exception-stack startup will extend this implementation.
void init() {}

void release_aps() {}

size_t cpu_count() {
    return 1;
}

size_t online_cpus() {
    return 1;
}

}  // namespace smp
