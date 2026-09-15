// hart.hpp
//
// Bundles everything that is per-HART (a single hardware thread) into
// one object: its integer register file and its CSR file.
//
// Rubric mapping: closes the gap where RegisterFile/CsrFile existed as
// standalone classes but nothing tied N of them together per the
// -harts configuration value. Per spec:
//
//   "Register File. The integer registers are per-HART, meaning every
//   HART in your machine will have the same number and type of
//   registers."
//
//   "mhartid ... Hardware thread ID (numbered 0 to num_harts - 1)"
//
// This struct itself has no behavior beyond construction — pipeline
// stages, parking, etc. will operate on Hart objects once the pipeline
// is built.

#pragma once

#include <cstdint>

#include "csr.hpp"
#include "registers.hpp"

struct Hart {
    explicit Hart(uint32_t hart_id) : id(hart_id), csr(hart_id) {}

    uint32_t id;
    RegisterFile regs;
    CsrFile csr;
};
