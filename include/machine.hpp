
#pragma once

#include <vector>
#include <mutex>
#include <cstdint>
#include <iostream>

#include "config.hpp"
#include "hart.hpp"
#include "ram.hpp"


struct HartStartRequest {
    int hart_id;
    uint32_t satp;
    uint32_t start_pc;
    uint32_t argument;
};

class Machine {
public:
    explicit Machine(const Config& cfg)
    : ram_(cfg.mem_bytes),
      mmu_enabled_(cfg.mmu == OnOff::On) {
        harts_.reserve(static_cast<size_t>(cfg.harts));

        for (int i = 0; i < cfg.harts; ++i) {
            harts_.emplace_back(static_cast<uint32_t>(i));
        }
    }

    int hart_count() const {
        return static_cast<int>(harts_.size());
    }
    // Return whether virtual memory is enabled.
bool mmu_enabled() const {
    return mmu_enabled_;
}

    Hart& hart(int index) {
        return harts_[static_cast<size_t>(index)];
    }

    const Hart& hart(int index) const {
        return harts_[static_cast<size_t>(index)];
    }

    Ram& ram() { return ram_; }
    const Ram& ram() const { return ram_; }

    std::mutex& memory_mutex() {
        return memory_mutex_;
    }

    std::mutex& io_mutex() {
        return io_mutex_;
    }
    // Configure the output stream used by PUTCHAR.
void set_output_stream(std::ostream& stream) {
    output_stream_ = &stream;
}

// Return the selected output stream.
std::ostream& output_stream() {
    return *output_stream_;
}

    bool hart_is_parked(int index) const {
        if (index < 0 || index >= hart_count()) {
            return false;
        }

        return hart(index).parked;
    }

    // Queue a HART start to be applied at the end of the current cycle.
    bool queue_hart_start(int index, uint32_t satp, uint32_t start_pc, uint32_t argument) {
        if (index < 0 || index >= hart_count()) {
            return false;
        }

        Hart& target = hart(index);

        if (!target.parked) {
            return false;
        }

        for (const auto& request : pending_hart_starts_) {
            if (request.hart_id == index) {
                return false;
            }
        }

        pending_hart_starts_.push_back({index, satp, start_pc, argument});
        return true;
    }

    // Apply queued starts at the end of the current cycle.
    void apply_pending_hart_starts() {
        for (const auto& request : pending_hart_starts_) {
            Hart& target = hart(request.hart_id);

          if (target.parked) {
    target.csr.set_satp(
    mmu_enabled_ ? request.satp : 0u
);
    target.regs.set_pc(request.start_pc);
    target.regs.write(13, request.argument);
    target.clear_pipeline();
    target.unpark();
}
        }

        pending_hart_starts_.clear();
    }
    // Immediate start retained for existing tests and compatibility.
bool start_hart(int index, uint32_t start_pc, uint32_t argument) {
    if (index < 0 || index >= hart_count()) {
        return false;
    }

    Hart& target = hart(index);

    if (!target.parked) {
        return false;
    }

    target.regs.set_pc(start_pc);
    target.regs.write(13, argument);
    target.clear_pipeline();
    target.unpark();

    return true;
}

bool start_hart(int index, uint32_t start_pc) {
    return start_hart(index, start_pc, 0);
}
// Stop a running HART.
bool stop_hart(int index) {
    // Reject invalid HART IDs.
    if (index < 0 || index >= hart_count()) {
        return false;
    }

    Hart& target = hart(index);

    // Reject a HART that is already dormant.
    if (target.parked) {
        return false;
    }

    // Park the target and clear its pipeline.
    target.park(Hart::ParkReason::Stopped);
    target.clear_pipeline();

    return true;
}
private:
    Ram ram_;
    bool mmu_enabled_;
    std::vector<Hart> harts_;
    std::vector<HartStartRequest> pending_hart_starts_;

    std::mutex memory_mutex_;
    std::mutex io_mutex_;
    // Use standard output by default.
std::ostream* output_stream_ = &std::cout;
};
