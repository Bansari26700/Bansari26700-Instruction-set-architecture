#include "memory_seam.hpp"
#include "fetch_stage.hpp"

#include <cstdint>

// Return the stored 2-bit history for a branch address.
// If the address is not in the table, use the configured default.
uint8_t FetchStage::predict(uint32_t branch_pc) const {
    auto it = branch_history_.find(branch_pc);

    if (it != branch_history_.end()) {
        return it->second;
    }

    return default_history_;
}

// Update the history using a 2-bit shift register.
// Shift left, add the latest outcome, and keep only two bits.
void FetchStage::update_prediction(uint32_t branch_pc, bool taken) {
    if (max_entries_ <= 0) {
        return;
    }

    auto it = branch_history_.find(branch_pc);

    if (it == branch_history_.end()) {
        // If the table is full, remove one existing entry.
        if (branch_history_.size() >=
            static_cast<size_t>(max_entries_)) {
            branch_history_.erase(branch_history_.begin());
        }

        it = branch_history_
                 .emplace(branch_pc, default_history_)
                 .first;
    }

    it->second = static_cast<uint8_t>(
        ((it->second << 1) | (taken ? 1u : 0u)) & 0x3u
    );
}
// Fetch one instruction for the given HART.
FetchResult FetchStage::fetch(Hart& hart, MemorySeam& memory) {

    if (hart.parked) {
        return FetchResult::AccessFault;
    }
    // Do not fetch a new instruction during a load-use stall.
    if (hart.load_use_stall) {
        return FetchResult::Success;
    }

    uint32_t pc = hart.regs.pc();

    InstructionReadResult result = memory.read_instruction(pc);

    if (result.fault == MemoryFault::PageFault) {
        hart.park(Hart::ParkReason::InstructionPageFault);
        return FetchResult::PageFault;
    }

    if (result.fault == MemoryFault::AccessFault) {
        hart.park(Hart::ParkReason::InstructionAccessFault);
        return FetchResult::AccessFault;
    }

    hart.fetch_decode.next = Instruction{};
    hart.fetch_decode.next.inst = result.instruction;
    hart.fetch_decode.next.valid = true;
    
    // Save the original PC before Fetch advances it.
    hart.fetch_decode.next.pc = pc;
    // Fetch currently predicts sequential execution.
    
    // Default prediction: next sequential instruction.
    uint32_t predicted_pc = pc + 4u;

    const uint32_t inst = result.instruction;
    const uint32_t opcode = inst & 0x7Fu;

    // Conditional branch opcode.
    if (opcode == 0x63u) {
        // Reconstruct the B-type branch displacement.
        uint32_t imm =
            (((inst >> 31) & 0x1u) << 12) |
            (((inst >> 7)  & 0x1u) << 11) |
            (((inst >> 25) & 0x3Fu) << 5) |
            (((inst >> 8)  & 0xFu) << 1);

        // Sign-extend the 13-bit branch displacement.
        if (imm & 0x1000u) {
            imm |= 0xFFFFE000u;
        }

        // Use the most recent outcome in the 2-bit history.
        const bool predicted_taken = (predict(pc) & 0x1u) != 0;

        if (predicted_taken) {
            predicted_pc = pc + imm;
        }
    }

    // Remember the predicted next PC for Execute.
    hart.fetch_decode.next.predicted_next_pc = predicted_pc;
    hart.regs.set_pc(predicted_pc);

// Count successfully fetched instructions.
hart.csr.retire_instruction();

// Advance the cycle counter when the PC changes.
if (predicted_pc != pc) {
    hart.csr.tick_cycle();
}

return FetchResult::Success;
}