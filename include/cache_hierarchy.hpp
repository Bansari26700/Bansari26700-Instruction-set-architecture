#pragma once

#include <cstdint>
#include <vector>

#include "cache.hpp"
#include "config.hpp"
#include "ram.hpp"
#include <unordered_map>
#include <unordered_set>
#include <mutex>
// Manages the configured L1, L2, and L3 caches.
class CacheHierarchy {
public:
    CacheHierarchy(const Config& config, Ram& ram);
    CacheLevel& get_hart_l1(uint32_t hart_id);
    CacheLevel& get_hart_l2(uint32_t hart_id);
    // Write back and invalidate a dormant HART's private cache.
bool flush_and_invalidate_hart(uint32_t hart_id);
    // Check whether a HART already has a valid L1 cache line.
// This lookup must not change cache contents or statistics.
bool is_hart_l1_hit(uint32_t hart_id, uint64_t address);

uint32_t hart_access_delay(
    uint32_t hart_id,
    uint64_t address
);
    // Mark existing copies in other HARTs as Shared.
void mark_other_harts_shared(
    uint32_t requesting_hart_id,
    uint64_t address
);
bool invalidate_other_harts(
    uint32_t writing_hart_id,
    uint64_t address
);
// Check whether another HART has a valid copy of a block.
bool other_hart_has_copy(
    uint32_t requesting_hart_id,
    uint64_t address
);
// Flush a Modified line owned by another HART.
bool snoop_modified_line(
    uint32_t requesting_hart_id,
    uint64_t address
);
    // Search L1, L2, and L3 for an address.
    int find_cached_level(uint64_t address);

    // Insert a complete block into a cache level.
    bool insert_into_level(
        int level,
        uint64_t address,
        const std::vector<uint8_t>& block_data
    );
    // Read one byte from an existing cache block.
    // Returns false if the level or address is not cached.
    bool read_cached_byte(
        int level,
        uint64_t address,
        uint8_t& value
    );
    bool read_byte(
        uint64_t address,
        uint8_t& value
    );
    bool write_byte(
        uint64_t address,
        uint8_t value
    );
    // Read a byte using a specific HART's L1 cache.
bool read_byte_for_hart(
    uint32_t hart_id,
    uint64_t address,
    uint8_t& value
);

// Write a byte using a specific HART's L1 cache.
bool write_byte_for_hart(
    uint32_t hart_id,
    uint64_t address,
    uint8_t value
);

    // Load a complete cache block from RAM.
    bool load_block_from_ram(
        int level,
        uint64_t address
    );

private:
    Ram& ram_;
    CacheConfig l1_config_;
    CacheConfig l2_config_;
    CoherencyProtocol coherency_;
    std::mutex coherence_mutex_;
    // Directory entry for one physical cache block.
struct DirectoryEntry {
    std::unordered_set<uint32_t> sharers;
    bool has_modified_owner = false;
    uint32_t modified_owner = 0;
};

// Maps a physical cache block address to its directory entry.
std::unordered_map<uint64_t, DirectoryEntry> directory_;
uint64_t directory_block_address(uint64_t address) const;
// Record a HART as a sharer of a physical cache block.
void directory_add_sharer(
    uint32_t hart_id,
    uint64_t address
);
// Remove a HART from a physical cache block's directory entry.
void directory_remove_sharer(
    uint32_t hart_id,
    uint64_t address
);
// Record which HART has exclusive Modified ownership.
void directory_set_modified_owner(
    uint32_t hart_id,
    uint64_t address
);
    // Number of enabled cache levels:
    // 0 = RAM only
    // 1 = L1
    // 2 = L1 + L2
    // 3 = L1 + L2 + L3
    int cache_levels_ = 3;
    WritePolicy l1_write_policy_;
    WritePolicy l2_write_policy_;
    WritePolicy l3_write_policy_;

    CacheLevel l1_;
    CacheLevel l2_;
    CacheLevel l3_;
    // Separate L1 cache storage for each HART.
// The existing l1_ remains for compatibility.
std::unordered_map<uint32_t, CacheLevel> hart_l1_caches_;
// Separate L2 cache storage for each HART.
std::unordered_map<uint32_t, CacheLevel> hart_l2_caches_;
// Preserve modified data before evicting a HART's L1 line.
bool write_back_hart_l1_victim(
    uint32_t hart_id,
    CacheLevel& cache,
    uint64_t address
);
bool write_back_hart_l1_line(
    uint32_t hart_id,
    CacheLevel& cache,
    uint64_t address,
    CacheLine& line
);
    bool promote_l2_to_l1(uint64_t address);
    bool promote_l3_to_l2(uint64_t address);
    bool load_hart_l2_block(
    uint32_t hart_id,
    uint64_t address
);
bool write_back_hart_l2_line(
    CacheLevel& cache,
    uint64_t address,
    CacheLine& line
);
bool propagate_hart_l1_to_l2(
    uint32_t hart_id,
    uint64_t block_start,
    const CacheLine& line
);
    bool write_back_l1_line(
        uint64_t address,
        CacheLine& line
    );
    // Transfer modified L1 data into the L2 cache.
    bool propagate_l1_to_l2(
        uint64_t block_start,
        const CacheLine& line
    );
    // Transfer modified L2 data into the L3 cache.
    bool propagate_l2_to_l3(
        uint64_t block_start,
        const CacheLine& line
    );
    // Write a dirty L2 cache line to the next memory level.
    bool write_back_l2_line(
        uint64_t address,
        CacheLine& line
    );
    // Write a dirty L3 cache line back to RAM.
    bool write_back_l3_line(
        uint64_t address,
        CacheLine& line
    );
};

