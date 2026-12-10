#include <cassert>
#include <cstdint>
#include <iostream>

#include "decode_stage.hpp"

int main() {
    Config config;
    Hart hart(0);
    DecodeStage decoder(config);

    // ADDI x5, x0, 10
    // Expected: left = 0, right = 10, rd = 5.
    hart.fetch_decode.current.inst = 0x00A00293u;
    hart.fetch_decode.current.valid = true;
    hart.fetch_decode.current.pc = 0x100u;

    DecodeResult status = decoder.decode(hart);

    assert(status == DecodeResult::Success);
    assert(hart.decode_execute.next.left == 0u);
    assert(hart.decode_execute.next.right == 10u);
    assert(hart.decode_execute.next.rd == 5u);
    assert(hart.decode_execute.next.aluop ==
           static_cast<uint8_t>(AluOp::Add));

    std::cout << "ADDI decode test passed!\n";
    // Test R-type ADD: ADD x5, x1, x2
hart.regs.write(1, 20);
hart.regs.write(2, 10);

hart.fetch_decode.current.inst = 0x002082B3u;

status = decoder.decode(hart);

assert(status == DecodeResult::Success);
assert(hart.decode_execute.next.left == 20u);
assert(hart.decode_execute.next.right == 10u);
assert(hart.decode_execute.next.rd == 5u);
assert(hart.decode_execute.next.aluop ==
       static_cast<uint8_t>(AluOp::Add));

std::cout << "R-type ADD test passed!\n";

// Test R-type SUB: SUB x5, x1, x2
hart.fetch_decode.current.inst = 0x402082B3u;

status = decoder.decode(hart);

assert(status == DecodeResult::Success);
assert(hart.decode_execute.next.left == 20u);
assert(hart.decode_execute.next.right == 10u);
assert(hart.decode_execute.next.rd == 5u);
assert(hart.decode_execute.next.aluop ==
       static_cast<uint8_t>(AluOp::Sub));

std::cout << "R-type SUB test passed!\n";
// Test S-type: SW x2, 8(x1)
// Memory address = x1 + 8
// Value to store = x2

hart.regs.write(1, 100);
hart.regs.write(2, 55);

hart.fetch_decode.current.inst = 0x0020A423u;

status = decoder.decode(hart);

assert(status == DecodeResult::Success);

// Base address comes from rs1.
assert(hart.decode_execute.next.left == 100u);

// Offset comes from the S-type immediate.
assert(hart.decode_execute.next.right == 8u);

// Store value comes from rs2.
assert(hart.decode_execute.next.strval == 55u);

// STORE instructions do not write a destination register.
assert(hart.decode_execute.next.rd == 0u);

// Address calculation uses ADD.
assert(hart.decode_execute.next.aluop ==
       static_cast<uint8_t>(AluOp::Add));

std::cout << "S-type STORE test passed!\n";
// Test B-type: BEQ x1, x2, 8
// The branch compares x1 and x2.
// The branch offset should be 8.

hart.regs.write(1, 25);
hart.regs.write(2, 25);

hart.fetch_decode.current.inst = 0x00208463u;
hart.fetch_decode.current.pc = 0x100u;

status = decoder.decode(hart);

assert(status == DecodeResult::Success);

// Both operands come from the register file.
assert(hart.decode_execute.next.left == 25u);
assert(hart.decode_execute.next.right == 25u);

// Branch offset is reconstructed from the instruction.
assert(hart.decode_execute.next.disp == 8u);

// Branch instructions do not write rd.
assert(hart.decode_execute.next.rd == 0u);

// Branch comparisons use subtraction.
assert(hart.decode_execute.next.aluop ==
       static_cast<uint8_t>(AluOp::Sub));

std::cout << "B-type BRANCH test passed!\n";
// Test U-type LUI: LUI x5, 0x12345
hart.fetch_decode.current.inst = 0x123452B7u;
hart.fetch_decode.current.pc = 0x100u;

status = decoder.decode(hart);

assert(status == DecodeResult::Success);
assert(hart.decode_execute.next.left == 0u);
assert(hart.decode_execute.next.right == 0x12345000u);
assert(hart.decode_execute.next.rd == 5u);
assert(hart.decode_execute.next.aluop ==
       static_cast<uint8_t>(AluOp::Add));

std::cout << "U-type LUI test passed!\n";

// Test U-type AUIPC: AUIPC x5, 0x12345
hart.fetch_decode.current.inst = 0x12345297u;
hart.fetch_decode.current.pc = 0x100u;

status = decoder.decode(hart);

assert(status == DecodeResult::Success);

// AUIPC must use the original instruction PC.
assert(hart.decode_execute.next.left == 0x100u);
assert(hart.decode_execute.next.right == 0x12345000u);
assert(hart.decode_execute.next.rd == 5u);
assert(hart.decode_execute.next.aluop ==
       static_cast<uint8_t>(AluOp::Add));

std::cout << "U-type AUIPC test passed!\n";
// Test J-type: JAL x5, 8
// JAL uses a PC-relative jump offset.
hart.fetch_decode.current.inst = 0x008002EFu;
hart.fetch_decode.current.pc = 0x100u;

status = decoder.decode(hart);

assert(status == DecodeResult::Success);
assert(hart.decode_execute.next.rd == 5u);
assert(hart.decode_execute.next.disp == 8u);

std::cout << "J-type JAL test passed!\n";

// Test I-type: JALR x5, 12(x1)
// JALR uses rs1 + immediate, not PC + immediate.
hart.regs.write(1, 200u);

hart.fetch_decode.current.inst = 0x00C082E7u;
hart.fetch_decode.current.pc = 0x100u;

status = decoder.decode(hart);

assert(status == DecodeResult::Success);
assert(hart.decode_execute.next.left == 200u);
assert(hart.decode_execute.next.right == 12u);
assert(hart.decode_execute.next.rd == 5u);

std::cout << "I-type JALR test passed!\n";
// Test negative I-type immediate: ADDI x5, x1, -1
hart.regs.write(1, 100u);

hart.fetch_decode.current.inst = 0xFFF08293u;

status = decoder.decode(hart);

assert(status == DecodeResult::Success);
assert(hart.decode_execute.next.left == 100u);
assert(hart.decode_execute.next.right == 0xFFFFFFFFu);
assert(hart.decode_execute.next.rd == 5u);

std::cout << "Negative immediate test passed!\n";
// Test an illegal instruction (unsupported opcode).
hart.fetch_decode.current.inst = 0xFFFFFFFFu;

status = decoder.decode(hart);

// The decoder must reject the instruction.
assert(status == DecodeResult::IllegalInstruction);

// The HART must be parked with the correct reason.
assert(hart.parked);
assert(hart.park_reason == Hart::ParkReason::IllegalInstruction);

std::cout << "Illegal instruction test passed!\n";
// Test RV32M: MUL x5, x1, x2
// RV32M is enabled in this separate test configuration.
Config m_config;
m_config.rv32m = OnOff::On;

Hart m_hart(1);
DecodeStage m_decoder(m_config);

m_hart.regs.write(1, 6u);
m_hart.regs.write(2, 7u);
m_hart.fetch_decode.current.inst = 0x022082B3u;
m_hart.fetch_decode.current.valid = true;

DecodeResult m_status = m_decoder.decode(m_hart);

assert(m_status == DecodeResult::Success);
assert(m_hart.decode_execute.next.left == 6u);
assert(m_hart.decode_execute.next.right == 7u);
assert(m_hart.decode_execute.next.aluop ==
       static_cast<uint8_t>(AluOp::Mul));

std::cout << "RV32M MUL enabled test passed!\n";

// Now verify that MUL is rejected when RV32M is disabled.
Config no_m_config;
no_m_config.rv32m = OnOff::Off;

Hart no_m_hart(2);
DecodeStage no_m_decoder(no_m_config);

no_m_hart.fetch_decode.current.inst = 0x022082B3u;
no_m_hart.fetch_decode.current.valid = true;

DecodeResult no_m_status = no_m_decoder.decode(no_m_hart);

assert(no_m_status == DecodeResult::IllegalInstruction);
assert(no_m_hart.parked);
assert(no_m_hart.park_reason ==
       Hart::ParkReason::IllegalInstruction);

std::cout << "RV32M MUL disabled test passed!\n";
// Test SLLI x5, x1, 3
hart.unpark();
hart.regs.write(1, 64u);

hart.fetch_decode.current.inst = 0x00309293u;

status = decoder.decode(hart);

assert(status == DecodeResult::Success);
assert(hart.decode_execute.next.left == 64u);
assert(hart.decode_execute.next.right == 3u);
assert(hart.decode_execute.next.aluop ==
       static_cast<uint8_t>(AluOp::LeftShift));

std::cout << "SLLI test passed!\n";

// Test SRLI x5, x1, 3
hart.fetch_decode.current.inst = 0x0030D293u;

status = decoder.decode(hart);

assert(status == DecodeResult::Success);
assert(hart.decode_execute.next.right == 3u);
assert(hart.decode_execute.next.aluop ==
       static_cast<uint8_t>(AluOp::RightShiftL));

std::cout << "SRLI test passed!\n";

// Test SRAI x5, x1, 3
hart.fetch_decode.current.inst = 0x4030D293u;

status = decoder.decode(hart);

assert(status == DecodeResult::Success);
assert(hart.decode_execute.next.right == 3u);
assert(hart.decode_execute.next.aluop ==
       static_cast<uint8_t>(AluOp::RightShiftA));

std::cout << "SRAI test passed!\n";
// Test B-type: BEQ x1, x2, -4
// The branch offset must be sign-extended correctly.
hart.fetch_decode.current.inst = 0xFE208EE3u;
hart.fetch_decode.current.pc = 0x100u;

status = decoder.decode(hart);

assert(status == DecodeResult::Success);
assert(hart.decode_execute.next.disp == 0xFFFFFFFCu);

std::cout << "Negative B-type offset test passed!\n";

// Test J-type: JAL x5, -4
// The jump offset must be sign-extended correctly.
hart.fetch_decode.current.inst = 0xFFDFF2EFu;
hart.fetch_decode.current.pc = 0x100u;

status = decoder.decode(hart);

assert(status == DecodeResult::Success);
assert(hart.decode_execute.next.disp == 0xFFFFFFFCu);
assert(hart.decode_execute.next.rd == 5u);

std::cout << "Negative J-type offset test passed!\n";
// Test load-use hazard detection.
// Test load-use hazard detection.
{
    Hart test_hart(1);
    DecodeStage test_decoder(config);

    // Instruction in Execute: LW x5, 0(x1)
    Instruction& load = test_hart.decode_execute.current;
    load.inst = 0x0000A283u;
    load.valid = true;  // Mark load instruction as valid.
    load.rd = 5;
    load.writes_rd = true;

    // Instruction in Decode: ADD x6, x5, x2
    test_hart.fetch_decode.current.inst = 0x00228333u;
    test_hart.fetch_decode.current.valid = true;  // Mark ADD as valid.

    DecodeResult result = test_decoder.decode(test_hart);

    assert(result == DecodeResult::Success);

    // A dependency on x5 should trigger a stall.
    assert(test_hart.load_use_stall == true);

    // Decode should insert a NOP bubble.
    assert(test_hart.decode_execute.next.inst == 0x00000013u);
    assert(test_hart.decode_execute.next.valid == false);

    // The dependent ADD instruction must remain available.
    assert(test_hart.fetch_decode.current.inst == 0x00228333u);

    std::cout << "Load-use hazard detection test passed!\n";
}
// Test that Fetch/Decode is frozen during a stall.
{
    Hart test_hart(2);

    // Instruction currently waiting in Fetch/Decode.
    test_hart.fetch_decode.current.inst = 0x00228333u;

    // A different instruction is waiting in next.
    test_hart.fetch_decode.next.inst = 0x00500093u;

    // Insert a bubble into Decode/Execute.
    test_hart.decode_execute.insert_bubble();

    // Simulate an active load-use stall.
    test_hart.load_use_stall = true;

    // Advance the pipeline registers.
    test_hart.commit_pipeline();

    // Fetch/Decode must preserve the dependent instruction.
    assert(test_hart.fetch_decode.current.inst == 0x00228333u);

    // Decode/Execute must contain a bubble.
    assert(test_hart.decode_execute.current.inst == 0x00000013u);

    std::cout << "Pipeline stall commit test passed!\n";
}
// Test that the PC stays unchanged during a stall.
{
    Hart test_hart(3);

    test_hart.regs.set_pc(0x1000u);
    test_hart.load_use_stall = true;

    const uint32_t old_pc = test_hart.regs.pc();

    test_hart.commit_pipeline();

    assert(test_hart.regs.pc() == old_pc);

    std::cout << "PC stall test passed!\n";
}
    return 0;
}
