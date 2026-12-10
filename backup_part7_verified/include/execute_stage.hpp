
#pragma once

#include "hart.hpp"
class FetchStage;

// Result of executing an instruction.
enum class ExecuteResult {
    Success,
    IllegalOperation
};

// Execute stage of the RISC-V pipeline.
// Performs ALU operations and updates NZCV flags.
class ExecuteStage {
    public:
    ExecuteResult execute(Hart& hart, FetchStage* fetch_stage = nullptr);

    // Evaluate a branch using the NZCV flags
    // funct3 identifies the branch condition.
    static bool branch_taken(uint8_t funct3,
                         const Instruction& instruction);
};
