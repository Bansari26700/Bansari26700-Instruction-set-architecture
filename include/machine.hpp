// machine.hpp
//
// The top-level machine: owns the shared RAM and exactly `cfg.harts`
// Hart objects (each with its own independent register file and CSR
// file, per spec). This is the piece that was previously missing —
// RegisterFile/CsrFile existed as classes, but nothing actually
// instantiated one set per HART based on the -harts configuration value.
//
// This class does NOT yet run anything (no pipeline, no threads) — it
// only owns and constructs the per-HART state and shared memory, ready
// for the pipeline stages to be built on top of it next.

#pragma once

#include <vector>

#include "config.hpp"
#include "hart.hpp"
#include "ram.hpp"

class Machine {
public:
    explicit Machine(const Config& cfg) : ram_(cfg.mem_bytes) {
        harts_.reserve(static_cast<size_t>(cfg.harts));
        for (int i = 0; i < cfg.harts; ++i) {
            // mhartid is numbered 0 to num_harts - 1, per spec.
            harts_.emplace_back(static_cast<uint32_t>(i));
        }
    }

    int hart_count() const { return static_cast<int>(harts_.size()); }

    Hart& hart(int index) { return harts_[static_cast<size_t>(index)]; }
    const Hart& hart(int index) const { return harts_[static_cast<size_t>(index)]; }

    Ram& ram() { return ram_; }
    const Ram& ram() const { return ram_; }

private:
    Ram ram_;
    std::vector<Hart> harts_;
};
