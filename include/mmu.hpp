#pragma once

#include <cstdint>
#include "ram.hpp"
#include <vector>
#include <cstddef>
#include "config.hpp"
enum class MemoryFault;
class CacheHierarchy;

// Type of memory access being translated.
enum class MemoryAccessType {
    Instruction,
    Load,
    Store,
    Amo
};

class Mmu {
public:
void configure_tlb(
    int slots,
    EvictionPolicy policy = EvictionPolicy::LRU
) {
    tlb_capacity_ = slots > 0 ? static_cast<size_t>(slots) : 0;
    tlb_policy_ = policy;
    tlb_.clear();
    tlb_counter_ = 0;
}

void flush_tlb() {
    tlb_.clear();
    tlb_counter_ = 0;
}
    explicit Mmu(Ram& ram) : ram_(ram) {}
    void set_cache_hierarchy(CacheHierarchy& cache) {
    cache_hierarchy_ = &cache;
}

void set_hart_id(uint32_t hart_id) {
    hart_id_ = hart_id;
}

    // Existing interface used by Fetch.
    MemoryFault translate_instruction(
        uint32_t virtual_address,
        uint32_t satp,
        uint64_t& physical_address) const;

    // New interface for LOAD, STORE, and AMO.
    MemoryFault translate_data(
        uint32_t virtual_address,
        uint32_t satp,
        MemoryAccessType access,
        uint32_t size_bytes,
        uint64_t& physical_address) const;

private:
    // Cached Sv32 address translation.
    struct TlbEntry {
        uint32_t virtual_page = 0;
        uint32_t satp = 0;
        uint64_t physical_page = 0;
        uint64_t hit_count = 0;

        // Permissions and page-table flags.
        bool readable = false;
        bool writable = false;
        bool executable = false;
        bool accessed = false;
        bool dirty = false;

        // Replacement-policy bookkeeping.
        uint64_t inserted_at = 0;
        uint64_t last_used_at = 0;

        bool valid = false;
    };

    // Translation lookaside buffer.
    mutable std::vector<TlbEntry> tlb_;
    mutable uint64_t tlb_counter_ = 0;
    size_t tlb_capacity_ = 8;
    EvictionPolicy tlb_policy_ = EvictionPolicy::LRU;
    // Shared Sv32 translation implementation.
    MemoryFault translate(
        uint32_t virtual_address,
        uint32_t satp,
        MemoryAccessType access,
        uint32_t size_bytes,
        uint64_t& physical_address) const;

    Ram& ram_;
    CacheHierarchy* cache_hierarchy_ = nullptr;
uint32_t hart_id_ = 0;
};