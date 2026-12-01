#pragma once

#include <stddef.h>
#include <stdint.h>

struct InterruptDiagnostic {
    uint64_t general[31];
    size_t general_count;
    uint64_t vector;
    uint64_t error;
    uint64_t instruction_pointer;
    uint64_t stack_pointer;
    uint64_t state;
};

// Selected architectures provide the interrupt-frame representation and
// interrupt-table installation entry points through this contract header.
#include <arch_contract/interrupts.hpp>
