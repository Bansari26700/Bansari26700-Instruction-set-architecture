// csr.hpp
//
// Per-HART Control and Status Registers.
//
// Rubric mapping: "Registers" > "Control and Status Registers" section
// of the spec, and the CSR table (mhartid, satp, cycle/cycleh,
// time/timeh, instret/instreth).
//
// Key design points from the spec:
// - A CSR's register number is NOT an array index (0xF14, 0x180, 0xC00,
//   etc. are sparse), so lookups are done with a switch keyed on the raw
//   CSR number rather than indexing into an array.
// - Read-only CSRs (cycle/cycleh, time/timeh, instret/instreth, and
//   mhartid) fault on write: per spec, "Writing to a read-only CSR will
//   trigger an illegal instruction and park the HART." satp is the only
//   read-write CSR. NOTE: the original write-up's CSR table listed
//   mhartid as RW, but course TA Daniel Joy confirmed on Discord
//   (9/4/26) that mhartid should be read-only — this class follows that
//   correction, not the write-up's table.
// - 64-bit values are exposed as two 32-bit halves (low + "h" suffixed
//   high register), since RISC-V is a 32-bit ISA and user software reads
//   them with two separate instructions.
// - satp is only meaningfully writable if the MMU is enabled per
//   configuration; when -mmu=off, the machine should hardwire satp to 0
//   regardless of what this class does (that policy belongs to the MMU /
//   machine level, not here — this class always allows the write, per
//   the CSR table which lists satp as plain RW).

#pragma once

#include <cstdint>

class CsrFile {
public:
    explicit CsrFile(uint32_t hart_id) : mhartid_(hart_id) {}

    // Attempts to read `csr_num`. On success, writes the value into `out`
    // and returns true. Returns false if `csr_num` is not a recognized
    // CSR (caller should treat this as an illegal instruction / fault,
    // per spec).
    bool read(uint32_t csr_num, uint32_t& out) const;

    // Attempts to write `value` into `csr_num`. Returns true on success.
    // Returns false if `csr_num` is unrecognized OR is read-only (caller
    // should treat this as an illegal instruction and park the HART, per
    // spec).
    bool write(uint32_t csr_num, uint32_t value);

    // Advances the per-HART cycle counter by one. Per spec, this must
    // only be called while the HART's PC is actually advancing (i.e. not
    // parked, not stalled) — the caller (pipeline) is responsible for
    // that gating, not this class.
    void tick_cycle() { ++cycle_; }

    // Advances the per-HART instructions-retired counter by one. Per
    // spec this happens at fetch time, and counts even instructions
    // later flushed by a branch misprediction.
    void retire_instruction() { ++instret_; }

    uint32_t satp() const { return satp_; }
    void set_satp(uint32_t value) { satp_ = value; }

private:
    uint32_t mhartid_;
    uint32_t satp_ = 0; // Spec: "The SATP register starts cleared to 0."
    uint64_t cycle_ = 0;
    uint64_t instret_ = 0;

    // Returns the current UNIX time in seconds (used by the time/timeh
    // CSRs). Factored out so it's easy to see/replace if a fixed clock
    // is ever needed for deterministic testing.
    static uint64_t unix_time_now();
};
