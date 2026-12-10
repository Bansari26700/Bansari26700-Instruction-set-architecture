
#include "cache.hpp"

#include <stdexcept>

// Initialize one cache level using its configuration.
CacheLevel::CacheLevel(const CacheConfig& config)
    : config_(config) {

    if (config.block_size_exponent < 0 ||
        config.block_size_exponent >= 63) {
        throw std::invalid_argument("Invalid cache block size");
    }

    block_size_ = 1ULL << config.block_size_exponent;

    if (config.size_bytes < block_size_ ||
        config.size_bytes % block_size_ != 0) {
        throw std::invalid_argument("Invalid cache capacity");
    }

    const uint64_t total_lines =
        config.size_bytes / block_size_;

    switch (config.type) {
        case CacheType::DirectMapped:
            ways_ = 1;
            break;

        case CacheType::SetAssociative:
            if (config.ways_exponent < 0 ||
                config.ways_exponent >= 63) {
                throw std::invalid_argument("Invalid associativity");
            }

            ways_ = 1ULL << config.ways_exponent;
            break;

        case CacheType::FullyAssociative:
            ways_ = total_lines;
            break;
    }

    if (ways_ == 0 || total_lines % ways_ != 0) {
        throw std::invalid_argument("Invalid cache set configuration");
    }

    const uint64_t number_of_sets = total_lines / ways_;

    sets_.resize(number_of_sets);

    for (CacheSet& set : sets_) {
        set.lines.resize(ways_);

        for (CacheLine& line : set.lines) {
            line.data.resize(block_size_, 0);
        }
    }
}

// Locate the set using this level's block size.
CacheSet& CacheLevel::set_for(uint64_t address) {
    const uint64_t block_number = address / block_size_;
    const uint64_t set_index = block_number % sets_.size();

    return sets_[set_index];
}

// Find a valid cache line with a matching tag.
CacheLine* CacheLevel::find_line(uint64_t address) {
    const uint64_t block_number = address / block_size_;
    const uint64_t tag = block_number / sets_.size();

    CacheSet& set = set_for(address);

    for (CacheLine& line : set.lines) {
        if (line.valid &&
            line.mesi != MesiState::Invalid &&
            line.tag == tag) {
            return &line;
        }
    }

    return nullptr;
}

// Select an available line or evict a line from a full set.
CacheLine* CacheLevel::select_victim(uint64_t address) {
    CacheSet& set = set_for(address);

    // Prefer an unused or invalid line.
    for (CacheLine& line : set.lines) {
        if (!line.valid || line.mesi == MesiState::Invalid) {
            return &line;
        }
    }

    // The set is full. Choose a victim based on the policy.
    CacheLine* victim = &set.lines[0];

    for (CacheLine& line : set.lines) {
        switch (config_.eviction_policy) {
            case EvictionPolicy::FIFO:
                if (line.inserted_at < victim->inserted_at) {
                    victim = &line;
                }
                break;

            case EvictionPolicy::LRU:
                if (line.last_used_at < victim->last_used_at) {
                    victim = &line;
                }
                break;

            case EvictionPolicy::LFU:
                if (line.frequency < victim->frequency ||
                    (line.frequency == victim->frequency &&
                     line.inserted_at < victim->inserted_at)) {
                    victim = &line;
                }
                break;
        }
    }

    return victim;
}

// Update metadata when an existing cache line is accessed.
void CacheLevel::record_access(CacheLine& line) {
    ++access_counter_;
    line.last_used_at = access_counter_;
    ++line.frequency;
}

// Update metadata when a new cache line is inserted.
void CacheLevel::record_insertion(CacheLine& line) {
    ++access_counter_;

    line.inserted_at = access_counter_;
    line.last_used_at = access_counter_;
    line.frequency = 1;
}

bool CacheLevel::insert_block(
    uint64_t address,
    const std::vector<uint8_t>& block_data) {

    // A cache block must contain exactly block_size_ bytes.
    if (block_data.size() != block_size_) {
        return false;
    }

    const uint64_t block_number = address / block_size_;
    const uint64_t tag = block_number / sets_.size();

    // If the block is already cached, update its contents.
    CacheLine* existing = find_line(address);

    if (existing != nullptr) {
        // Do not overwrite a dirty line with potentially stale data.
        if (existing->dirty) {
            return false;
        }

        existing->data = block_data;
existing->dirty_bytes.assign(block_size_, 0);
record_access(*existing);
return true;
    }

    // Find an unused line or select a replacement victim.
    CacheLine* victim = select_victim(address);

    if (victim == nullptr) {
        return false;
    }

    // Dirty lines must be written back before replacement.
    // We will implement that behavior in a later step.
    if (victim->valid && victim->dirty) {
        return false;
    }

    victim->valid = true;
    victim->dirty = false;
    victim->tag = tag;
    victim->mesi = MesiState::Exclusive;
    victim->data = block_data;
    victim->dirty_bytes.assign(block_size_, 0);

    record_insertion(*victim);

    return true;
}

// Recover the physical block address from its tag and set.
uint64_t CacheLevel::block_address(
    uint64_t address,
    const CacheLine& line
) const {
    const uint64_t block_number = address / block_size_;
    const uint64_t set_index = block_number % sets_.size();

    const uint64_t original_block_number =
        line.tag * sets_.size() + set_index;

    return original_block_number * block_size_;
}