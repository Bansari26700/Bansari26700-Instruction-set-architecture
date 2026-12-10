
#include "cache_hierarchy.hpp"

// Initialize L1, L2, and L3 caches.
CacheHierarchy::CacheHierarchy(
    const Config& config,
    Ram& ram
)
    : ram_(ram),
    l1_config_(config.l1),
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
// Downgrade clean copies in other HARTs from Exclusive to Shared.
void CacheHierarchy::mark_other_harts_shared(
    uint32_t requesting_hart_id,
    uint64_t address
) {
    for (auto& entry : hart_l1_caches_) {
        uint32_t hart_id = entry.first;
        CacheLevel& cache = entry.second;

        if (hart_id == requesting_hart_id) {
            continue;
        }

        CacheLine* line = cache.find_line(address);

        if (line != nullptr &&
            line->mesi == MesiState::Exclusive) {
            line->mesi = MesiState::Shared;
        }
    }
}
// Check whether another HART holds a valid copy.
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

    return false;
}
// Handle another HART's Modified cache line before a read.
bool CacheHierarchy::snoop_modified_line(
    uint32_t requesting_hart_id,
    uint64_t address
) {
    for (auto& entry : hart_l1_caches_) {
        if (entry.first == requesting_hart_id) {
            continue;
        }

        CacheLevel& cache = entry.second;
        CacheLine* line = cache.find_line(address);

        if (line == nullptr ||
            line->mesi != MesiState::Modified) {
            continue;
        }

        const uint64_t block_start =
            (address / cache.block_size()) * cache.block_size();

        if (!ram_.in_bounds(block_start, cache.block_size())) {
            return false;
        }

        // Write the Modified block back to RAM before
        // allowing another HART to read it.
        for (uint64_t i = 0; i < cache.block_size(); ++i) {
            ram_.write_byte(
                block_start + i,
                line->data[i]
            );
        }


        line->dirty = false;
        line->mesi = MesiState::Shared;
        // The Modified owner has downgraded to Shared.
if (coherency_ == CoherencyProtocol::Dir) {
    const uint64_t directory_address =
        directory_block_address(address);

    auto directory_it = directory_.find(directory_address);

    if (directory_it != directory_.end()) {
        directory_it->second.has_modified_owner = false;
    }
}

        return true;
    }

    return true;
}
// Invalidate other HARTs' copies when one HART writes.
void CacheHierarchy::invalidate_other_harts(
    uint32_t writing_hart_id,
    uint64_t address
) {
        // Directory mode: invalidate only the recorded sharers.
    if (coherency_ == CoherencyProtocol::Dir) {
        const uint64_t block_start =
            directory_block_address(address);

        auto directory_it = directory_.find(block_start);

        if (directory_it == directory_.end()) {
            return;
        }

        // Copy the sharers so we can safely update the directory.
        const auto sharers = directory_it->second.sharers;

        for (uint32_t hart_id : sharers) {
            if (hart_id == writing_hart_id) {
                continue;
            }

            auto cache_it = hart_l1_caches_.find(hart_id);

            if (cache_it != hart_l1_caches_.end()) {
                CacheLine* line =
                    cache_it->second.find_line(address);

                if (line != nullptr) {
                    line->mesi = MesiState::Invalid;
                    line->valid = false;
                }
            }

            directory_remove_sharer(hart_id, address);
        }

        return;
    }
    for (auto& entry : hart_l1_caches_) {
        if (entry.first == writing_hart_id) {
            continue;
        }

        CacheLine* line = entry.second.find_line(address);

        if (line != nullptr &&
            line->valid &&
            line->mesi != MesiState::Invalid) {
            line->mesi = MesiState::Invalid;
            line->valid = false;
        }
    }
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
if (!write_back_hart_l1_victim(hart_l1, address)) {
    return true;
}

    // Retrieve the complete block, preferring newer cached data.
    std::vector<uint8_t> block_data(block_size);

    for (uint64_t i = 0; i < block_size; ++i) {
        const uint64_t current_address = block_start + i;

        uint8_t cached_value = 0;

        // Prefer L2 when available.
        if (cache_levels_ >= 2 &&
            read_cached_byte(2, current_address, cached_value)) {
            block_data[i] = cached_value;
        }
        // Otherwise check L3.
        else if (cache_levels_ >= 3 &&
                 read_cached_byte(3, current_address, cached_value)) {
            block_data[i] = cached_value;
        }
        // Fall back to physical RAM.
        else {
            block_data[i] = ram_.read_byte(current_address);
        }
    }

    // Return the requested byte from the newly loaded block.
    value = block_data[address - block_start];

// Insert the block into this HART's L1 cache.
if (!hart_l1.insert_block(block_start, block_data)) {
    return true;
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
    CacheLine* line = hart_l1.find_line(address);

    if (line == nullptr) {
        return false;
    }

    // Invalidate other HARTs only when coherence is enabled.
if (coherency_ != CoherencyProtocol::None) {
    invalidate_other_harts(hart_id, address);
}

    // Update this HART's cache line.
    const uint64_t offset = address % hart_l1.block_size();
    line->data[offset] = value;

    if (l1_write_policy_ == WritePolicy::WriteBack) {
        line->dirty = true;
    } else {
        // Write-through updates physical memory immediately.
        ram_.write_byte(address, value);
        line->dirty = false;
    }

    // The writing HART now owns the modified cache block.
    line->mesi = MesiState::Modified;
    directory_set_modified_owner(hart_id, address);
    hart_l1.record_access(*line);

    return true;
}
bool CacheHierarchy::write_back_hart_l1_victim(
    CacheLevel& cache,
    uint64_t address
) {
    CacheLine* victim = cache.select_victim(address);

    if (victim == nullptr) {
        return false;
    }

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

    // If only L1 is enabled, write directly to RAM.
    if (cache_levels_ == 1) {
        for (uint64_t i = 0; i < block_size; ++i) {
            ram_.write_byte(
                block_start + i,
                victim->data[i]
            );
        }

        victim->dirty = false;
        return true;
    }

    // Forward the modified L1 block to L2.
    if (!propagate_l1_to_l2(block_start, *victim)) {
        return false;
    }

    // Handle L2 write-through.
    if (l2_write_policy_ == WritePolicy::WriteThrough) {
        if (cache_levels_ == 2) {
            for (uint64_t i = 0; i < block_size; ++i) {
                ram_.write_byte(
                    block_start + i,
                    victim->data[i]
                );
            }
        } else {
            CacheLine* l2_line = l2_.find_line(block_start);

            if (l2_line == nullptr ||
                !propagate_l2_to_l3(block_start, *l2_line)) {
                return false;
            }

            if (l3_write_policy_ == WritePolicy::WriteThrough) {
                for (uint64_t i = 0; i < block_size; ++i) {
                    ram_.write_byte(
                        block_start + i,
                        victim->data[i]
                    );
                }
            }
        }
    }

    victim->dirty = false;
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
    // -cL 1: L2 and L3 are disabled.
    // Write dirty L1 data directly to RAM.
    if (cache_levels_ == 1) {
        for (uint64_t i = 0; i < block_size; ++i) {
            ram_.write_byte(block_start + i, line.data[i]);
        }
        line.dirty = false;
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
            ram_.write_byte(block_start + i, line.data[i]);
        }
        line.dirty = false;
        return true;
    }
    // L2 write-through forwards modified data to L3.
    if (l2_write_policy_ == WritePolicy::WriteThrough) {
        CacheLine* l2_line = l2_.find_line(block_start);
        if (l2_line == nullptr) {
            return false;
        }

        // Forward the complete L2 block into L3.
        if (!propagate_l2_to_l3(block_start, *l2_line)) {
            return false;
        }
        // Only update RAM immediately when L3 is write-through.
        if (l3_write_policy_ == WritePolicy::WriteThrough) {
            for (uint64_t i = 0; i < block_size; ++i) {
                ram_.write_byte(block_start + i, line.data[i]);
            }
        }
    }
    
    // The L1 block can now be evicted.
    line.dirty = false;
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
    // -cL 2: L3 is disabled.
    // Write dirty L2 data directly to RAM.
    if (cache_levels_ == 2) {
        for (uint64_t i = 0; i < block_size; ++i) {
            ram_.write_byte(block_start + i, line.data[i]);
        }
        line.dirty = false;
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
            ram_.write_byte(block_start + i, line.data[i]);
        }
    }
    
    // The modified data has been transferred to L3.
    line.dirty = false;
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

    // Write the dirty L3 block back to RAM.
    for (uint64_t i = 0; i < block_size; ++i) {
        ram_.write_byte(block_start + i, line.data[i]);
    }

    // Mark the line clean after successful write-back.
    line.dirty = false;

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

    // Copy the modified bytes into the L2 block.
    for (uint64_t i = 0; i < block_size; ++i) {
        const uint64_t address = block_start + i;

        const uint64_t l2_offset =
            address % l2_.block_size();

        l2_line->data[l2_offset] = line.data[i];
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

    // Copy the modified L2 bytes into L3.
    for (uint64_t i = 0; i < block_size; ++i) {
        const uint64_t address = block_start + i;

        const uint64_t l3_offset =
            address % l3_.block_size();

        l3_line->data[l3_offset] = line.data[i];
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
