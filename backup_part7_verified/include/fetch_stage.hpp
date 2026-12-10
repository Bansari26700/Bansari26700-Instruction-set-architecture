
#pragma once

#include <cstdint>
#include <unordered_map>

#include "config.hpp"
#include "hart.hpp"

// Result of fetching one instruction.
enum class FetchResult {
    Success,
    PageFault,
    AccessFault
};

// Fetch stage for one HART.
// Reads instructions and writes them into the next
// Fetch/Decode pipeline register.
class FetchStage {
public:
    explicit FetchStage(const Config& config)
        : max_entries_(config.bp_slots),
          default_history_(
              static_cast<uint8_t>(config.bp_default & 0x3)) {}

    // Fetch one instruction through the memory interface.
    // Implemented in fetch_stage.cpp.
    FetchResult fetch(Hart& hart, class MemorySeam& memory);

    // Return the prediction history for a branch PC.
    uint8_t predict(uint32_t branch_pc) const;

    // Record a new branch outcome using a 2-bit shift register.
    void update_prediction(uint32_t branch_pc, bool taken);

private:
    int max_entries_;
    uint8_t default_history_;

    // Maps branch PC addresses to 2-bit histories.
    std::unordered_map<uint32_t, uint8_t> branch_history_;
};
