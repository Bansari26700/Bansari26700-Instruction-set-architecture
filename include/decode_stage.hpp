#pragma once

#include <cstdint>
#include "config.hpp"
#include "hart.hpp"

// The six supported RISC-V instruction formats.
enum class InstructionType {
    R,
    I,
    S,
    B,
    U,
    J,
    Illegal
};

// ALU operations allowed by the Part IV specification.
enum class AluOp : uint8_t {
    Add,
    Sub,
    Mul,
    Div,
    DivU,
    Rem,
    RemU,
    LeftShift,
    RightShiftA,
    RightShiftL,
    Or,
    Xor,
    And,
    Slt,
    SltU,
    MulH,
    MulHSU,
    MulHU
};

// Result of decoding an instruction.
enum class DecodeResult {
    Success,
    IllegalInstruction
};

// Decode stage of the RISC-V pipeline.
class DecodeStage {
public:
    explicit DecodeStage(const Config& config)
        : config_(config) {}

    // Decode the instruction in the Fetch/Decode register.
    // Populate the next Decode/Execute register.
    DecodeResult decode(Hart& hart);

private:
    Config config_;

    // Determine instruction format from its opcode.
    InstructionType classify(uint32_t instruction) const;

    // Determine the ALU operation.
    AluOp decode_alu(uint32_t instruction) const;
};