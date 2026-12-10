#pragma once

#include <cstdint>
#include "memory_seam.hpp"

// Calculate the new value for an RV32A atomic operation.
inline uint32_t calculate_atomic_value(
    AtomicOp operation,
    uint32_t old_value,
    uint32_t operand) {

    switch (operation) {
        case AtomicOp::Swap:
            return operand;

        case AtomicOp::Add:
            return old_value + operand;

        case AtomicOp::Xor:
            return old_value ^ operand;

        case AtomicOp::And:
            return old_value & operand;

        case AtomicOp::Or:
            return old_value | operand;

        case AtomicOp::Min:
            return static_cast<int32_t>(old_value) <
                   static_cast<int32_t>(operand)
                   ? old_value : operand;

        case AtomicOp::Max:
            return static_cast<int32_t>(old_value) >
                   static_cast<int32_t>(operand)
                   ? old_value : operand;

        case AtomicOp::MinU:
            return old_value < operand
                   ? old_value : operand;

        case AtomicOp::MaxU:
            return old_value > operand
                   ? old_value : operand;
    }

    return old_value;
}