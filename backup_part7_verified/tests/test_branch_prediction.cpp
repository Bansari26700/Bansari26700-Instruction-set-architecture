
#include <cassert>
#include <cstdint>
#include <iostream>

#include "fetch_stage.hpp"
#include "config.hpp"

int main() {
    Config cfg{};

    // Start with a not-taken prediction (history 00).
    cfg.bp_default = 0;

    FetchStage fetch(cfg);

    const uint32_t branch_pc = 0x100;

    // Initial history: 00
    assert(fetch.predict(branch_pc) == 0);

    // Taken: 00 -> 01
    fetch.update_prediction(branch_pc, true);
    assert(fetch.predict(branch_pc) == 1);

    // Taken: 01 -> 11
    fetch.update_prediction(branch_pc, true);
    assert(fetch.predict(branch_pc) == 3);

    // Not taken: 11 -> 10
    fetch.update_prediction(branch_pc, false);
    assert(fetch.predict(branch_pc) == 2);

    // Not taken: 10 -> 00
    fetch.update_prediction(branch_pc, false);
    assert(fetch.predict(branch_pc) == 0);

    // A different branch should retain its default history.
    assert(fetch.predict(0x200) == 0);

    std::cout << "All branch predictor tests passed!\n";
    return 0;
}
