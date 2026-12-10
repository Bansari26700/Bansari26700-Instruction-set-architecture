
#include "execute_stage.hpp"
#include "decode_stage.hpp"

#include <cstdint>
#include "fetch_stage.hpp"



bool ExecuteStage::branch_taken(
    uint8_t funct3,
    const Instruction& instruction) {

    switch (funct3) {
        case 0x0:  // BEQ
            return instruction.z;

        case 0x1:  // BNE
            return !instruction.z;

        case 0x4:  // BLT (signed)
            return instruction.n != instruction.v;

        case 0x5:  // BGE (signed)
            return instruction.n == instruction.v;

        case 0x6:  // BLTU (unsigned)
            return !instruction.c;

        case 0x7:  // BGEU (unsigned)
            return instruction.c;

        default:
            return false;
    }
}


ExecuteResult ExecuteStage::execute(Hart& hart, FetchStage* fetch_stage) {
    // Read the decoded instruction.
    Instruction output = hart.decode_execute.current;
    if (!output.valid) {
    hart.execute_memory.insert_bubble();
    return ExecuteResult::Success;
    }
    // FENCE preserves memory ordering in the in-order pipeline.
if ((output.inst & 0x7Fu) == 0x0Fu) {
    output.result = 0;
    output.rd = 0;
    output.writes_rd = false;
    output.memop = 0;

    hart.execute_memory.next = output;
    return ExecuteResult::Success;
}
    // Detect ECALL instruction.
    if (output.inst == 0x00000073u) {
        // ECALL requests a service from the execution environment.
        // For now, allow it to continue through the pipeline.
        output.writes_rd = false;
        output.rd = 0;
        output.result = 0;

        hart.execute_memory.next = output;
        return ExecuteResult::Success;
    }
    // Pass CSR instructions through to Writeback.
// CSR operations are serialized by the pipeline scheduler.
if ((output.inst & 0x7Fu) == 0x73u) {
    hart.execute_memory.next = output;
    return ExecuteResult::Success;
}
    // Operands may be updated by forwarding.
uint32_t a = output.left;
uint32_t b = output.right;
// Refresh operands only after a multi-cycle memory stall.
if (hart.memory_operands_need_refresh) {
    if (output.uses_rs1) {
        a = hart.regs.read(output.rs1);
    }

    if (output.uses_rs2) {
        const uint32_t opcode = output.inst & 0x7Fu;

        if (opcode == 0x33u || opcode == 0x63u) {
            b = hart.regs.read(output.rs2);
        }

        if (opcode == 0x23u || opcode == 0x2Fu) {
            output.strval = hart.regs.read(output.rs2);
        }
    }
}
    // Forward results from EX/MEM when available.
const Instruction& exmem = hart.execute_memory.current;

// Loads and atomics produce their register result in Memory,
// so EX/MEM does not yet contain a forwardable value.
const uint32_t exmem_opcode = exmem.inst & 0x7Fu;

const bool exmem_result_not_ready =
    exmem_opcode == 0x03u ||
    exmem_opcode == 0x2Fu;

if (exmem.valid && exmem.writes_rd &&
    exmem.rd != 0 && !exmem_result_not_ready) {

    // Forward to first source operand.
    if (output.uses_rs1 && output.rs1 == exmem.rd) {
        a = exmem.result;
    }

    // Forward to second source operand.
    // Only R-type and branch instructions use rs2 as ALU input.
    const uint32_t opcode = output.inst & 0x7Fu;

    if (output.uses_rs2 &&
        (opcode == 0x33u || opcode == 0x63u) &&
        output.rs2 == exmem.rd) {
        b = exmem.result;
    }

    // Stores use rs2 as the value to write to memory.
    if ((opcode == 0x23u || opcode == 0x2Fu) &&
    output.uses_rs2 &&
    output.rs2 == exmem.rd) {
    output.strval = exmem.result;
    }
}
// Forward results from MEM/WB when available.
const Instruction& memwb = hart.memory_writeback.current;

if (memwb.valid && memwb.writes_rd && memwb.rd != 0) {

    // EX/MEM has priority if both stages match rs1.
    const bool exmem_matches_rs1 =
    exmem.valid &&
    exmem.writes_rd &&
    exmem.rd != 0 &&
    !exmem_result_not_ready &&
    output.uses_rs1 &&
    output.rs1 == exmem.rd;

    if (output.uses_rs1 &&
        output.rs1 == memwb.rd &&
        !exmem_matches_rs1) {
        a = memwb.result;
    }

    // EX/MEM has priority if both stages match rs2.
    const bool exmem_matches_rs2 =
    exmem.valid &&
    exmem.writes_rd &&
    exmem.rd != 0 &&
    !exmem_result_not_ready &&
    output.uses_rs2 &&
    output.rs2 == exmem.rd;

    const uint32_t opcode = output.inst & 0x7Fu;

    if (output.uses_rs2 &&
        output.rs2 == memwb.rd &&
        !exmem_matches_rs2) {

        if (opcode == 0x33u || opcode == 0x63u) {
            b = memwb.result;
        }

        if (opcode == 0x23u || opcode == 0x2Fu) {
            output.strval = memwb.result;
        }
    }
}

// Handle JAL and JALR after operand forwarding.
const uint32_t jump_opcode = output.inst & 0x7Fu;

if (jump_opcode == 0x6Fu || jump_opcode == 0x67u) {
    uint32_t target_pc = 0;

    if (jump_opcode == 0x6Fu) {
        // JAL: PC-relative target.
        target_pc = output.pc + output.disp;
    } else {
        // JALR: forwarded rs1 + immediate, clear bit 0.
        target_pc = (a + output.disp) & ~1u;
    }

    // Return address is always PC + 4.
    output.result = output.pc + 4u;

    // Redirect only if Fetch predicted incorrectly.
    output.control_mispredicted =
        (target_pc != output.predicted_next_pc);

    if (output.control_mispredicted) {
        hart.regs.set_pc(target_pc);
        hart.fetch_decode.insert_bubble();
    }

    // Forward the completed jump to Memory.
    hart.execute_memory.next = output;

    return ExecuteResult::Success;
}
// RV32A atomic instructions.
// Execute calculates the address and forwards the operand.
// The atomic memory operation is performed in Memory.
if ((output.inst & 0x7Fu) == 0x2Fu) {

    // rs1 contains the memory address.
    output.result = a;

    // rs2 contains the operand for the atomic operation.
    // LR.W does not use rs2.
    if (output.uses_rs2) {
        output.strval =
            (output.rs2 == 0) ? 0u : output.strval;
    }

    hart.execute_memory.next = output;
    return ExecuteResult::Success;
}
    const AluOp op = static_cast<AluOp>(output.aluop);

    uint64_t wide = 0;
    uint32_t result = 0;

    // Reset flags before executing.
    output.n = false;
    output.z = false;
    output.c = false;
    output.v = false;

    switch (op) {
        case AluOp::Add:
            // Use 64 bits to preserve the carry-out.
            wide = uint64_t(a) + uint64_t(b);
            result = static_cast<uint32_t>(wide);

            output.c = ((wide >> 32) & 1u) != 0;
            output.v =
                ((~(a ^ b) & (a ^ result)) >> 31) != 0;
            break;

        case AluOp::Sub:
            // a - b = a + (~b) + 1
            wide = uint64_t(a) +
                   uint64_t(~b) + 1u;

            result = static_cast<uint32_t>(wide);

            // C = 1 means no unsigned borrow.
            output.c = ((wide >> 32) & 1u) != 0;
            output.v =
                (((a ^ b) & (a ^ result)) >> 31) != 0;
            break;
            case AluOp::Slt:
    result = (
        static_cast<int32_t>(a) <
        static_cast<int32_t>(b)
    ) ? 1u : 0u;
    break;

case AluOp::SltU:
    result = (a < b) ? 1u : 0u;
    break;

        case AluOp::Mul:
            result = static_cast<uint32_t>(
                uint64_t(a) * uint64_t(b));
            break;
            case AluOp::MulH: {
    // Signed 32-bit operands, signed 64-bit product.
    const int64_t product =
        static_cast<int64_t>(static_cast<int32_t>(a)) *
        static_cast<int64_t>(static_cast<int32_t>(b));

    result = static_cast<uint32_t>(
        static_cast<uint64_t>(product) >> 32);
    break;
}

case AluOp::MulHSU: {
    // Signed first operand, unsigned second operand.
    const int64_t product =
        static_cast<int64_t>(static_cast<int32_t>(a)) *
        static_cast<int64_t>(b);

    result = static_cast<uint32_t>(
        static_cast<uint64_t>(product) >> 32);
    break;
}

case AluOp::MulHU: {
    // Unsigned 32-bit operands, unsigned 64-bit product.
    const uint64_t product =
        static_cast<uint64_t>(a) *
        static_cast<uint64_t>(b);

    result = static_cast<uint32_t>(product >> 32);
    break;
}

        case AluOp::Div:
            // Signed division with RISC-V edge cases.
            if (b == 0) {
                result = 0xFFFFFFFFu;
            } else if (a == 0x80000000u &&
                       b == 0xFFFFFFFFu) {
                result = a;
            } else {
                result = static_cast<uint32_t>(
                    static_cast<int32_t>(a) /
                    static_cast<int32_t>(b));
            }
            break;

        case AluOp::DivU:
            result = (b == 0) ? 0xFFFFFFFFu : a / b;
            break;

        case AluOp::Rem:
            if (b == 0) {
                result = a;
            } else if (a == 0x80000000u &&
                       b == 0xFFFFFFFFu) {
                result = 0;
            } else {
                result = static_cast<uint32_t>(
                    static_cast<int32_t>(a) %
                    static_cast<int32_t>(b));
            }
            break;

        case AluOp::RemU:
            result = (b == 0) ? a : a % b;
            break;

        case AluOp::LeftShift:
            result = a << (b & 0x1Fu);
            break;

        case AluOp::RightShiftL:
            result = a >> (b & 0x1Fu);
            break;

        case AluOp::RightShiftA: {
            const uint32_t shamt = b & 0x1Fu;
            result = a >> shamt;
            if ((a & 0x80000000u) != 0 && shamt != 0) {
                result |= ~(0xFFFFFFFFu >> shamt);
            }
            break;
        }

        case AluOp::And:
            result = a & b;
            break;

        case AluOp::Or:
            result = a | b;
            break;

        case AluOp::Xor:
            result = a ^ b;
            break;



        default:
            return ExecuteResult::IllegalOperation;
    }

    // Negative and Zero flags.
    output.n = ((result >> 31) & 1u) != 0;
    output.z = (result == 0);

    // Save the ALU result.
    output.result = result;

    // Identify the instruction opcode.
    const uint32_t opcode = output.inst & 0x7Fu;

    // Check whether this is a conditional branch.
    if (opcode == 0x63u) {
        // Extract funct3 to identify the branch condition.
        const uint8_t funct3 =
            static_cast<uint8_t>((output.inst >> 12) & 0x7u);

        // Evaluate the branch using the NZCV flags.
        const bool taken = branch_taken(funct3, output);

        // Calculate the actual next PC.
        const uint32_t next_pc =
            taken ? output.pc + output.disp
                  : output.pc + 4u;

        // Save the branch outcome and target.
        output.result = next_pc;
        // Update the predictor with the actual branch outcome.
        if (fetch_stage != nullptr) {
            fetch_stage->update_prediction(output.pc, taken);
        }
        // Check whether Fetch predicted the correct next PC.
output.control_mispredicted =
    (next_pc != output.predicted_next_pc);

if (output.control_mispredicted) {
    hart.regs.set_pc(next_pc);

    // Discard younger instructions on the wrong path.
    hart.fetch_decode.insert_bubble();
}

    }


    // Forward instruction to Execute/Memory.
    hart.execute_memory.next = output;

    return ExecuteResult::Success;
}
