
#include <cassert>
#include <cstdint>
#include <iostream>

#include "config.hpp"
#include "hart.hpp"
#include "fetch_stage.hpp"
#include "execute_stage.hpp"
#include "pipeline.hpp"
#include "decode_stage.hpp"


int main() {
    Config cfg;
    Hart hart(0);
    FetchStage fetch(cfg);
    ExecuteStage execute;

    // BEQ x1, x2, +8
    // Both operands are equal, so the branch is taken.
    Instruction branch{};
    branch.valid = true;
    branch.inst = 0x00208463u;
    branch.pc = 0x100u;
    branch.left = 5;
    branch.right = 5;
    branch.disp = 8;
    branch.aluop = static_cast<uint8_t>(AluOp::Sub);

    // Predict not taken: PC + 4.
    branch.predicted_next_pc = 0x104u;

    hart.decode_execute.current = branch;
    hart.fetch_decode.next.inst = 0x00100093u;

    // Execute the branch.
    assert(execute.execute(hart, &fetch) ==
           ExecuteResult::Success);

    // Actual target is PC + 8.
    assert(hart.regs.pc() == 0x108u);

    // The incorrect next instruction is replaced with a NOP.
    assert(hart.fetch_decode.next.inst == 0x00000013u);

    // The predictor records the taken branch.
    assert(fetch.predict(0x100u) == 1u);

    std::cout << "Branch misprediction recovery test passed!\n";

    return 0;
}
