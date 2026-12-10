// registers.hpp
//
// The integer register file for a single HART: 32 general-purpose
// registers (x0-x31) plus that HART's program counter (PC).
//
// Rubric mapping: "Registers" section of the spec (Integer Registers,
// Register File, Read/Write API, Zero Register, Program Counter, Stack
// Pointer).
//
// Initialization policy — per course TA clarification (Daniel Joy,
// Discord, 9/11/26, in response to a direct question about this exact
// ambiguity in the write-up):
//
//   "make sure you initialize x0, satp, mhartid and do NOT initialize
//   stack pointer x2 (the library will do this for you). I don't think
//   the writeup says anything about what to do for the rest, so yes
//   initializing them all to 0 sounds good"
//
// So: x0 = 0 (hardwired, enforced below regardless of what's under it),
// x2 (SP) = left genuinely uninitialized (indeterminate), and every
// other register (x1, x3-x31) = explicitly zero-initialized. This
// supersedes an earlier draft of this file that left ALL non-x0
// registers uninitialized — that was based on a literal reading of the
// original write-up alone, before this clarification existed.
//
// Threading note: this class is intentionally NOT thread-safe on its own.
// Per the "Clocking on Register File" section of the spec, mutual
// exclusion for the register file comes from phase separation (decode
// reads on the rising edge, writeback writes on the falling edge), not
// from locks. The pipeline barrier is what guarantees those two phases
// never overlap in time. See BUILD.md.

#pragma once

#include <array>
#include <cstdint>
#include <cstddef>

class RegisterFile {
public:
    static constexpr int kNumRegisters = 32;
    static constexpr int kStackPointerIndex = 2;

    RegisterFile() {
        // regs_ starts default-initialized (indeterminate values). Zero
        // every register except x2 (SP), which must stay uninitialized
        // per the TA clarification above. x0 gets zeroed here too for
        // cleanliness, though read()/write() already hardwire it to 0
        // regardless.
        for (int i = 0; i < kNumRegisters; ++i) {
            if (i != kStackPointerIndex) {
                regs_[static_cast<size_t>(i)] = 0;
            }
        }
    }

    // Reads register at `index` (0-31). x0 always reads as 0, regardless
    // of whatever value sits underneath it.
    uint32_t read(int index) const {
        return (index == 0) ? 0u : regs_[static_cast<size_t>(index)];
    }

    // Writes `value` into register at `index` (0-31). Writes to x0 are
    // silently discarded, per spec.
    void write(int index, uint32_t value) {
        if (index != 0) {
            regs_[static_cast<size_t>(index)] = value;
        }
    }

    // Program counter accessors. The PC is per-HART, separate from the
    // x0-x31 register array. Per spec, the PC advances by 4 after each
    // non-branch/non-jump instruction (each instruction is exactly 4
    // bytes), and is otherwise set directly by branch/jump resolution.
    uint32_t pc() const { return pc_; }
    void set_pc(uint32_t value) { pc_ = value; }
    void advance_pc() { pc_ += 4; }

private:
    // x2 (SP) is deliberately left with whatever indeterminate value the
    // array starts with; every other index is zeroed in the constructor
    // above.
    std::array<uint32_t, kNumRegisters> regs_;
    uint32_t pc_ = 0; // Initialized later from the ELF entry point (e_entry).
};
