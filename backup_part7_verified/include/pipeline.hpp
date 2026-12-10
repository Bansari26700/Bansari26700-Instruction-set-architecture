
#pragma once

#include <cstdint>

// Information passed between pipeline stages.
// For Part III, the fetch stage only fills in "inst".
struct Instruction {
    uint32_t inst = 0x00000013; // NOP
    bool valid = false;
    uint32_t pc = 0; 
    uint32_t predicted_next_pc = 0;
    uint32_t left = 0;
    uint32_t right = 0;
    uint32_t result = 0;
    uint32_t disp = 0;
    uint32_t strval = 0;  // Value from rs2 for STORE instructions

    uint8_t rd = 0;
    // Source registers used for operand forwarding.
    uint8_t rs1 = 0;
    uint8_t rs2 = 0;
    // Whether the instruction actually reads these registers.
    bool uses_rs1 = false;
    bool uses_rs2 = false;
    // Whether the instruction writes a destination register.
    bool writes_rd = false;
    uint8_t memop = 0;
    uint8_t aluop = 0;
    bool is_atomic = false;
    uint8_t atomic_funct5 = 0;
    bool control_mispredicted = false;

    // ALU status flags (NZCV).
    bool n = false;  // Negative: result sign bit
    bool z = false;  // Zero: result equals zero
    bool c = false;  // Carry: for SUB, 1 means no borrow
    bool v = false;  // Overflow: signed arithmetic overflow
};

// Intermediate register between Fetch and Decode.
// Fetch writes "next"; Decode reads "current".

struct FetchDecodeRegister {
    // Decode reads the current instruction.
    Instruction current{};

    // Fetch writes the next instruction.
    Instruction next{};

    // Called at the pipeline register update boundary.
    void commit() {
        current = next;
    }

    // Insert a NOP bubble into the next pipeline register.
    void insert_bubble() {
        next = Instruction{};
    }
};

// Intermediate register between Decode and Execute.
// Decode writes "next"; Execute reads "current".
struct DecodeExecuteRegister {
    // Execute reads the current decoded instruction.
    Instruction current{};

    // Decode writes the next decoded instruction.
    Instruction next{};

    // Move the next instruction into the current register.
    void commit() {
        current = next;
    }

    // Insert a NOP instruction into the pipeline.
    void insert_bubble() {
        next = Instruction{};
    }
};

 // Intermediate register between Execute and Memory.
 // Execute writes "next"; Memory reads "current".
 struct ExecuteMemoryRegister {
     Instruction current{};
     Instruction next{};

     // Move the next instruction into the current register.
     void commit() {
         current = next;
     }

     // Insert a NOP bubble into the pipeline.
     void insert_bubble() {
         next = Instruction{};
     }
 };

// Intermediate register between Memory and Writeback.
// Memory writes "next"; Writeback reads "current".
struct MemoryWritebackRegister {
    Instruction current{};
    Instruction next{};

    // Move the next instruction into the current register.
    void commit() {
        current = next;
    }

    // Insert a NOP bubble into the pipeline.
    void insert_bubble() {
        next = Instruction{};
    }
};
