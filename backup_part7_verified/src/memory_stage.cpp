#include "memory_stage.hpp"

#include <cstdint>
#include <iostream>

void MemoryStage::process(Hart& hart, MemorySeam& memory) {

    Instruction output = hart.execute_memory.current;

    // Skip pipeline bubbles.
    if (!output.valid) {
        hart.memory_writeback.insert_bubble();
        return;
    }

    const uint32_t opcode = output.inst & 0x7Fu;
    const uint32_t funct3 = (output.inst >> 12) & 0x7u;
    const uint32_t address = output.result;

    // LOAD instructions.
    if (opcode == 0x03u) {

        uint32_t size_bytes = 0;

        switch (funct3) {
            case 0x0: // LB
            case 0x4: // LBU
                size_bytes = 1;
                break;

            case 0x1: // LH
            case 0x5: // LHU
                size_bytes = 2;
                break;

            case 0x2: // LW
                size_bytes = 4;
                break;

            default:
                hart.park(Hart::ParkReason::IllegalInstruction);
                hart.memory_writeback.insert_bubble();
                return;
        }
        DataReadResult read =
        memory.read_data_for_hart(
        hart.id,
        address,
        size_bytes
        );
        if (read.fault != MemoryFault::None) {

            hart.park(
                read.fault == MemoryFault::PageFault
                    ? Hart::ParkReason::LoadPageFault
                    : Hart::ParkReason::LoadAccessFault
            );

            hart.memory_writeback.insert_bubble();
            return;
        }

        // Apply sign extension or zero extension.
        switch (funct3) {
            case 0x0: // LB
                output.result =
                    (read.value & 0x80u)
                        ? (read.value | 0xFFFFFF00u)
                        : read.value;
                break;

            case 0x1: // LH
                output.result =
                    (read.value & 0x8000u)
                        ? (read.value | 0xFFFF0000u)
                        : read.value;
                break;

            default:
                // LW, LBU, and LHU.
                output.result = read.value;
                break;
        }
    }

    // STORE instructions.
    else if (opcode == 0x23u) {

        uint32_t size_bytes = 0;

        switch (funct3) {
            case 0x0: // SB
                size_bytes = 1;
                break;

            case 0x1: // SH
                size_bytes = 2;
                break;

            case 0x2: // SW
                size_bytes = 4;
                break;

            default:
                hart.park(Hart::ParkReason::IllegalInstruction);
                hart.memory_writeback.insert_bubble();
                return;
        }

        MemoryFault fault = memory.write_data_for_hart(
    hart.id,
    address,
    size_bytes,
    output.strval
);
        if (fault != MemoryFault::None) {

            hart.park(
                fault == MemoryFault::PageFault
                    ? Hart::ParkReason::StorePageFault
                    : Hart::ParkReason::StoreAccessFault
            );

            hart.memory_writeback.insert_bubble();
            return;
        }
    }
        // ATOMIC instructions (RV32A).
    else if (opcode == 0x2Fu) {

        const uint32_t funct5 = (output.inst >> 27) & 0x1Fu;

        // LR.W - Load Reserved
        if (funct5 == 0x02u) {

            LoadReservedResult result =
                memory.load_reserved(hart, address);

            if (result.fault != MemoryFault::None) {
                hart.park(
                    result.fault == MemoryFault::PageFault
                        ? Hart::ParkReason::LoadPageFault
                        : Hart::ParkReason::LoadAccessFault
                );

                hart.memory_writeback.insert_bubble();
                return;
            }

            // LR.W writes the loaded value to rd.
            output.result = result.value;
        }

        // SC.W - Store Conditional
        else if (funct5 == 0x03u) {

            StoreConditionalResult result =
                memory.store_conditional(
                    hart,
                    address,
                    output.strval
                );

            if (result.fault != MemoryFault::None) {
                hart.park(
                    result.fault == MemoryFault::PageFault
                        ? Hart::ParkReason::StorePageFault
                        : Hart::ParkReason::StoreAccessFault
                );

                hart.memory_writeback.insert_bubble();
                return;
            }

            // RISC-V: 0 = success, nonzero = failure.
            output.result = result.success ? 0u : 1u;
        }
        // Other RV32A atomic memory operations.
        else {
            AtomicOp operation;
            
            switch (funct5) {
                case 0x01u:
                operation = AtomicOp::Swap;
                break;
                case 0x00u:
                operation = AtomicOp::Add;
                break;
                case 0x04u:
                operation = AtomicOp::Xor;
                break;
                
                case 0x0Cu:
                operation = AtomicOp::And;
                break;
                case 0x08u:
                operation = AtomicOp::Or;
                break;
                case 0x10u:
                operation = AtomicOp::Min;
                break;
                case 0x14u:
                operation = AtomicOp::Max;
                break;
                case 0x18u:
                operation = AtomicOp::MinU;
                break;
                case 0x1Cu:
                operation = AtomicOp::MaxU;
                break;
                
                default:
                hart.park(Hart::ParkReason::IllegalInstruction);
                hart.memory_writeback.insert_bubble();
                return;
                }
                
                AtomicResult result = memory.atomic_word_for_hart(
                    hart.id,
                    address,
                    operation,
                    output.strval
                );
                
                if (result.fault != MemoryFault::None) {
                    hart.park(
                        result.fault == MemoryFault::PageFault
                        ? Hart::ParkReason::StorePageFault
                        : Hart::ParkReason::StoreAccessFault
                    );
                    
                    hart.memory_writeback.insert_bubble();
                    return;
                }
                
                // AMO instructions return the original memory value.
                output.result = result.old_value;
            }
    }

    // Forward the instruction to Writeback.
    hart.memory_writeback.next = output;
}