#include "pipeline_clock.hpp"

#include <cassert>
#include <iostream>
#include <thread>
#include <atomic>

int main() {
    // Two participants: main thread and worker thread.
    PipelineClock clock(2);

    std::atomic<int> rising_count{0};
    std::atomic<int> falling_count{0};
    std::atomic<int> completed_cycles{0};

    std::thread worker([&]() {
        while (true) {
            clock.wait_rising_edge();

            if (clock.stop_requested()) {
                clock.wait_falling_edge();
                break;
            }

            ++rising_count;

            ++falling_count;
            clock.wait_falling_edge();

            ++completed_cycles;
        }
    });

    // Run five clock cycles.
    for (int cycle = 0; cycle < 5; ++cycle) {
        clock.wait_rising_edge();
        clock.wait_falling_edge();

        assert(rising_count.load() == cycle + 1);
        assert(falling_count.load() == cycle + 1);
    }

    // Request shutdown before the next rising edge.
    clock.request_stop();

    // Release the worker through its final cycle.
    clock.wait_rising_edge();
    clock.wait_falling_edge();

    // Confirm that the worker terminates cleanly.
    worker.join();

    assert(clock.stop_requested());
    assert(completed_cycles.load() == 5);

    std::cout << "Rising-edge synchronization test passed!\n";
    std::cout << "Falling-edge synchronization test passed!\n";
    std::cout << "Clock cycle test passed!\n";
    std::cout << "Thread shutdown test passed!\n";

    return 0;
}