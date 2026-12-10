#include "cache_hierarchy.hpp"
#include <algorithm>

// Initialize L1, L2, and L3 caches.
CacheHierarchy::CacheHierarchy(
    const Config& config,
    Ram& ram
)
    : ram_(ram),
l1_config_(config.l1),
l2_config_(config.l2),
coherency_(config.coherency),
      cache_levels_(config.cache_levels),
      l1_write_policy_(config.l1.write_policy),
      l2_write_policy_(config.l2.write_policy),
      l3_write_policy_(config.l3.write_policy),
      l1_(config.l1),
      l2_(config.l2),
      l3_(config.l3)
{
}
// Return or create the L1 cache for a specific HART.
CacheLevel& CacheHierarchy::get_hart_l1(uint32_t hart_id) {
    auto it = hart_l1_caches_.find(hart_id);

    if (it == hart_l1_caches_.end()) {
        it = hart_l1_caches_
                 .try_emplace(hart_id, l1_config_)
                 .first;
    }

    return it->second;
}
// Return or create the L2 cache for a specific HART.
CacheLevel& CacheHierarchy::get_hart_l2(uint32_t hart_id) {
    auto it = hart_l2_caches_.find(hart_id);

    if (it == hart_l2_caches_.end()) {
        it = hart_l2_caches_
                 .try_emplace(hart_id, l2_config_)
                 .first;
    }

    return it->second;
}
bool CacheHierarchy::load_hart_l2_block(
    uint32_t hart_id,
    uint64_t address
) {
    if (cache_levels_ < 2) {
        return false;
    }

    CacheLevel& cache = get_hart_l2(hart_id);

    // Preserve an existing cached block.
    if (CacheLine* existing = cache.find_line(address)) {
        cache.record_access(*existing);
        return true;
    }

    const uint64_t block_size = cache.block_size();

    const uint64_t block_start =
        (address / block_size) * block_size;

    if (!ram_.in_bounds(block_start, block_size)) {
        return false;
    }

    // Preserve modified data before replacing an L2 block.
CacheLine* victim = cache.select_victim(address);

if (victim == nullptr) {
    return false;
}

if (victim->valid && victim->dirty) {
    if (!write_back_hart_l2_line(
            cache, address, *victim)) {
        return false;
    }
}

    std::vector<uint8_t> block_data(block_size);

    for (uint64_t i = 0; i < block_size; ++i) {
        const uint64_t current_address = block_start + i;

        uint8_t value = 0;

       // Retrieve data through shared L3 when enabled.
if (cache_levels_ >= 3) {
    const uint64_t l3_block_size = l3_.block_size();

    const uint64_t l3_block_start =
        (current_address / l3_block_size) *
        l3_block_size;

    // Only allocate complete L3 blocks within RAM.
    if (ram_.in_bounds(
            l3_block_start, l3_block_size)) {

        if (!read_cached_byte(
                3, current_address, value)) {

            // Populate shared L3 on a cache miss.
            if (!load_block_from_ram(
                    3, current_address)) {
                return false;
            }

            if (!read_cached_byte(
                    3, current_address, value)) {
                return false;
            }
        }

        block_data[i] = value;
    } else {
        // Bypass L3 for incomplete boundary blocks.
        block_data[i] =
            ram_.read_byte(current_address);
    }
} else {
    block_data[i] =
        ram_.read_byte(current_address);
}
    }

    return cache.insert_block(block_start, block_data);
}
bool CacheHierarchy::flush_and_invalidate_hart(
    uint32_t hart_id
) {
    // Nothing to flush when caching is disabled.
    if (cache_levels_ == 0) {
        return true;
    }

    // Flush and invalidate private L1 first.
    auto it = hart_l1_caches_.find(hart_id);

    if (it != hart_l1_caches_.end()) {
        CacheLevel& cache = it->second;

        for (uint64_t index = 0;
             index < cache.set_count();
             ++index) {

            const uint64_t set_address =
                index * cache.block_size();

            CacheSet& set = cache.set_for(set_address);

            for (CacheLine& line : set.lines) {
                if (!line.valid) {
                    continue;
                }

                const uint64_t block_start =
                    cache.block_address(set_address, line);

                if (!write_back_hart_l1_line(
                        hart_id, cache, block_start, line)) {
                    return false;
                }

                directory_remove_sharer(
                    hart_id, block_start
                );

                line.valid = false;
                line.dirty = false;

                std::fill(
                    line.dirty_bytes.begin(),
                    line.dirty_bytes.end(),
                    0
                );

                line.mesi = MesiState::Invalid;
            }
        }
    }

    // Flush and invalidate private L2 after L1.
    if (cache_levels_ >= 2) {
        auto l2_it = hart_l2_caches_.find(hart_id);

        if (l2_it != hart_l2_caches_.end()) {
            CacheLevel& cache = l2_it->second;

            for (uint64_t index = 0;
                 index < cache.set_count();
                 ++index) {

                const uint64_t set_address =
                    index * cache.block_size();

                CacheSet& set = cache.set_for(set_address);

                for (CacheLine& line : set.lines) {
                    if (!line.valid) {
                        continue;
                    }

                    const uint64_t block_start =
                        cache.block_address(
                            set_address, line
                        );

                    if (!write_back_hart_l2_line(
                            cache, block_start, line)) {
                        return false;
                    }

                    line.valid = false;
                    line.dirty = false;

                    std::fill(
                        line.dirty_bytes.begin(),
                        line.dirty_bytes.end(),
                        0
                    );

                    line.mesi = MesiState::Invalid;
                }
            }
        }
    }

    return true;
}
// Downgrade clean copies in other HARTs from Exclusive to Shared.
void CacheHierarchy::mark_other_harts_shared(
    uint32_t requesting_hart_id,
    uint64_t address
) {
    for (auto& entry : hart_l1_caches_) {
        if (entry.first == requesting_hart_id) {
            continue;
        }

        CacheLine* line = entry.second.find_line(address);

        if (line != nullptr &&
            line->valid &&
            line->mesi == MesiState::Exclusive) {
            line->mesi = MesiState::Shared;
        }
    }

    // Also check other HARTs' private L2 caches.
    if (cache_levels_ >= 2) {
        for (auto& entry : hart_l2_caches_) {
            if (entry.first == requesting_hart_id) {
                continue;
            }

            CacheLine* line =
                entry.second.find_line(address);

            if (line != nullptr &&
                line->valid &&
                line->mesi == MesiState::Exclusive) {
                line->mesi = MesiState::Shared;
            }
        }
    }
}
bool CacheHierarchy::other_hart_has_copy(
    uint32_t requesting_hart_id,
    uint64_t address
) {
    for (auto& entry : hart_l1_caches_) {
        if (entry.first == requesting_hart_id) {
            continue;
        }

        CacheLine* line = entry.second.find_line(address);

        if (line != nullptr &&
            line->valid &&
            line->mesi != MesiState::Invalid) {
            return true;
        }
    }

    // Check whether another HART holds an L2 copy.
    if (cache_levels_ >= 2) {
        for (auto& entry : hart_l2_caches_) {
            if (entry.first == requesting_hart_id) {
                continue;
            }

            CacheLine* line =
                entry.second.find_line(address);

            if (line != nullptr &&
                line->valid &&
                line->mesi != MesiState::Invalid) {
                return true;
            }
        }
    }

    return false;
}
// Handle another HART's Modified cache line before a read.
bool CacheHierarchy::snoop_modified_line(
    uint32_t requesting_hart_id,
    uint64_t address
) {
    // Determine the overlapping coherence region.
    uint64_t region_size = l1_.block_size();

    if (cache_levels_ >= 2) {
        region_size = std::max(
            l1_.block_size(),
            l2_.block_size()
        );
    }

    const uint64_t region_start =
        (address / region_size) * region_size;

    const uint64_t region_end =
        region_start + region_size;

    // Synchronize modified bytes with RAM and shared caches.
    auto synchronize_line = [&](CacheLevel& cache,
                                uint64_t block_address,
                                CacheLine& line) -> bool {

        const uint64_t block_start =
            cache.block_address(block_address, line);

        if (!ram_.in_bounds(block_start, cache.block_size())) {
            return false;
        }

        const bool has_dirty_bytes = std::any_of(
            line.dirty_bytes.begin(),
            line.dirty_bytes.end(),
            [](uint8_t byte) { return byte != 0; }
        );

        if (line.dirty) {
            for (uint64_t i = 0; i < cache.block_size(); ++i) {
                if (has_dirty_bytes &&
                    line.dirty_bytes[i] == 0) {
                    continue;
                }

                const uint64_t current_address =
                    block_start + i;

                const uint8_t current_value =
                    line.data[i];

                ram_.write_byte(
                    current_address,
                    current_value
                );

                // Synchronize existing shared L2 data.
                if (cache_levels_ >= 2) {
                    CacheLine* l2_line =
                        l2_.find_line(current_address);

                    if (l2_line != nullptr) {
                        l2_line->data[
                            current_address % l2_.block_size()
                        ] = current_value;
                    }
                }
                // Synchronize existing private L2 copies.
if (cache_levels_ >= 2) {
    for (auto& entry : hart_l2_caches_) {
        CacheLevel& private_l2 = entry.second;

        CacheLine* private_line =
            private_l2.find_line(current_address);

        if (private_line == nullptr ||
            !private_line->valid ||
            private_line->mesi == MesiState::Invalid) {
            continue;
        }

        const uint64_t offset =
            current_address % private_l2.block_size();

        if (private_line->dirty &&
            private_line->dirty_bytes[offset] != 0) {
            continue;
        }

        private_line->data[offset] = current_value;
    }
}

                // Synchronize existing shared L3 data.
                if (cache_levels_ >= 3) {
                    CacheLine* l3_line =
                        l3_.find_line(current_address);

                    if (l3_line != nullptr) {
                        l3_line->data[
                            current_address % l3_.block_size()
                        ] = current_value;
                    }
                }
            }
        }

        line.dirty = false;

        std::fill(
            line.dirty_bytes.begin(),
            line.dirty_bytes.end(),
            0
        );

        line.mesi = MesiState::Shared;

        return true;
    };

    // Check private L2 first because L1 may contain newer data.
    if (cache_levels_ >= 2) {
        for (auto& entry : hart_l2_caches_) {
            if (entry.first == requesting_hart_id) {
                continue;
            }

            CacheLevel& cache = entry.second;

            for (uint64_t current = region_start;
                 current < region_end;
                 current += cache.block_size()) {

                CacheLine* line = cache.find_line(current);

                if (line == nullptr ||
                    !line->valid ||
                    line->mesi == MesiState::Invalid) {
                    continue;
                }

                if (line->dirty ||
                    line->mesi == MesiState::Modified ||
                    line->mesi == MesiState::Exclusive) {

                    if (!synchronize_line(
                            cache, current, *line)) {
                        return false;
                    }
                }
            }
        }
    }

    // Check all overlapping private L1 blocks.
    for (auto& entry : hart_l1_caches_) {
        if (entry.first == requesting_hart_id) {
            continue;
        }

        CacheLevel& cache = entry.second;

        for (uint64_t current = region_start;
             current < region_end;
             current += cache.block_size()) {

            CacheLine* line = cache.find_line(current);

            if (line == nullptr ||
                !line->valid ||
                line->mesi == MesiState::Invalid) {
                continue;
            }

            if (line->dirty ||
                line->mesi == MesiState::Modified) {

                if (!synchronize_line(
                        cache, current, *line)) {
                    return false;
                }

                // Clear the previous Modified owner.
                if (coherency_ == CoherencyProtocol::Dir) {
                    auto directory_it = directory_.find(
                        directory_block_address(current)
                    );

                    if (directory_it != directory_.end()) {
                        directory_it->second.has_modified_owner =
                            false;
                    }
                }
            }
        }
    }

    return true;
}
// Invalidate other HARTs' copies when one HART writes.

bool CacheHierarchy::invalidate_other_harts(
    uint32_t writing_hart_id,
    uint64_t address
) {
    // Determine the largest enabled private cache block.
    uint64_t region_size = l1_.block_size();

    if (cache_levels_ >= 2) {
        region_size = std::max(
            l1_.block_size(),
            l2_.block_size()
        );
    }

    // Calculate the overlapping coherence region.
    const uint64_t region_start =
        (address / region_size) * region_size;

    const uint64_t region_end =
        region_start + region_size;

    // First preserve and invalidate private L1 copies.
    for (auto& entry : hart_l1_caches_) {
        if (entry.first == writing_hart_id) {
            continue;
        }

        CacheLevel& cache = entry.second;

        for (uint64_t current_address = region_start;
             current_address < region_end;
             current_address += cache.block_size()) {

            CacheLine* line =
                cache.find_line(current_address);

            if (line == nullptr ||
                !line->valid ||
                line->mesi == MesiState::Invalid) {
                continue;
            }

            // Preserve dirty L1 data.
            if (!write_back_hart_l1_line(
                    entry.first,
                    cache,
                    current_address,
                    *line)) {
                return false;
            }

            line->valid = false;
            line->dirty = false;
            line->mesi = MesiState::Invalid;

            std::fill(
                line->dirty_bytes.begin(),
                line->dirty_bytes.end(),
                0
            );

            directory_remove_sharer(
                entry.first,
                current_address
            );
        }
    }

    // Next preserve and invalidate private L2 copies.
    if (cache_levels_ >= 2) {
        for (auto& entry : hart_l2_caches_) {
            if (entry.first == writing_hart_id) {
                continue;
            }

            CacheLevel& cache = entry.second;

            for (uint64_t current_address = region_start;
                 current_address < region_end;
                 current_address += cache.block_size()) {

                CacheLine* line =
                    cache.find_line(current_address);

                if (line == nullptr ||
                    !line->valid ||
                    line->mesi == MesiState::Invalid) {
                    continue;
                }

                // Preserve dirty L2 data.
                if (!write_back_hart_l2_line(
                        cache,
                        current_address,
                        *line)) {
                    return false;
                }

                line->valid = false;
                line->dirty = false;
                line->mesi = MesiState::Invalid;

                std::fill(
                    line->dirty_bytes.begin(),
                    line->dirty_bytes.end(),
                    0
                );
            }
        }
    }

    return true;
}
// Search only the configured cache levels.
int CacheHierarchy::find_cached_level(uint64_t address) {

    // -cL 0: no caches enabled.
    if (cache_levels_ == 0) {
        return 0;
    }

    // Check L1.
    if (cache_levels_ >= 1 &&
        l1_.find_line(address) != nullptr) {
        return 1;
    }

    // Check L2 only when enabled.
    if (cache_levels_ >= 2 &&
        l2_.find_line(address) != nullptr) {
        return 2;
    }

    // Check L3 only when enabled.
    if (cache_levels_ >= 3 &&
        l3_.find_line(address) != nullptr) {
        return 3;
    }

    // Cache miss.
    return 0;
}

// Insert a complete block into the selected cache level.
bool CacheHierarchy::insert_into_level(
    int level,
    uint64_t address,
    const std::vector<uint8_t>& block_data
) {
    switch (level) {
        case 1: {
            // Check whether this block is already cached.
            CacheLine* existing = l1_.find_line(address);
            
            // If the block is not cached, inspect the replacement victim.
            if (existing == nullptr) {
                CacheLine* victim = l1_.select_victim(address);
                
                if (victim != nullptr &&
                victim->valid &&
                victim->dirty) {
                    // Save the dirty block before replacing it.
                    if (!write_back_l1_line(address, *victim)) {
                        return false;
                    }
                }
            }
            return l1_.insert_block(address, block_data);
        }
        
        case 2: {
            // Check whether the block is already in L2.
            CacheLine* existing = l2_.find_line(address);
            
            // If not, inspect the replacement victim.
            if (existing == nullptr) {
                CacheLine* victim = l2_.select_victim(address);
                
                if (victim != nullptr &&
                victim->valid &&
                victim->dirty) {
                    // Write back the dirty L2 block before eviction.
                    if (!write_back_l2_line(address, *victim)) {
                        return false;
                    }
                }
            }
            
            // Insert the new block into L2.
            return l2_.insert_block(address, block_data);
        }
        case 3: {
            // Check whether the block already exists in L3.
            CacheLine* existing = l3_.find_line(address);
            
            // If not, inspect the replacement victim.
            if (existing == nullptr) {
                CacheLine* victim = l3_.select_victim(address);
                
                if (victim != nullptr &&
                victim->valid &&
                victim->dirty) {
                    // Write back the dirty L3 block before eviction.
                    if (!write_back_l3_line(address, *victim)) {
                        return false;
                    }
                }
            }
            
            // Insert the new block into L3.
            return l3_.insert_block(address, block_data);
        }

        default:
            return false;
    }
}

bool CacheHierarchy::load_block_from_ram(
    int level,
    uint64_t address
) {
    CacheLevel* cache = nullptr;

    switch (level) {
        case 1:
            cache = &l1_;
            break;

        case 2:
            cache = &l2_;
            break;

        case 3:
            cache = &l3_;
            break;

        default:
            return false;
    }
    // If the block is already cached, keep its existing data.
    if (CacheLine* existing = cache->find_line(address)) {
        cache->record_access(*existing);
        return true;
    }

    // Determine the block size for this cache level.
    const uint64_t block_size = cache->block_size();

    // Align the requested address to the start of its block.
    const uint64_t block_start =
        (address / block_size) * block_size;

    // Ensure the entire block fits inside RAM.
    if (!ram_.in_bounds(block_start, block_size)) {
        return false;
    }

    // Copy the complete block from RAM.
    std::vector<uint8_t> block_data(block_size);

    for (uint64_t i = 0; i < block_size; ++i) {
        block_data[i] = ram_.read_byte(block_start + i);
    }

    // Insert the block into the selected cache level.
    return insert_into_level(level, block_start, block_data);
}
bool CacheHierarchy::read_cached_byte(
    int level,
    uint64_t address,
    uint8_t& value
) {
    CacheLevel* cache = nullptr;

    switch (level) {
        case 1:
            cache = &l1_;
            break;

        case 2:
            cache = &l2_;
            break;

        case 3:
            cache = &l3_;
            break;

        default:
            return false;
    }

    CacheLine* line = cache->find_line(address);

    if (line == nullptr) {
        return false;
    }

    const uint64_t offset = address % cache->block_size();

    value = line->data[offset];

    cache->record_access(*line);

    return true;
}
bool CacheHierarchy::read_byte(
    uint64_t address,
    uint8_t& value
) {
    // Reject invalid physical addresses.
    if (!ram_.in_bounds(address, 1)) {
        return false;
    }

    if (cache_levels_ == 0) {
    value = ram_.read_byte(address);
    return true;
    }

    // Check L1.
    if (read_cached_byte(1, address, value)) {
        return true;
    }

    // Check L2 only when enabled.
    if (cache_levels_ >= 2 &&
        read_cached_byte(2, address, value)) {

        promote_l2_to_l1(address);
        return true;
    }

    // Check L3 only when enabled.
    if (cache_levels_ >= 3 &&
        read_cached_byte(3, address, value)) {

        if (promote_l3_to_l2(address)) {
            promote_l2_to_l1(address);
        }

        return true;
    }

    // Cache miss: load the block into L1.
    if (!load_block_from_ram(1, address)) {
        return false;
    }

    return read_cached_byte(1, address, value);
}
bool CacheHierarchy::is_hart_l1_hit(
    uint32_t hart_id,
    uint64_t address
) {
    // With caching disabled, accesses go directly to RAM.
    // Treat them as immediately available in this latency model.
    if (cache_levels_ == 0) {
        return true;
    }

    // Find the requesting HART's L1 cache.
    CacheLevel& hart_l1 = get_hart_l1(hart_id);

    // Look for the requested address.
    CacheLine* line = hart_l1.find_line(address);

    return line != nullptr &&
           line->valid &&
           line->mesi != MesiState::Invalid;
}
uint32_t CacheHierarchy::hart_access_delay(
    uint32_t hart_id,
    uint64_t address
) {
    // No additional delay when caching is disabled.
    if (cache_levels_ == 0) {
        return 0;
    }

    // Check the requesting HART's private L1.
    if (is_hart_l1_hit(hart_id, address)) {
        return 0;
    }

    // Check the requesting HART's private L2.
    if (cache_levels_ >= 2) {
        auto it = hart_l2_caches_.find(hart_id);

        if (it != hart_l2_caches_.end()) {
            CacheLine* line =
                it->second.find_line(address);

            if (line != nullptr &&
                line->valid &&
                line->mesi != MesiState::Invalid) {
                return 2;
            }
        }
    }

    // Check shared L3.
    if (cache_levels_ >= 3) {
        CacheLine* line = l3_.find_line(address);

        if (line != nullptr &&
            line->valid &&
            line->mesi != MesiState::Invalid) {
            return 4;
        }
    }

    // All enabled cache levels missed.
    return 2u * static_cast<uint32_t>(cache_levels_);
}
// Read a byte through the requesting HART's L1 cache.
bool CacheHierarchy::read_byte_for_hart(
    uint32_t hart_id,
    uint64_t address,
    uint8_t& value
) {
    if (!ram_.in_bounds(address, 1)) {
        return false;
    }

    // No caching when -cL 0 is selected.
    if (cache_levels_ == 0) {
        value = ram_.read_byte(address);
        return true;
    }

    CacheLevel& hart_l1 = get_hart_l1(hart_id);

    // Check this HART's L1 cache first.
    CacheLine* line = hart_l1.find_line(address);

    if (line != nullptr &&
        line->valid &&
        line->mesi != MesiState::Invalid) {

        const uint64_t offset =
            address % hart_l1.block_size();

        value = line->data[offset];
        hart_l1.record_access(*line);

        return true;
    }

// Only snoop other HARTs when coherence is enabled.
if (coherency_ != CoherencyProtocol::None) {
    if (!snoop_modified_line(hart_id, address)) {
        return false;
    }
}

// Retrieve the latest byte from RAM after snooping.
// The shared cache hierarchy may still contain stale data.
value = ram_.read_byte(address);
// Find the beginning of the HART's L1 cache block.
const uint64_t block_size = hart_l1.block_size();
const uint64_t block_start =
    (address / block_size) * block_size;

// Only cache complete blocks within physical RAM.
if (!ram_.in_bounds(block_start, block_size)) {
    return true;
}
// Identify the block that may be replaced.
CacheLine* eviction_candidate = hart_l1.select_victim(address);

bool has_evicted_block =
    eviction_candidate != nullptr &&
    eviction_candidate->valid &&
    eviction_candidate->mesi != MesiState::Invalid;

uint64_t evicted_block_address = 0;

if (has_evicted_block) {
    evicted_block_address =
        hart_l1.block_address(address, *eviction_candidate);
}
// Preserve dirty data if a cache line must be evicted.
if (!write_back_hart_l1_victim(
        hart_id, hart_l1, address)) {
    return false;
}

        // Retrieve the complete L1 block.
    std::vector<uint8_t> block_data(block_size);

    for (uint64_t i = 0; i < block_size; ++i) {
        const uint64_t current_address = block_start + i;

        if (cache_levels_ >= 2) {
            CacheLevel& hart_l2 = get_hart_l2(hart_id);
            // Check whether the complete L2 block fits in RAM.
const uint64_t l2_block_size = hart_l2.block_size();

const uint64_t l2_block_start =
    (current_address / l2_block_size) *
    l2_block_size;

if (!ram_.in_bounds(l2_block_start, l2_block_size)) {

    // Prefer existing shared L3 data over RAM.
    uint8_t lower_value = 0;

    if (cache_levels_ >= 3 &&
        read_cached_byte(3, current_address, lower_value)) {

        block_data[i] = lower_value;
    } else {
        block_data[i] = ram_.read_byte(current_address);
    }

    continue;
}

            if (!load_hart_l2_block(
                    hart_id, current_address)) {
                return false;
            }

            CacheLine* l2_line =
                hart_l2.find_line(current_address);

            if (l2_line == nullptr) {
                return false;
            }

            const uint64_t offset =
                current_address % hart_l2.block_size();

            block_data[i] = l2_line->data[offset];

            hart_l2.record_access(*l2_line);
        } else {
            block_data[i] =
                ram_.read_byte(current_address);
        }
    }
    // Return the requested byte from the newly loaded block.
    value = block_data[address - block_start];

// Insert the block into this HART's L1 cache.
if (!hart_l1.insert_block(block_start, block_data)) {
    return false;
}
// Remove the old block from the directory after replacement.
if (coherency_ == CoherencyProtocol::Dir &&
    has_evicted_block &&
    evicted_block_address != block_start) {

    directory_remove_sharer(hart_id, evicted_block_address);
}
// Record this HART as a sharer when directory coherence is enabled.
directory_add_sharer(hart_id, address);

// Only coordinate MESI sharing when coherence is enabled.
CacheLine* new_line = hart_l1.find_line(address);

if (coherency_ != CoherencyProtocol::None &&
    new_line != nullptr &&
    other_hart_has_copy(hart_id, address)) {

    new_line->mesi = MesiState::Shared;

    // Update the requesting HART's private L2 state.
    if (cache_levels_ >= 2) {
        CacheLevel& hart_l2 = get_hart_l2(hart_id);

        CacheLine* l2_line =
            hart_l2.find_line(address);

        if (l2_line != nullptr &&
            l2_line->valid &&
            l2_line->mesi == MesiState::Exclusive &&
            !l2_line->dirty) {

            l2_line->mesi = MesiState::Shared;
        }
    }

    mark_other_harts_shared(hart_id, address);
}

return true;
}
// Write a byte through a specific HART's L1 cache.
bool CacheHierarchy::write_byte_for_hart(
    uint32_t hart_id,
    uint64_t address,
    uint8_t value
) {
    if (!ram_.in_bounds(address, 1)) {
        return false;
    }

    // No cache is used when -cL 0 is selected.
    if (cache_levels_ == 0) {
        ram_.write_byte(address, value);
        return true;
    }

    // Ensure the requesting HART has the cache block.
    uint8_t old_value = 0;
    if (!read_byte_for_hart(hart_id, address, old_value)) {
        return false;
    }

    CacheLevel& hart_l1 = get_hart_l1(hart_id);
    // Bypass L1 when its complete block cannot fit in RAM.
const uint64_t l1_block_size = hart_l1.block_size();

const uint64_t l1_block_start =
    (address / l1_block_size) * l1_block_size;

if (!ram_.in_bounds(l1_block_start, l1_block_size)) {

    if (coherency_ != CoherencyProtocol::None) {
        if (!invalidate_other_harts(hart_id, address)) {
            return false;
        }
    }

    ram_.write_byte(address, value);

    // Synchronize existing private L2 data.
    if (cache_levels_ >= 2) {
        CacheLevel& hart_l2 = get_hart_l2(hart_id);
        CacheLine* l2_line = hart_l2.find_line(address);

        if (l2_line != nullptr &&
            l2_line->valid &&
            l2_line->mesi != MesiState::Invalid) {
            l2_line->data[address % hart_l2.block_size()] = value;
        }

        CacheLine* shared_l2_line = l2_.find_line(address);

        if (shared_l2_line != nullptr) {
            shared_l2_line->data[address % l2_.block_size()] = value;
        }
    }

    // Synchronize existing shared L3 data.
    if (cache_levels_ >= 3) {
        CacheLine* l3_line = l3_.find_line(address);

        if (l3_line != nullptr) {
            l3_line->data[address % l3_.block_size()] = value;
        }
    }

    return true;
}
    CacheLine* line = hart_l1.find_line(address);

    if (line == nullptr) {
        return false;
    }
    

// Invalidate other HARTs only when coherence is enabled.
if (coherency_ != CoherencyProtocol::None) {
    if (!invalidate_other_harts(hart_id, address)) {
        return false;
    }
}

    // Update this HART's cache line.
    const uint64_t offset = address % hart_l1.block_size();
    line->data[offset] = value;

    if (l1_write_policy_ == WritePolicy::WriteBack) {
    line->dirty = true;
    line->dirty_bytes[offset] = 1;
} else {
    // Write-through updates physical memory immediately.
    ram_.write_byte(address, value);
    // Synchronize the writing HART's private L2.
if (cache_levels_ >= 2) {
    auto it = hart_l2_caches_.find(hart_id);

    if (it != hart_l2_caches_.end()) {
        CacheLevel& private_l2 = it->second;

        CacheLine* private_line =
            private_l2.find_line(address);

        if (private_line != nullptr &&
            private_line->valid &&
            private_line->mesi != MesiState::Invalid) {

            const uint64_t private_offset =
                address % private_l2.block_size();

            private_line->data[private_offset] = value;
        }
    }
}
    // Synchronize existing shared L2 data.
if (cache_levels_ >= 2) {
    CacheLine* l2_line = l2_.find_line(address);

    if (l2_line != nullptr) {
        const uint64_t l2_offset =
            address % l2_.block_size();

        l2_line->data[l2_offset] = value;
    }
}

// Synchronize existing shared L3 data.
if (cache_levels_ >= 3) {
    CacheLine* l3_line = l3_.find_line(address);

    if (l3_line != nullptr) {
        const uint64_t l3_offset =
            address % l3_.block_size();

        l3_line->data[l3_offset] = value;
    }
}
    line->dirty = false;
std::fill(
    line->dirty_bytes.begin(),
    line->dirty_bytes.end(),
    0
);
}

    // The writing HART now owns the modified cache block.
    line->mesi = MesiState::Modified;
    directory_set_modified_owner(hart_id, address);
    hart_l1.record_access(*line);

    return true;
}
bool CacheHierarchy::write_back_hart_l1_victim(
    uint32_t hart_id,
    CacheLevel& cache,
    uint64_t address
) {
    CacheLine* victim = cache.select_victim(address);

    if (victim == nullptr) {
        return false;
    }

    return write_back_hart_l1_line(
        hart_id, cache, address, *victim
    );
}

bool CacheHierarchy::write_back_hart_l1_line(
    uint32_t hart_id,
    CacheLevel& cache,
    uint64_t address,
    CacheLine& line
) {
    CacheLine* victim = &line;

    // Nothing to write back for an unused or clean line.
    if (!victim->valid || !victim->dirty) {
        return true;
    }

    const uint64_t block_start =
        cache.block_address(address, *victim);

    const uint64_t block_size = cache.block_size();

    if (!ram_.in_bounds(block_start, block_size)) {
        return false;
    }
    const bool has_dirty_bytes = std::any_of(
    victim->dirty_bytes.begin(),
    victim->dirty_bytes.end(),
    [](uint8_t byte) { return byte != 0; }
);

    // If only L1 is enabled, write directly to RAM.
    if (cache_levels_ == 1) {
        for (uint64_t i = 0; i < block_size; ++i) {
    if (has_dirty_bytes && victim->dirty_bytes[i] == 0) {
        continue;
    }

    ram_.write_byte(
        block_start + i,
        victim->data[i]
    );
}

        victim->dirty = false;
        std::fill(
    victim->dirty_bytes.begin(),
    victim->dirty_bytes.end(),
    0
);
        return true;
    }

        // Forward modified L1 data to this HART's private L2.
    if (!propagate_hart_l1_to_l2(
            hart_id, block_start, *victim)) {
        return false;
    }

    victim->dirty = false;

    std::fill(
        victim->dirty_bytes.begin(),
        victim->dirty_bytes.end(),
        0
    );

    return true;
}
bool CacheHierarchy::promote_l2_to_l1(uint64_t address) {
    const uint64_t block_size = l1_.block_size();

    // Find the beginning of the L1 block.
    const uint64_t block_start =
        (address / block_size) * block_size;

    // Copy the complete L1 block from L2.
    std::vector<uint8_t> block_data(block_size);

    for (uint64_t i = 0; i < block_size; ++i) {
        uint8_t value = 0;

        if (!read_cached_byte(2, block_start + i, value)) {
            return false;
        }

        block_data[i] = value;
    }

    // Insert the copied block into L1.
    return insert_into_level(1, block_start, block_data);
}
bool CacheHierarchy::promote_l3_to_l2(uint64_t address) {
    const uint64_t block_size = l2_.block_size();

    // Find the beginning of the L2 block.
    const uint64_t block_start =
        (address / block_size) * block_size;

    // Prepare a complete L2-sized block.
    std::vector<uint8_t> block_data(block_size);

    // Copy the bytes from L3 into the new L2 block.
    for (uint64_t i = 0; i < block_size; ++i) {
        uint8_t value = 0;

        if (!read_cached_byte(3, block_start + i, value)) {
            return false;
        }

        block_data[i] = value;
    }

    // Insert the complete block into L2.
    return insert_into_level(2, block_start, block_data);
}
// Write-through: update RAM and all existing cached copies.
bool CacheHierarchy::write_byte(
    uint64_t address,
    uint8_t value
) {
    // Check physical RAM bounds.
    if (!ram_.in_bounds(address, 1)) {
        return false;
    }
    // -cL 0: bypass all caches and write directly to RAM.
    if (cache_levels_ == 0) {
        ram_.write_byte(address, value);
        return true;
    }
    // Delay RAM updates when a cached copy uses write-back.
    bool delay_ram_write = false;
    
    if (cache_levels_ >= 1 &&
    l1_.find_line(address) != nullptr &&
    l1_write_policy_ == WritePolicy::WriteBack) {
        delay_ram_write = true;
    }
    
    if (cache_levels_ >= 2 &&
    l2_.find_line(address) != nullptr &&
    l2_write_policy_ == WritePolicy::WriteBack) {
        delay_ram_write = true;
    }
    
    if (cache_levels_ >= 3 &&
    l3_.find_line(address) != nullptr &&
    l3_write_policy_ == WritePolicy::WriteBack) {
        delay_ram_write = true;
    }
    
    if (!delay_ram_write) {
        ram_.write_byte(address, value);
    }
    // Update existing copies only in enabled cache levels.
    int level = 0;
    
    for (CacheLevel* cache : {&l1_, &l2_, &l3_}) {
        ++level;
        // Skip disabled cache levels.
    if (level > cache_levels_) {
        continue;
    }

    CacheLine* line = cache->find_line(address);

        if (line != nullptr) {
            const uint64_t offset =
                address % cache->block_size();

                line->data[offset] = value;
                
                // Determine the write policy for this cache level.
                WritePolicy policy = WritePolicy::WriteThrough;
                if (cache == &l1_) {
                    policy = l1_write_policy_;
                } else if (cache == &l2_) {
                    policy = l2_write_policy_;
                } else if (cache == &l3_) {
                    policy = l3_write_policy_;
                }
                
                // Mark write-back lines dirty.
if (policy == WritePolicy::WriteBack) {
    line->dirty = true;
    line->dirty_bytes[offset] = 1;
    line->mesi = MesiState::Modified;
} else {
                    // Preserve an existing dirty state until data is flushed.
                    if (!line->dirty) {
                        line->mesi = MesiState::Exclusive;
                    }
                }
                cache->record_access(*line);
        }
    }

    return true;
}
// Write a dirty L1 cache block back to physical RAM.
bool CacheHierarchy::write_back_l1_line(
    uint64_t address,
    CacheLine& line
) {
    // Clean lines do not need to be written back.
    if (!line.dirty) {
        return true;
    }

    // Recover the original physical block address.
    const uint64_t block_start =
        l1_.block_address(address, line);

    const uint64_t block_size = l1_.block_size();

    // Check that the complete block fits in RAM.
    if (!ram_.in_bounds(block_start, block_size)) {
        return false;
    }
    const bool has_dirty_bytes = std::any_of(
    line.dirty_bytes.begin(),
    line.dirty_bytes.end(),
    [](uint8_t byte) { return byte != 0; }
);
    // -cL 1: L2 and L3 are disabled.
    // Write dirty L1 data directly to RAM.
    if (cache_levels_ == 1) {
        for (uint64_t i = 0; i < block_size; ++i) {
    if (has_dirty_bytes && line.dirty_bytes[i] == 0) {
        continue;
    }

    ram_.write_byte(block_start + i, line.data[i]);
}
        line.dirty = false;
        std::fill(
    line.dirty_bytes.begin(),
    line.dirty_bytes.end(),
    0
);
        return true;
    }

    // Propagate the modified L1 block into L2.
    if (!propagate_l1_to_l2(block_start, line)) {
        return false;
    }
    // -cL 2: L3 is disabled.
    // If L2 is write-through, forward the modified L1 data to RAM.
    if (cache_levels_ == 2 &&
    l2_write_policy_ == WritePolicy::WriteThrough) {
        for (uint64_t i = 0; i < block_size; ++i) {
    if (has_dirty_bytes && line.dirty_bytes[i] == 0) {
        continue;
    }

    ram_.write_byte(block_start + i, line.data[i]);
}
        line.dirty = false;
        std::fill(
    line.dirty_bytes.begin(),
    line.dirty_bytes.end(),
    0
);
        return true;
    }
    // L2 write-through forwards modified data to L3.
    if (l2_write_policy_ == WritePolicy::WriteThrough) {
        CacheLine* l2_line = l2_.find_line(block_start);
        if (l2_line == nullptr) {
            return false;
        }

        // Forward modified bytes using the aligned L2 address.
const uint64_t l2_block_start =
    l2_.block_address(block_start, *l2_line);

if (!propagate_l2_to_l3(l2_block_start, *l2_line)) {
    return false;
}
// Clear the temporary write-through mask.
std::fill(
    l2_line->dirty_bytes.begin(),
    l2_line->dirty_bytes.end(),
    0
);
        // Only update RAM immediately when L3 is write-through.
        if (l3_write_policy_ == WritePolicy::WriteThrough) {
            for (uint64_t i = 0; i < block_size; ++i) {
                if (has_dirty_bytes && line.dirty_bytes[i] == 0) {
                    continue;
                }
            
                ram_.write_byte(block_start + i, line.data[i]);
            }
        }
    }
    
    // The L1 block can now be evicted.
    line.dirty = false;
    std::fill(
    line.dirty_bytes.begin(),
    line.dirty_bytes.end(),
    0
);
    return true;
}
bool CacheHierarchy::write_back_hart_l2_line(
    CacheLevel& cache,
    uint64_t address,
    CacheLine& line
) {
    // Unused or clean lines require no write-back.
    if (!line.valid || !line.dirty) {
        return true;
    }

    const uint64_t block_start =
        cache.block_address(address, line);

    const uint64_t block_size = cache.block_size();

    if (!ram_.in_bounds(block_start, block_size)) {
        return false;
    }

  const bool has_dirty_bytes = std::any_of(
    line.dirty_bytes.begin(),
    line.dirty_bytes.end(),
    [](uint8_t byte) { return byte != 0; }
);

// Transfer dirty bytes to the next enabled level.
for (uint64_t i = 0; i < block_size; ++i) {
    if (has_dirty_bytes && line.dirty_bytes[i] == 0) {
        continue;
    }

    const uint64_t current_address = block_start + i;
    // Bypass L3 when its complete block cannot fit in RAM.
if (cache_levels_ >= 3) {
    const uint64_t l3_block_size = l3_.block_size();

    const uint64_t l3_block_start =
        (current_address / l3_block_size) *
        l3_block_size;

    if (!ram_.in_bounds(
            l3_block_start, l3_block_size)) {

        ram_.write_byte(current_address, line.data[i]);
        continue;
    }
}

        if (cache_levels_ >= 3) {
            CacheLine* l3_line =
                l3_.find_line(current_address);
            

            if (l3_line == nullptr) {
                if (!load_block_from_ram(3, current_address)) {
                    return false;
                }

                l3_line = l3_.find_line(current_address);

                if (l3_line == nullptr) {
                    return false;
                }
            }

            const uint64_t offset =
                current_address % l3_.block_size();

            l3_line->data[offset] = line.data[i];

            if (l3_write_policy_ == WritePolicy::WriteBack) {
    l3_line->dirty = true;
    l3_line->dirty_bytes[offset] = 1;
    l3_line->mesi = MesiState::Modified;
}

            l3_.record_access(*l3_line);
        }

        if (cache_levels_ == 2 ||
            l3_write_policy_ == WritePolicy::WriteThrough) {
            ram_.write_byte(current_address, line.data[i]);
        }
    }

    line.dirty = false;
    std::fill(
    line.dirty_bytes.begin(),
    line.dirty_bytes.end(),
    0
);
    return true;
}
bool CacheHierarchy::write_back_l2_line(
    uint64_t address,
    CacheLine& line
) {
    // Clean lines do not need to be written back.
    if (!line.dirty) {
        return true;
    }

    // Recover the original physical block address.
    const uint64_t block_start =
    l2_.block_address(address, line);
    const uint64_t block_size = l2_.block_size();

    // Check that the complete block fits in RAM.
    if (!ram_.in_bounds(block_start, block_size)) {
        return false;
    }
    const bool has_dirty_bytes = std::any_of(
    line.dirty_bytes.begin(),
    line.dirty_bytes.end(),
    [](uint8_t byte) { return byte != 0; }
);
    // -cL 2: L3 is disabled.
    // Write dirty L2 data directly to RAM.
    if (cache_levels_ == 2) {
        for (uint64_t i = 0; i < block_size; ++i) {
            if (has_dirty_bytes && line.dirty_bytes[i] == 0) {
                continue;
            }
        
            ram_.write_byte(block_start + i, line.data[i]);
        }
        line.dirty = false;
        std::fill(
    line.dirty_bytes.begin(),
    line.dirty_bytes.end(),
    0
);
        return true;
    }

    // Propagate the modified L2 block into L3.
    if (!propagate_l2_to_l3(block_start, line)) {
        return false;
    }
    
    // If L3 uses write-through, update RAM immediately.
    // This is temporary until full write-policy handling is complete.
    if (l3_write_policy_ == WritePolicy::WriteThrough) {
        for (uint64_t i = 0; i < block_size; ++i) {
    if (has_dirty_bytes && line.dirty_bytes[i] == 0) {
        continue;
    }

    ram_.write_byte(block_start + i, line.data[i]);
}
    }
    
    // The modified data has been transferred to L3.
    line.dirty = false;
    std::fill(
    line.dirty_bytes.begin(),
    line.dirty_bytes.end(),
    0
);
    return true;
}
bool CacheHierarchy::write_back_l3_line(
    uint64_t address,
    CacheLine& line
) {
    // Clean lines do not need to be written back.
    if (!line.dirty) {
        return true;
    }

    // Recover the original physical block address.
    const uint64_t block_start =
        l3_.block_address(address, line);

    const uint64_t block_size = l3_.block_size();

    // Ensure the complete block fits in RAM.
    if (!ram_.in_bounds(block_start, block_size)) {
        return false;
    }

    const bool has_dirty_bytes = std::any_of(
    line.dirty_bytes.begin(),
    line.dirty_bytes.end(),
    [](uint8_t byte) { return byte != 0; }
);

// Write modified L3 bytes back to RAM.
for (uint64_t i = 0; i < block_size; ++i) {
    if (has_dirty_bytes && line.dirty_bytes[i] == 0) {
        continue;
    }

    ram_.write_byte(block_start + i, line.data[i]);
}

    // Mark the line clean after successful write-back.
    line.dirty = false;
    std::fill(
    line.dirty_bytes.begin(),
    line.dirty_bytes.end(),
    0
);

    return true;
}
bool CacheHierarchy::propagate_hart_l1_to_l2(
    uint32_t hart_id,
    uint64_t block_start,
    const CacheLine& line
) {
    if (cache_levels_ < 2) {
        return false;
    }

    CacheLevel& hart_l2 = get_hart_l2(hart_id);

    const uint64_t block_size = line.data.size();

    if (!ram_.in_bounds(block_start, block_size)) {
        return false;
    }
    

    const bool has_dirty_bytes = std::any_of(
    line.dirty_bytes.begin(),
    line.dirty_bytes.end(),
    [](uint8_t byte) { return byte != 0; }
);

for (uint64_t i = 0; i < block_size; ++i) {
    if (has_dirty_bytes && line.dirty_bytes[i] == 0) {
        continue;
    }

    const uint64_t address = block_start + i;

        // Bypass L2 when its complete block cannot fit in RAM.
const uint64_t l2_block_size = hart_l2.block_size();

const uint64_t l2_block_start =
    (address / l2_block_size) * l2_block_size;

if (!ram_.in_bounds(l2_block_start, l2_block_size)) {
    ram_.write_byte(address, line.data[i]);

    // Keep an existing shared L3 copy consistent.
    if (cache_levels_ >= 3) {
        CacheLine* l3_line = l3_.find_line(address);

        if (l3_line != nullptr) {
            const uint64_t offset =
                address % l3_.block_size();

            l3_line->data[offset] = line.data[i];
        }
    }

    continue;
}

if (!load_hart_l2_block(hart_id, address)) {
    return false;
}

CacheLine* l2_line = hart_l2.find_line(address);

        if (l2_line == nullptr) {
            return false;
        }

        const uint64_t offset =
            address % hart_l2.block_size();

        l2_line->data[offset] = line.data[i];

        // Preserve modified data until it is forwarded.
l2_line->dirty = true;
l2_line->dirty_bytes[offset] = 1;
l2_line->mesi = MesiState::Modified;

        if (l2_write_policy_ == WritePolicy::WriteThrough) {
            if (!write_back_hart_l2_line(
                    hart_l2, address, *l2_line)) {
                return false;
            }
        }

        hart_l2.record_access(*l2_line);
    }

    return true;
}
bool CacheHierarchy::propagate_l1_to_l2(
    uint64_t block_start,
    const CacheLine& line
) {
    const uint64_t block_size = l1_.block_size();

    // Make sure the entire L1 block is in RAM bounds.
    if (!ram_.in_bounds(block_start, block_size)) {
        return false;
    }

    // Find the corresponding L2 cache block.
    CacheLine* l2_line = l2_.find_line(block_start);

    if (l2_line == nullptr) {
        // Prefer L3 data because RAM may contain older values.
        if (l3_.find_line(block_start) != nullptr) {
            if (!promote_l3_to_l2(block_start)) {
                return false;
            }
        } else {
            // L3 also missed, so load the block from RAM.
            if (!load_block_from_ram(2, block_start)) {
                return false;
            }
        }
        // Locate the newly inserted L2 block.
        l2_line = l2_.find_line(block_start);
        
        if (l2_line == nullptr) {
            return false;
        }
    }
    const bool has_dirty_bytes = std::any_of(
    line.dirty_bytes.begin(),
    line.dirty_bytes.end(),
    [](uint8_t byte) { return byte != 0; }
);

// Copy only modified bytes into the L2 block.
for (uint64_t i = 0; i < block_size; ++i) {
    if (has_dirty_bytes && line.dirty_bytes[i] == 0) {
        continue;
    }

    const uint64_t address = block_start + i;

    const uint64_t l2_offset =
        address % l2_.block_size();

    l2_line->data[l2_offset] = line.data[i];

    // Track bytes retained by L2 or forwarded to L3.
if (l2_write_policy_ == WritePolicy::WriteBack ||
    cache_levels_ == 3) {
    l2_line->dirty_bytes[l2_offset] = 1;
}
}
    // L2 write-back retains modified data locally.
    // L2 write-through must forward modifications to lower memory.
    if (l2_write_policy_ == WritePolicy::WriteBack) {
        l2_line->dirty = true;
        l2_line->mesi = MesiState::Modified;
    } else {
        // Preserve any previously dirty state until it is flushed.
        if (!l2_line->dirty) {
            l2_line->mesi = MesiState::Exclusive;
        }
    }

    l2_.record_access(*l2_line);

    return true;
}
bool CacheHierarchy::propagate_l2_to_l3(
    uint64_t block_start,
    const CacheLine& line
) {
    const uint64_t block_size = l2_.block_size();

    // Check that the complete L2 block is in RAM bounds.
    if (!ram_.in_bounds(block_start, block_size)) {
        return false;
    }

    // Find the corresponding L3 block.
    CacheLine* l3_line = l3_.find_line(block_start);

    // If L3 misses, load the complete L3 block first.
    if (l3_line == nullptr) {
        if (!load_block_from_ram(3, block_start)) {
            return false;
        }

        l3_line = l3_.find_line(block_start);

        if (l3_line == nullptr) {
            return false;
        }
    }

    const bool has_dirty_bytes = std::any_of(
    line.dirty_bytes.begin(),
    line.dirty_bytes.end(),
    [](uint8_t byte) { return byte != 0; }
);

// Copy only modified L2 bytes into L3.
for (uint64_t i = 0; i < block_size; ++i) {
    if (has_dirty_bytes && line.dirty_bytes[i] == 0) {
        continue;
    }

    const uint64_t address = block_start + i;

        const uint64_t l3_offset =
            address % l3_.block_size();

        l3_line->data[l3_offset] = line.data[i];
        if (l3_write_policy_ == WritePolicy::WriteBack) {
    l3_line->dirty_bytes[l3_offset] = 1;
}
    }

    // Respect the L3 write policy.
    if (l3_write_policy_ == WritePolicy::WriteBack) {
        l3_line->dirty = true;
        l3_line->mesi = MesiState::Modified;
    } else if (!l3_line->dirty) {
        l3_line->mesi = MesiState::Exclusive;
    }

    l3_.record_access(*l3_line);

    return true;
}
uint64_t CacheHierarchy::directory_block_address(
    uint64_t address
) const {
    const uint64_t block_size =
        1ULL << l1_config_.block_size_exponent;

    return (address / block_size) * block_size;
}
void CacheHierarchy::directory_add_sharer(
    uint32_t hart_id,
    uint64_t address
) {
    if (coherency_ != CoherencyProtocol::Dir) {
        return;
    }

    const uint64_t block_start =
        directory_block_address(address);

    DirectoryEntry& entry = directory_[block_start];

    entry.sharers.insert(hart_id);
}
void CacheHierarchy::directory_remove_sharer(
    uint32_t hart_id,
    uint64_t address
) {
    if (coherency_ != CoherencyProtocol::Dir) {
        return;
    }

    const uint64_t block_start =
        directory_block_address(address);

    auto it = directory_.find(block_start);

    if (it == directory_.end()) {
        return;
    }

    DirectoryEntry& entry = it->second;
    entry.sharers.erase(hart_id);

    if (entry.has_modified_owner &&
        entry.modified_owner == hart_id) {
        entry.has_modified_owner = false;
    }

    if (entry.sharers.empty()) {
        directory_.erase(it);
    }
}
void CacheHierarchy::directory_set_modified_owner(
    uint32_t hart_id,
    uint64_t address
) {
    if (coherency_ != CoherencyProtocol::Dir) {
        return;
    }

    const uint64_t block_start =
        directory_block_address(address);

    DirectoryEntry& entry = directory_[block_start];

    entry.sharers.clear();
    entry.sharers.insert(hart_id);

    entry.has_modified_owner = true;
    entry.modified_owner = hart_id;
}
