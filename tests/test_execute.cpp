
#include "execute_stage.hpp"
#include "decode_stage.hpp"

#include <cassert>
#include <cstdint>
#include <iostream>

void test_alu(AluOp op, uint32_t a, uint32_t b,
              uint32_t expected) {
    Hart hart{0};
    hart.decode_execute.current.valid = true;

    // Set up the instruction entering Execute.
    hart.decode_execute.current.left = a;
    hart.decode_execute.current.right = b;
    hart.decode_execute.current.aluop =
        static_cast<uint8_t>(op);

    ExecuteStage execute_stage;
    ExecuteResult status = execute_stage.execute(hart);

    assert(status == ExecuteResult::Success);
    assert(hart.execute_memory.next.result == expected);
}

int main() {
    // Test EX/MEM operand forwarding.
{
    Hart hart{0};

    // Current instruction: ADD x3, x1, x2
    Instruction& current = hart.decode_execute.current;
    current.valid = true;
    current.inst = 0x002081B3u;
    current.rs1 = 1;
    current.rs2 = 2;
    current.uses_rs1 = true;
    current.uses_rs2 = true;
    current.left = 10;
    current.right = 5;
    current.aluop = static_cast<uint8_t>(AluOp::Add);

    // Previous instruction produced x1 = 20.
    Instruction& previous = hart.execute_memory.current;
    previous.valid = true;
    previous.rd = 1;
    previous.writes_rd = true;
    previous.result = 20;

    ExecuteStage execute_stage;
    assert(execute_stage.execute(hart) == ExecuteResult::Success);

    // Forwarded x1 = 20, so 20 + 5 = 25.
    assert(hart.execute_memory.next.result == 25);

    std::cout << "EX/MEM forwarding test passed!\n";
}
    // Test MEM/WB operand forwarding.
{
    Hart hart{0};
    hart.decode_execute.current.valid = true;

    // Current instruction: ADD x3, x1, x2
    Instruction& current = hart.decode_execute.current;
    current.valid = true;
    current.inst = 0x002081B3u;
    current.rs1 = 1;
    current.rs2 = 2;
    current.uses_rs1 = true;
    current.uses_rs2 = true;
    current.left = 10;
    current.right = 5;
    current.aluop = static_cast<uint8_t>(AluOp::Add);

    // Earlier instruction produced x1 = 30.
    Instruction& previous = hart.memory_writeback.current;
    previous.valid = true;
    previous.rd = 1;
    previous.writes_rd = true;
    previous.result = 30;

    ExecuteStage execute_stage;
    assert(execute_stage.execute(hart) == ExecuteResult::Success);

    // Forwarded value: 30 + 5 = 35.
    assert(hart.execute_memory.next.result == 35);

    std::cout << "MEM/WB forwarding test passed!\n";
}
    // Test EX/MEM priority over MEM/WB.
{
    Hart hart{0};

    Instruction& current = hart.decode_execute.current;
    current.valid = true;
    current.inst = 0x002081B3u;
    current.rs1 = 1;
    current.rs2 = 2;
    current.uses_rs1 = true;
    current.uses_rs2 = true;
    current.left = 10;
    current.right = 5;
    current.aluop = static_cast<uint8_t>(AluOp::Add);

    // Newer value from EX/MEM.
    hart.execute_memory.current.valid = true; // ADD THIS
    hart.execute_memory.current.rd = 1;
    hart.execute_memory.current.writes_rd = true;
    hart.execute_memory.current.result = 20;

    // Older value from MEM/WB.
    hart.memory_writeback.current.valid = true; // ADD THIS
    hart.memory_writeback.current.rd = 1;
    hart.memory_writeback.current.writes_rd = true;
    hart.memory_writeback.current.result = 30;

    ExecuteStage execute_stage;
    assert(execute_stage.execute(hart) == ExecuteResult::Success);

    // EX/MEM wins: 20 + 5 = 25.
    assert(hart.execute_memory.next.result == 25);

    std::cout << "EX/MEM priority test passed!\n";
}
    test_alu(AluOp::Add, 10, 5, 15);
    test_alu(AluOp::Sub, 10, 5, 5);
    test_alu(AluOp::Mul, 6, 7, 42);
    // MULH: signed multiplication.
test_alu(AluOp::MulH, 6u, 7u, 0u);
test_alu(AluOp::MulH, 0xFFFFFFFFu, 2u, 0xFFFFFFFFu);
test_alu(AluOp::MulH, 0x80000000u, 2u, 0xFFFFFFFFu);
test_alu(AluOp::MulH, 0x80000000u, 0x80000000u, 0x40000000u);
test_alu(AluOp::MulH, 0xFFFFFFFFu, 0xFFFFFFFFu, 0u);
test_alu(AluOp::MulH, 0u, 0xFFFFFFFFu, 0u);

std::cout << "All 6 MULH tests passed!\n";

// MULHSU: signed by unsigned multiplication.
test_alu(AluOp::MulHSU, 6u, 7u, 0u);
test_alu(AluOp::MulHSU, 0xFFFFFFFFu, 2u, 0xFFFFFFFFu);
test_alu(AluOp::MulHSU, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu);
test_alu(AluOp::MulHSU, 0x80000000u, 0xFFFFFFFFu, 0x80000000u);
test_alu(AluOp::MulHSU, 2u, 0xFFFFFFFFu, 1u);
test_alu(AluOp::MulHSU, 0u, 0xFFFFFFFFu, 0u);

std::cout << "All 6 MULHSU tests passed!\n";

// MULHU: unsigned multiplication.
test_alu(AluOp::MulHU, 6u, 7u, 0u);
test_alu(AluOp::MulHU, 0xFFFFFFFFu, 2u, 1u);
test_alu(AluOp::MulHU, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFEu);
test_alu(AluOp::MulHU, 0x80000000u, 2u, 1u);
test_alu(AluOp::MulHU, 0x80000000u, 0x80000000u, 0x40000000u);
test_alu(AluOp::MulHU, 0u, 0xFFFFFFFFu, 0u);

std::cout << "All 6 MULHU tests passed!\n";
    test_alu(AluOp::Div, 20, 4, 5);
    test_alu(AluOp::DivU, 20, 4, 5);
    test_alu(AluOp::Rem, 20, 6, 2);
    test_alu(AluOp::RemU, 20, 6, 2);
    test_alu(AluOp::LeftShift, 1, 3, 8);
    test_alu(AluOp::RightShiftL, 16, 2, 4);
    test_alu(AluOp::RightShiftA, 16, 2, 4);
    test_alu(AluOp::And, 12, 10, 8);
    test_alu(AluOp::Or, 12, 10, 14);
    test_alu(AluOp::Xor, 12, 10, 6);
    // Signed less-than comparison tests.
test_alu(AluOp::Slt, 3, 5, 1);
test_alu(AluOp::Slt, 5, 3, 0);
test_alu(AluOp::Slt, 5, 5, 0);
test_alu(AluOp::Slt, 0xFFFFFFFFu, 1, 1);
test_alu(AluOp::Slt, 1, 0xFFFFFFFFu, 0);
test_alu(AluOp::Slt, 0x80000000u, 0x7FFFFFFFu, 1);

std::cout << "All 6 signed comparison tests passed!\n";

// Unsigned less-than comparison tests.
test_alu(AluOp::SltU, 3, 5, 1);
test_alu(AluOp::SltU, 5, 3, 0);
test_alu(AluOp::SltU, 5, 5, 0);
test_alu(AluOp::SltU, 0xFFFFFFFFu, 1, 0);
test_alu(AluOp::SltU, 1, 0xFFFFFFFFu, 1);
test_alu(AluOp::SltU, 0x80000000u, 0x7FFFFFFFu, 0);

std::cout << "All 6 unsigned comparison tests passed!\n";
    // Test NZCV flags for subtraction.
{
    Hart hart{0};
    hart.decode_execute.current.valid = true;

    hart.decode_execute.current.left = 5;
    hart.decode_execute.current.right = 5;
    hart.decode_execute.current.aluop =
        static_cast<uint8_t>(AluOp::Sub);

    ExecuteStage execute_stage;
    assert(execute_stage.execute(hart) == ExecuteResult::Success);

    const Instruction& output = hart.execute_memory.next;

    assert(output.result == 0);
    assert(output.n == false);
    assert(output.z == true);
    assert(output.c == true);   // No borrow
    assert(output.v == false);

    std::cout << "NZCV zero subtraction test passed!\n";
}

// Test unsigned subtraction with a borrow.
{
    Hart hart{0};
    hart.decode_execute.current.valid = true;

    hart.decode_execute.current.left = 0;
    hart.decode_execute.current.right = 0xFFFFFFFFu;
    hart.decode_execute.current.aluop =
        static_cast<uint8_t>(AluOp::Sub);

    ExecuteStage execute_stage;
    assert(execute_stage.execute(hart) == ExecuteResult::Success);

    const Instruction& output = hart.execute_memory.next;

    assert(output.result == 1);
    assert(output.n == false);
    assert(output.z == false);
    assert(output.c == false);  // Borrow occurred
    assert(output.v == false);

    std::cout << "NZCV unsigned borrow test passed!\n";
}

// Test signed addition overflow.
{
    Hart hart{0};
    hart.decode_execute.current.valid = true;

    hart.decode_execute.current.left = 0x7FFFFFFFu;
    hart.decode_execute.current.right = 1;
    hart.decode_execute.current.aluop =
        static_cast<uint8_t>(AluOp::Add);

    ExecuteStage execute_stage;
    assert(execute_stage.execute(hart) == ExecuteResult::Success);

    const Instruction& output = hart.execute_memory.next;

    assert(output.result == 0x80000000u);
    assert(output.n == true);
    assert(output.z == false);
    assert(output.c == false);
    assert(output.v == true);

    std::cout << "NZCV signed overflow test passed!\n";
}

    std::cout << "All 43 ALU tests passed!\n";
    // Test JAL and JALR branch prediction behavior.
{
    ExecuteStage execute_stage;

    // Test 1: JAL with correct prediction.
    {
        Hart hart{0};
        Instruction& inst = hart.decode_execute.current;

        inst.valid = true;
        inst.inst = 0x008000EFu; // JAL x1, +8
        inst.pc = 0x100;
        inst.disp = 8;
        inst.rd = 1;
        inst.writes_rd = true;
        inst.predicted_next_pc = 0x108;

        hart.regs.set_pc(0x108);

// Simulate a fetched instruction.
hart.fetch_decode.next.valid = true;

assert(execute_stage.execute(hart) == ExecuteResult::Success);

// Correct prediction should NOT flush Fetch.
assert(hart.fetch_decode.next.valid);
        assert(hart.execute_memory.next.result == 0x104);
        assert(hart.regs.pc() == 0x108);

        std::cout << "JAL correct prediction test passed!\n";
    }

    // Test 2: JAL with incorrect prediction.
    {
        Hart hart{0};
        Instruction& inst = hart.decode_execute.current;

        inst.valid = true;
        inst.inst = 0x008000EFu;
        inst.pc = 0x100;
        inst.disp = 8;
        inst.rd = 1;
        inst.writes_rd = true;
        inst.predicted_next_pc = 0x104;

        hart.regs.set_pc(0x104);

// Simulate an instruction fetched on the wrong path.
hart.fetch_decode.next.valid = true;

assert(execute_stage.execute(hart) == ExecuteResult::Success);

// Incorrect prediction should flush Fetch.
assert(!hart.fetch_decode.next.valid);
        assert(hart.execute_memory.next.result == 0x104);
        assert(hart.regs.pc() == 0x108);

        std::cout << "JAL misprediction test passed!\n";
    }

    // Test 3: JALR with correct prediction.
    {
        Hart hart{0};
        Instruction& inst = hart.decode_execute.current;

        inst.valid = true;
        inst.inst = 0x000080E7u; // JALR x1, 0(x1)
        inst.pc = 0x100;
        inst.left = 0x201;
        inst.disp = 0;
        inst.rd = 1;
        inst.writes_rd = true;
        inst.predicted_next_pc = 0x200;

        hart.regs.set_pc(0x200);

// Simulate a fetched instruction.
hart.fetch_decode.next.valid = true;

assert(execute_stage.execute(hart) == ExecuteResult::Success);

// Correct prediction should NOT flush Fetch.
assert(hart.fetch_decode.next.valid);
        assert(hart.execute_memory.next.result == 0x104);
        assert(hart.regs.pc() == 0x200);

        std::cout << "JALR correct prediction test passed!\n";
    }

    // Test 4: JALR with incorrect prediction.
{
    Hart hart{0};
    Instruction& inst = hart.decode_execute.current;

    inst.valid = true;
    inst.inst = 0x000080E7u;
    inst.pc = 0x100;
    inst.left = 0x201;
    inst.disp = 0;
    inst.rd = 1;
    inst.writes_rd = true;
    inst.predicted_next_pc = 0x104;

    hart.regs.set_pc(0x104);

    // Simulate an instruction already fetched on the wrong path.
    hart.fetch_decode.next.valid = true;

    assert(execute_stage.execute(hart) == ExecuteResult::Success);

    // Verify return address.
    assert(hart.execute_memory.next.result == 0x104);

    // Verify PC was corrected.
    assert(hart.regs.pc() == 0x200);

    // Verify wrong-path instruction was flushed.
    assert(!hart.fetch_decode.next.valid);

    std::cout << "JALR misprediction and flush test passed!\n";
}
}
    return 0;
}
