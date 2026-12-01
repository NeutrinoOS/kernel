#pragma once

// Selected architectures provide privilege-transition stack state through
// this contract header. x86_64 implements this with TSS.RSP0.
#include <arch_contract/segments.hpp>
