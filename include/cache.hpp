
#pragma once

#include <cstdint>
#include <vector>

#include "config.hpp"

// MESI states used for cache coherence.
enum class MesiState {
    Modified,
    Exclusive,
    Shared,
    Invalid
};

// Represents one cache block.
struct CacheLine {
    bool valid = false;
    bool dirty = false;

    uint64_t tag = 0;

    MesiState mesi = MesiState::Invalid;

    // Cache block contents.
    std::vector<uint8_t> data;
    // Track which individual bytes have been modified.
std::vector<uint8_t> dirty_bytes;

    // Replacement-policy bookkeeping.
    uint64_t inserted_at = 0;
    uint64_t last_used_at = 0;
    uint64_t frequency = 0;
};

// Represents one set containing one or more cache ways.
struct CacheSet {
    std::vector<CacheLine> lines;
};

// Represents one configured cache level.
class CacheLevel {
public:
    explicit CacheLevel(const CacheConfig& config);

    // Return a matching cache line, or nullptr on a miss.
    CacheLine* find_line(uint64_t address);
    // Select a cache line for insertion or replacement.
    CacheLine* select_victim(uint64_t address);
    // Insert a complete cache block.
    // Returns false if replacing a dirty line would lose data.
    bool insert_block(
        uint64_t address,
        const std::vector<uint8_t>& block_data
    );
    // Update replacement-policy information after a cache hit.
    void record_access(CacheLine& line);
    
    // Update replacement-policy information after inserting a line.
    void record_insertion(CacheLine& line);

    // Return the set containing this address.
    CacheSet& set_for(uint64_t address);

    // Calculate the original memory address of a cached block.
    uint64_t block_address(
        uint64_t address,
        const CacheLine& line
    ) const;

    uint64_t block_size() const {
        return block_size_;
    }

    uint64_t set_count() const {
        return sets_.size();
    }

    uint64_t ways() const {
        return ways_;
    }
    WritePolicy write_policy() const {
        return config_.write_policy;
    }

private:
    CacheConfig config_;

    uint64_t block_size_ = 0;
    uint64_t ways_ = 0;
    uint64_t access_counter_ = 0;

    std::vector<CacheSet> sets_;
};
