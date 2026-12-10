// bits.hpp
//
// Low-level bit manipulation helpers used throughout the machine.
//
// Rubric mapping: "Sign Extension" section of the spec.

#pragma once

#include <cstdint>

// Sign-extends `value` to a full 32 bits, treating bit index `sign_bit_index`
// as the sign bit (0 = LSB). Bits above sign_bit_index in `value` are
// assumed to already be 0 (i.e. value only occupies bits [sign_bit_index:0]).
//
// Example: sign_extend(0x800, 11) treats bit 11 as the sign bit (I-type
// immediate), so 0x800 (bit 11 set) becomes 0xFFFFF800.
//
// Example: sign_extend(0x8000, 15) treats bit 15 as the sign bit (a 16-bit
// short), so 0x8000 becomes 0xFFFF8000.
//
// Restrictions (per spec): this function must NOT contain loops or
// conditionals. It relies purely on shifting: shift the sign bit up into
// bit 31, then arithmetic-shift back down by the same amount. Arithmetic
// right shift on a signed type replicates the sign bit into every vacated
// high bit, which is exactly sign extension.
inline int32_t sign_extend(uint32_t value, uint32_t sign_bit_index) {
    uint32_t shift = 31u - sign_bit_index;
    // Shift left so the sign bit sits in bit 31, then arithmetic shift
    // right by the same amount. The intermediate value is reinterpreted
    // as signed so the right shift is arithmetic (implementation-defined
    // in the standard prior to C++20, but guaranteed arithmetic as of
    // C++20, which this project targets).
    int32_t shifted_up = static_cast<int32_t>(value << shift);
    return shifted_up >> shift;
}

// Extracts bits [hi:lo] (inclusive) from `value`, right-justified.
// Small helper used by the instruction decoder later; contains no
// sign-extension logic of its own.
inline uint32_t extract_bits(uint32_t value, uint32_t hi, uint32_t lo) {
    uint32_t width = hi - lo + 1u;
    uint32_t mask = (width == 32u) ? 0xFFFFFFFFu : ((1u << width) - 1u);
    return (value >> lo) & mask;
}
