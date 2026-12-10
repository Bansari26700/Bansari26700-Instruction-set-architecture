
#pragma once

#include <cstdint>

#include "csr.hpp"
#include "registers.hpp"
#include "pipeline.hpp"

// Each HART has its own registers, CSRs, and pipeline state.
struct Hart {
    explicit Hart(uint32_t hart_id)
        : id(hart_id), csr(hart_id) {}

    // HART identification
    uint32_t id;

    // Integer registers and control/status registers
    RegisterFile regs;
    CsrFile csr;

    // Pipeline register between Fetch and Decode
    FetchDecodeRegister fetch_decode;
    // Pipeline register between Decode and Execute stages.
    DecodeExecuteRegister decode_execute;
    // Pipeline register between Execute and Memory.
    ExecuteMemoryRegister execute_memory;
    MemoryWritebackRegister memory_writeback;

    // HART execution state
    bool parked = false;
    bool exit_requested = false;
    int exit_code = 0;
    // Indicates that the pipeline must stall for a load-use hazard.
    bool load_use_stall = false;
    bool reservation_valid = false;
    bool memory_stall = false;
    uint32_t memory_stall_cycles = 0;
    bool memory_delay_completed = false;
    uint32_t reservation_address = 0;
    bool memory_operands_need_refresh = false;


    // Reason the HART was parked
    enum class ParkReason {
    None,
    Stopped,

    InstructionPageFault,
    InstructionAccessFault,
    IllegalInstruction,

    LoadPageFault,
    LoadAccessFault,
    StorePageFault,
    StoreAccessFault
};

    ParkReason park_reason = ParkReason::None;

    // Park the HART when an instruction fetch fails.
    void park(ParkReason reason) {
        parked = true;
        park_reason = reason;
    }

    // Allow the HART to be restarted.
    void unpark() {
        parked = false;
        park_reason = ParkReason::None;
    }
    // Clear old instructions and reset pipeline stall state.
void clear_pipeline() {
    // Replace instructions in every pipeline register with bubbles.
    fetch_decode.insert_bubble();
    decode_execute.insert_bubble();
    execute_memory.insert_bubble();
    memory_writeback.insert_bubble();

    // Commit the bubbles to clear the current instructions.
    fetch_decode.commit();
    decode_execute.commit();
    execute_memory.commit();
    memory_writeback.commit();

    // Reset pipeline stall state.
    load_use_stall = false;
    memory_stall = false;
    memory_stall_cycles = 0;
    memory_delay_completed = false;
    memory_operands_need_refresh = false;

    // Clear any old atomic reservation.
    reservation_valid = false;
}
    void commit_pipeline() {
    // A memory stall freezes the three earlier pipeline registers.
    // The Memory/Writeback register still advances so older
    // instructions are not retired repeatedly.
    if (memory_stall) {
        memory_writeback.commit();
        return;
    }

    // Preserve the dependent instruction during a load-use stall.
    if (!load_use_stall) {
        fetch_decode.commit();
    }

    decode_execute.commit();
    execute_memory.commit();
    memory_writeback.commit();
}
};
