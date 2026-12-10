#include "decode_stage.hpp"
#include "bits.hpp"

// Determine instruction type using the 7-bit opcode.
InstructionType DecodeStage::classify(uint32_t instruction) const {
    uint32_t opcode = instruction & 0x7Fu;

    switch (opcode) {
        case 0x33: // OP
        case 0x2F: // AMO
            return InstructionType::R;

        case 0x03: // LOAD
        case 0x13: // OP-IMM
        case 0x67: // JALR
        case 0x73: // SYSTEM
        case 0x0F: // FENCE
            return InstructionType::I;

        case 0x23: // STORE
            return InstructionType::S;

        case 0x63: // BRANCH
            return InstructionType::B;

        case 0x37: // LUI
        case 0x17: // AUIPC
            return InstructionType::U;

        case 0x6F: // JAL
            return InstructionType::J;

        default:
            return InstructionType::Illegal;
    }
}
// Extract the I-type 12-bit immediate.
static uint32_t immediate_i(uint32_t inst) {
    uint32_t imm = (inst >> 20) & 0xFFFu;
    return static_cast<uint32_t>(sign_extend(imm, 11));
}

// Extract the S-type 12-bit immediate.
static uint32_t immediate_s(uint32_t inst) {
    uint32_t imm =
        (((inst >> 25) & 0x7Fu) << 5) |
        ((inst >> 7) & 0x1Fu);

    return static_cast<uint32_t>(sign_extend(imm, 11));
}

// Extract the B-type 13-bit branch offset.
static uint32_t immediate_b(uint32_t inst) {
    uint32_t imm =
        (((inst >> 31) & 0x1u) << 12) |
        (((inst >> 7) & 0x1u) << 11) |
        (((inst >> 25) & 0x3Fu) << 5) |
        (((inst >> 8) & 0xFu) << 1);

    return static_cast<uint32_t>(sign_extend(imm, 12));
}

// Extract the U-type upper immediate.
static uint32_t immediate_u(uint32_t inst) {
    uint32_t imm = inst & 0xFFFFF000u;
    return static_cast<uint32_t>(sign_extend(imm, 31));
}

// Extract the J-type 21-bit jump offset.
static uint32_t immediate_j(uint32_t inst) {
    uint32_t imm =
        (((inst >> 31) & 0x1u) << 20) |
        (((inst >> 12) & 0xFFu) << 12) |
        (((inst >> 20) & 0x1u) << 11) |
        (((inst >> 21) & 0x3FFu) << 1);

    return static_cast<uint32_t>(sign_extend(imm, 20));
}
// Extract the destination register (bits 11:7).
static uint8_t extract_rd(uint32_t inst) {
    return static_cast<uint8_t>((inst >> 7) & 0x1Fu);
}

// Extract source register 1 (bits 19:15).
static uint8_t extract_rs1(uint32_t inst) {
    return static_cast<uint8_t>((inst >> 15) & 0x1Fu);
}

// Extract source register 2 (bits 24:20).
static uint8_t extract_rs2(uint32_t inst) {
    return static_cast<uint8_t>((inst >> 20) & 0x1Fu);
}

// Extract funct3 (bits 14:12).
static uint8_t extract_funct3(uint32_t inst) {
    return static_cast<uint8_t>((inst >> 12) & 0x7u);
}

// Extract funct7 (bits 31:25).
static uint8_t extract_funct7(uint32_t inst) {
    return static_cast<uint8_t>((inst >> 25) & 0x7Fu);
}
// Determine which ALU operation an instruction requires.
AluOp DecodeStage::decode_alu(uint32_t inst) const {
    const uint32_t opcode = inst & 0x7Fu;
    const uint8_t funct3 = extract_funct3(inst);
    const uint8_t funct7 = extract_funct7(inst);

    // LOAD, STORE, AUIPC, LUI, and address calculations use ADD.
    if (opcode == 0x03 || opcode == 0x23 ||
        opcode == 0x17 || opcode == 0x37 ||
        opcode == 0x67 || opcode == 0x6F) {
        return AluOp::Add;
    }

    // Branch instructions compare operands by subtraction.
    if (opcode == 0x63) {
        return AluOp::Sub;
    }

    // Register-register arithmetic instructions.
    if (opcode == 0x33) {

        // RV32M multiplication and division instructions.
        if (funct7 == 0x01 &&
            config_.rv32m == OnOff::On) {
            switch (funct3) {
                case 0x0: return AluOp::Mul;
                case 0x1: return AluOp::MulH;
                case 0x2: return AluOp::MulHSU;
                case 0x3: return AluOp::MulHU;
                case 0x4: return AluOp::Div;
                case 0x5: return AluOp::DivU;
                case 0x6: return AluOp::Rem;
                case 0x7: return AluOp::RemU;
            }
        }

        switch (funct3) {
            case 0x0:
                return (funct7 == 0x20)
                    ? AluOp::Sub : AluOp::Add;
            case 0x1: return AluOp::LeftShift;
            case 0x2: return AluOp::Slt;  // SLT
            case 0x3: return AluOp::SltU; // SLTU
            case 0x4: return AluOp::Xor;
            case 0x5:
                return (funct7 == 0x20)
                    ? AluOp::RightShiftA
                    : AluOp::RightShiftL;
            case 0x6: return AluOp::Or;
            case 0x7: return AluOp::And;
        }
    }

    // Immediate arithmetic instructions.
    if (opcode == 0x13) {
        switch (funct3) {
            case 0x0: return AluOp::Add;
            case 0x1: return AluOp::LeftShift;
            case 0x2: return AluOp::Slt;  // SLTI
            case 0x3: return AluOp::SltU; // SLTIU
            case 0x4: return AluOp::Xor;
            case 0x5:
                return (funct7 == 0x20)
                    ? AluOp::RightShiftA
                    : AluOp::RightShiftL;
            case 0x6: return AluOp::Or;
            case 0x7: return AluOp::And;
        }
    }

    // SYSTEM instructions are handled separately by Decode.
    return AluOp::Add;
}
// Decode the fetched instruction and prepare it for Execute.
DecodeResult DecodeStage::decode(Hart& hart) {
    if (hart.parked) {
        return DecodeResult::IllegalInstruction;
    }

    // Read the current Fetch/Decode pipeline register.
    const Instruction& input = hart.fetch_decode.current;
    // An empty pipeline slot should not be decoded.
    if (!input.valid) {
        hart.decode_execute.insert_bubble();
        hart.load_use_stall = false;
        return DecodeResult::Success;
    }
    const uint32_t inst = input.inst;
    const uint32_t opcode = inst & 0x7Fu;

    const InstructionType type = classify(inst);

    // Park the HART if the opcode is unsupported.
    auto illegal = [&]() -> DecodeResult {
        hart.decode_execute.insert_bubble();
        hart.park(Hart::ParkReason::IllegalInstruction);
        return DecodeResult::IllegalInstruction;
    };

    if (type == InstructionType::Illegal) {
        return illegal();
    }

    const uint8_t rd = extract_rd(inst);
    const uint8_t rs1 = extract_rs1(inst);
    const uint8_t rs2 = extract_rs2(inst);
    const uint8_t funct3 = extract_funct3(inst);
    const uint8_t funct7 = extract_funct7(inst);
    // Handle FENCE memory-ordering instructions.
if (opcode == 0x0Fu) {
    if (funct3 != 0x0u) {
        return illegal();
    }

    Instruction output = input;

    output.left = 0;
    output.right = 0;
    output.result = 0;
    output.disp = 0;
    output.strval = 0;
    output.rd = 0;
    output.rs1 = 0;
    output.rs2 = 0;
    output.uses_rs1 = false;
    output.uses_rs2 = false;
    output.writes_rd = false;
    output.memop = 0;
    output.is_atomic = false;
    output.atomic_funct5 = 0;
    output.aluop = static_cast<uint8_t>(AluOp::Add);

    hart.load_use_stall = false;
    hart.decode_execute.next = output;

    return DecodeResult::Success;
}
// Handle SFENCE.VMA virtual memory synchronization.
if ((inst & 0xFE007FFFu) == 0x12000073u) {
    Instruction output = input;

    output.left = 0;
    output.right = 0;
    output.result = 0;
    output.disp = 0;
    output.strval = 0;
    output.rd = 0;
    output.rs1 = 0;
    output.rs2 = 0;
    output.uses_rs1 = false;
    output.uses_rs2 = false;
    output.writes_rd = false;
    output.memop = 0;
    output.is_atomic = false;
    output.atomic_funct5 = 0;
    output.aluop = static_cast<uint8_t>(AluOp::Add);

    hart.load_use_stall = false;
    hart.decode_execute.next = output;

    return DecodeResult::Success;
}
    // Validate SYSTEM instruction encodings.
if (opcode == 0x73u) {
    switch (funct3) {
        case 0x0:
            // Only ECALL is supported with funct3 = 0.
            if (inst != 0x00000073u) {
                return illegal();
            }
            break;

        case 0x1: // CSRRW
        case 0x2: // CSRRS
        case 0x3: // CSRRC
        case 0x5: // CSRRWI
        case 0x6: // CSRRSI
        case 0x7: // CSRRCI
            break;

        default:
            return illegal();
    }
}
    // Check whether the instruction in Execute is a load.
    const Instruction& executing = hart.decode_execute.current;
    // Loads and atomic instructions produce their register
    // results in the Memory stage.
    const uint32_t executing_opcode = executing.inst & 0x7Fu;
    
    const bool executing_result_not_ready =
    executing.valid &&
    (executing_opcode == 0x03u ||
    executing_opcode == 0x2Fu);
    // Determine which source registers Decode actually uses.
    // Determine whether this is a SYSTEM instruction.
const bool is_system = (opcode == 0x73u);

// Register-based CSR instructions use rs1.
// Immediate-based CSR instructions and ECALL do not.
const bool reads_rs1 =
    is_system
        ? (funct3 == 0x1u ||
           funct3 == 0x2u ||
           funct3 == 0x3u)
        : (type == InstructionType::R ||
           type == InstructionType::I ||
           type == InstructionType::S ||
           type == InstructionType::B);
    
   const bool is_lr_w =
   opcode == 0x2Fu &&
   ((inst >> 27) & 0x1Fu) == 0x02u;
   
   const bool reads_rs2 =
   (type == InstructionType::R ||
   type == InstructionType::S ||
   type == InstructionType::B) &&
   !is_lr_w;
    
    // Detect a dependency on the load destination register.
    hart.load_use_stall =
    executing_result_not_ready &&
    executing.rd != 0 &&
    ((reads_rs1 && rs1 == executing.rd) ||
     (reads_rs2 && rs2 == executing.rd));

     // Validate RV32A atomic instruction encodings.
     if (opcode == 0x2Fu) {
        const uint8_t funct5 =
        static_cast<uint8_t>((inst >> 27) & 0x1Fu);
        
        // RV32A must be enabled, and RV32A word operations
        // require funct3 = 010.
        if (config_.rv32a != OnOff::On || funct3 != 0x2u) {
            return illegal();
        }
        
        // LR.W requires rs2 = x0.
        if (funct5 == 0x02u && rs2 != 0) {
            return illegal();
        }
        
        // Supported RV32A operations.
        switch (funct5) {
            case 0x02: // LR.W
            case 0x03: // SC.W
            case 0x01: // AMOSWAP.W
            case 0x00: // AMOADD.W
            case 0x04: // AMOXOR.W
            case 0x0C: // AMOAND.W
            case 0x08: // AMOOR.W
            case 0x10: // AMOMIN.W
            case 0x14: // AMOMAX.W
            case 0x18: // AMOMINU.W
            case 0x1C: // AMOMAXU.W
            break;
            
            
            default:
            return illegal();
        }
    }

    // Validate arithmetic encodings and RV32M availability.
    if (opcode == 0x33) {
        if (funct7 == 0x01) {
            if (config_.rv32m != OnOff::On) {
    return illegal();
}
        } else if (funct7 != 0x00 &&
                   !(funct7 == 0x20 &&
                     (funct3 == 0x0 || funct3 == 0x5))) {
            return illegal();
        }
    }

    if (opcode == 0x13) {
        if (funct3 == 0x1 && funct7 != 0x00) {
            return illegal();
        }

        if (funct3 == 0x5 &&
            funct7 != 0x00 && funct7 != 0x20) {
            return illegal();
        }
    }

    // Prepare the next Decode/Execute pipeline register.
    Instruction output = input;
    output.left = 0;
    output.right = 0;
    output.result = 0;
    output.strval = 0;
    output.disp = 0;
    output.rd = 0;
    // Save source register numbers for operand forwarding.
    output.rs1 = rs1;
    output.rs2 = rs2;
    
 // Identify which source registers the instruction uses.
output.uses_rs1 = reads_rs1;
    
    output.uses_rs2 =
    (type == InstructionType::R ||
     type == InstructionType::S ||
     type == InstructionType::B);
     
     
     // Stores and branches do not write a destination register
     // ECALL also does not write rd.
     output.writes_rd =
     (type == InstructionType::R ||
     type == InstructionType::I ||
     type == InstructionType::U ||
     type == InstructionType::J) &&
     !(opcode == 0x73 && inst == 0x00000073u);
     output.aluop = static_cast<uint8_t>(decode_alu(inst));
     // Preserve RV32A instruction information for later stages.
     output.is_atomic = (opcode == 0x2Fu);
     output.atomic_funct5 = output.is_atomic
     ? static_cast<uint8_t>((inst >> 27) & 0x1Fu)
     : 0;
     
     // LR.W reads rs1 but does not read rs2.
     if (output.is_atomic && output.atomic_funct5 == 0x02u) {
        output.uses_rs2 = false;
     }

    switch (type) {
        case InstructionType::R:
        output.left = hart.regs.read(rs1);
        output.right = hart.regs.read(rs2);
        output.rd = rd;
        
        // RV32A uses rs1 as the memory address and
        // rs2 as the value for SC.W and AMO operations.
        if (output.is_atomic) {
            output.strval = hart.regs.read(rs2);
        }
        break;
        case InstructionType::I:
    if (is_system && funct3 != 0) {
        // CSR immediate instructions use a 5-bit unsigned value.
        output.left = (funct3 >= 0x5u)
            ? static_cast<uint32_t>(rs1)
            : hart.regs.read(rs1);

        // CSR address is an unsigned 12-bit value.
        output.right = (inst >> 20) & 0xFFFu;
    } else {
        output.left = hart.regs.read(rs1);
        output.right = immediate_i(inst);
    }

    output.rd = rd;

            // Shift-immediate instructions use only five bits.
            if (opcode == 0x13 &&
                (funct3 == 0x1 || funct3 == 0x5)) {
                output.right = (inst >> 20) & 0x1Fu;
            }

            // SYSTEM instructions do not all write rd.
            if (opcode == 0x73 && inst == 0x00000073u) {
                output.rd = 0; // ECALL
            }
            break;

        case InstructionType::S:
            output.left = hart.regs.read(rs1);
            output.right = immediate_s(inst);
            output.strval = hart.regs.read(rs2);
            output.rd = 0;
            break;

        case InstructionType::B:
            output.left = hart.regs.read(rs1);
            output.right = hart.regs.read(rs2);
            output.disp = immediate_b(inst);
            output.rd = 0;
            break;

        case InstructionType::U:
            output.left = (opcode == 0x17) ? input.pc : 0;
            output.right = immediate_u(inst);
            output.rd = rd;
            break;

        case InstructionType::J:
            output.left = input.pc;
            output.right = immediate_j(inst);
            output.disp = immediate_j(inst);
            output.rd = rd;
            break;

        case InstructionType::Illegal:
            return illegal();
    }

    // Insert a bubble when a load-use hazard is detected.
    if (hart.load_use_stall) {
        hart.decode_execute.insert_bubble();
        return DecodeResult::Success;
    }
    
    // No hazard: advance the decoded instruction normally.
    hart.decode_execute.next = output;
    return DecodeResult::Success;
}