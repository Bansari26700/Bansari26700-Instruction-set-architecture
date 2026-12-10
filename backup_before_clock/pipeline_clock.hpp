#pragma once

#include <barrier>
#include <atomic>
#include <cstddef>

class PipelineClock {
public:
    explicit PipelineClock(std::ptrdiff_t participants)
        : rising_barrier_(participants),
          falling_barrier_(participants) {}

    // Synchronize participants at the rising edge.
    void wait_rising_edge() {
        rising_barrier_.arrive_and_wait();
    }

    // Synchronize participants at the falling edge.
    void wait_falling_edge() {
        falling_barrier_.arrive_and_wait();
    }

    // Request termination of the pipeline.
    void request_stop() {
        stop_requested_.store(true);
    }

    // Check whether termination has been requested.
    bool stop_requested() const {
        return stop_requested_.load();
    }

private:
    std::barrier<> rising_barrier_;
    std::barrier<> falling_barrier_;

    std::atomic<bool> stop_requested_{false};
};