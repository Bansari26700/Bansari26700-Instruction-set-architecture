#pragma once

#include <cstdint>
#include <mutex>
struct Hart;
class AtomicMemory;
class CacheHierarchy;

// Possible results of an instruction memory access.
enum class MemoryFault {
    None,
    PageFault,
    AccessFault
};

// Result returned by the memory seam.
struct InstructionReadResult {
    uint32_t instruction = 0;
    MemoryFault fault = MemoryFault::None;
};
// Result of a data memory read.
struct DataReadResult {
    uint32_t value = 0;
    MemoryFault fault = MemoryFault::None;
};
// Supported RV32A atomic word operations.
enum class AtomicOp {
    Swap,
    Add,
    Xor,
    And,
    Or,
    Min,
    Max,
    MinU,
    MaxU
};
// Result of an atomic memory operation.
struct AtomicResult {
    uint32_t old_value = 0;
    MemoryFault fault = MemoryFault::None;
};
// Result of LR.W.
struct LoadReservedResult {
    uint32_t value = 0;
    MemoryFault fault = MemoryFault::None;
};

// Result of SC.W.
struct StoreConditionalResult {
    bool success = false;
    MemoryFault fault = MemoryFault::None;
};
// Interface between the Fetch stage and memory.
//
// Implementations must translate virtual addresses when
// the MMU is active, check access permissions and bounds,
// and read the instruction in little-endian order.
class MemorySeam {
public:
    virtual ~MemorySeam() = default;
    // Report additional cycles required for a memory access.
// This must not perform the actual read or write.
virtual uint32_t memory_access_delay(
    uint32_t hart_id,
    uint32_t address,
    uint32_t size_bytes,
    bool is_write
) {
    (void)hart_id;
    (void)address;
    (void)size_bytes;
    (void)is_write;

    // Default behavior preserves single-cycle memory access.
    return 0;
}

    virtual InstructionReadResult
    read_instruction(uint32_t virtual_address) = 0;

    // Read 1, 2, or 4 bytes from data memory.
    virtual DataReadResult read_data(
        uint32_t virtual_address,
        uint32_t size_bytes) = 0;

    // Write 1, 2, or 4 bytes to data memory.
    virtual MemoryFault write_data(
        uint32_t virtual_address,
        uint32_t size_bytes,
        uint32_t value) = 0;
        // HART-aware data read.
// Default implementation preserves existing behavior.
virtual DataReadResult read_data_for_hart(
    uint32_t hart_id,
    uint32_t virtual_address,
    uint32_t size_bytes
) {
    (void)hart_id;
    return read_data(virtual_address, size_bytes);
}

// HART-aware data write.
// Default implementation preserves existing behavior.
virtual MemoryFault write_data_for_hart(
    uint32_t hart_id,
    uint32_t virtual_address,
    uint32_t size_bytes,
    uint32_t value
) {
    (void)hart_id;
    return write_data(virtual_address, size_bytes, value);
}
    // Perform an atomic 32-bit read-modify-write operation.
    
    virtual AtomicResult atomic_word(
        uint32_t virtual_address,
        AtomicOp operation,
        uint32_t value) = 0;
    // HART-aware atomic operation.
// Default implementation preserves existing behavior.
virtual AtomicResult atomic_word_for_hart(
    uint32_t hart_id,
    uint32_t virtual_address,
    AtomicOp operation,
    uint32_t value
) {
    (void)hart_id;
    return atomic_word(virtual_address, operation, value);
}
    virtual LoadReservedResult load_reserved(
        Hart& hart,
        uint32_t address) = 0;
    
    virtual StoreConditionalResult store_conditional(
        Hart& hart,
        uint32_t address,
        uint32_t value) = 0;
};
#include "ram.hpp"

// Reads instructions from physical RAM.
// This is only for testing before MMU translation is added.
class PhysicalMemorySeam : public MemorySeam {
public:
// Report additional memory cycles for physical memory accesses.
uint32_t memory_access_delay(
    uint32_t hart_id,
    uint32_t address,
    uint32_t size_bytes,
    bool is_write
) override;
    explicit PhysicalMemorySeam(Ram& ram) : ram_(ram) {}
    // Attach an optional cache hierarchy.
    void set_cache_hierarchy(CacheHierarchy& cache) {
        cache_hierarchy_ = &cache;
    }
    PhysicalMemorySeam(Ram& ram, std::mutex& memory_mutex)
    : ram_(ram), memory_mutex_(&memory_mutex) {}
    PhysicalMemorySeam(
    Ram& ram,
    AtomicMemory& atomic_memory);

    InstructionReadResult
    read_instruction(uint32_t address) override;

    DataReadResult
    read_data(uint32_t address, uint32_t size_bytes) override;


    MemoryFault
    write_data(uint32_t address,
               uint32_t size_bytes,
               uint32_t value) override;
               AtomicResult atomic_word_for_hart(
    uint32_t hart_id,
    uint32_t address,
    AtomicOp operation,
    uint32_t value) override;
               // Read data using the requesting HART's L1 cache.
DataReadResult read_data_for_hart(
    uint32_t hart_id,
    uint32_t address,
    uint32_t size_bytes
) override;

// Write data using the requesting HART's L1 cache.
MemoryFault write_data_for_hart(
    uint32_t hart_id,
    uint32_t address,
    uint32_t size_bytes,
    uint32_t value
) override;

               AtomicResult atomic_word(
                uint32_t address,
                AtomicOp operation,
                uint32_t value) override;
                
                // LR.W instruction
                LoadReservedResult load_reserved(
                    Hart& hart,
                    uint32_t address) override;
                    
                    // SC.W instruction
                    StoreConditionalResult store_conditional(
                        Hart& hart,
                        uint32_t address,
                        uint32_t value) override;
                    private:
private:
    Ram& ram_;
    std::mutex* memory_mutex_ = nullptr;
    AtomicMemory* atomic_memory_ = nullptr;
    CacheHierarchy* cache_hierarchy_ = nullptr;
};

#include "mmu.hpp"

// Instruction memory interface with Sv32 address translation.
// Uses SATP to determine whether paging is enabled.
class VirtualMemorySeam : public MemorySeam {
public:
// Estimate additional cycles for a virtual-memory access.
// Translate the virtual address before checking cache latency.
uint32_t memory_access_delay(
    uint32_t hart_id,
    uint32_t virtual_address,
    uint32_t size_bytes,
    bool is_write
) override;
    VirtualMemorySeam(Ram& ram, uint32_t satp)
        : ram_(ram), mmu_(ram), satp_(satp) {}
        VirtualMemorySeam(
            Ram& ram,
            uint32_t satp,
            AtomicMemory& atomic_memory);

    InstructionReadResult
    read_instruction(uint32_t virtual_address) override;
    DataReadResult
    read_data(uint32_t virtual_address,
    uint32_t size_bytes) override;
    
    
    MemoryFault
    write_data(uint32_t virtual_address,
           uint32_t size_bytes,
           uint32_t value) override;
    // Read translated data through the requesting HART's L1 cache.
DataReadResult read_data_for_hart(
    uint32_t hart_id,
    uint32_t virtual_address,
    uint32_t size_bytes
) override;

// Write translated data through the requesting HART's L1 cache.
MemoryFault write_data_for_hart(
    uint32_t hart_id,
    uint32_t virtual_address,
    uint32_t size_bytes,
    uint32_t value
) override;

    AtomicResult atomic_word(
        uint32_t virtual_address,
        AtomicOp operation,
        uint32_t value) override;
        AtomicResult atomic_word_for_hart(
    uint32_t hart_id,
    uint32_t virtual_address,
    AtomicOp operation,
    uint32_t value) override;
    
    // LR.W for virtual memory
    LoadReservedResult load_reserved(
        Hart& hart,
        uint32_t address) override;
    // SC.W for virtual memory
    StoreConditionalResult store_conditional(
        Hart& hart,
        uint32_t address,
        uint32_t value) override;
// Update SATP when the HART changes its page tables.
void set_satp(uint32_t satp) {
    if (satp_ != satp) {
        mmu_.flush_tlb();
    }
    satp_ = satp;
}
// Configure the number of TLB entries.
// Zero disables TLB caching.
void configure_tlb(
    int slots,
    EvictionPolicy policy = EvictionPolicy::LRU
) {
    mmu_.configure_tlb(slots, policy);
}
// Invalidate cached address translations.
void flush_tlb() {
    mmu_.flush_tlb();
}
// Attach the cache hierarchy for translated memory accesses.
void set_cache_hierarchy(CacheHierarchy& cache) {
    cache_hierarchy_ = &cache;
    mmu_.set_cache_hierarchy(cache);
}
// Synchronize the MMU with the requesting HART.
void set_hart_id(uint32_t hart_id) {
    mmu_.set_hart_id(hart_id);
}
private:
    Ram& ram_;
    Mmu mmu_;
    uint32_t satp_;
    
    std::mutex* memory_mutex_ = nullptr;
    AtomicMemory* atomic_memory_ = nullptr;
    CacheHierarchy* cache_hierarchy_ = nullptr;
};

// Write data to physical RAM.
