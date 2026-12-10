#pragma once

#include <cstdint>
#include <mutex>

#include "machine.hpp"

// Coordinates atomic memory operations across HARTs.
class AtomicMemory {
public:
    explicit AtomicMemory(Machine& machine)
        : machine_(machine) {}

    // Invalidate reservations that overlap a memory write.
    // The caller must hold the shared memory mutex.
    void invalidate_reservations(
        uint32_t address,
        uint32_t size_bytes) {

        const uint64_t write_start = address;
        const uint64_t write_end = write_start + size_bytes;

        for (int i = 0; i < machine_.hart_count(); ++i) {
            Hart& hart = machine_.hart(i);

            if (!hart.reservation_valid) {
                continue;
            }

            const uint64_t reserved_start =
                hart.reservation_address;
            const uint64_t reserved_end =
                reserved_start + 4u;

            if (write_start < reserved_end &&
                reserved_start < write_end) {
                hart.reservation_valid = false;
            }
        }
    }

    std::mutex& mutex() {
        return machine_.memory_mutex();
    }

private:
    Machine& machine_;
};
