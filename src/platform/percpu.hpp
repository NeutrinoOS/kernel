#pragma once

// Selected architectures provide per-CPU storage and accessors through this
// contract header. The core must not depend on where that storage is anchored.
#include <arch_contract/percpu.hpp>
