#include "memory_seam.hpp"
#include "atomic_operations.hpp"
#include <mutex>
#include "atomic_memory.hpp"
#include "hart.hpp"
#include "cache_hierarchy.hpp"


PhysicalMemorySeam::PhysicalMemorySeam(
    Ram& ram,
    AtomicMemory& atomic_memory)
    : ram_(ram),
      memory_mutex_(&atomic_memory.mutex()),
      atomic_memory_(&atomic_memory) {}
      // Connect virtual memory to the shared atomic coordinator.
      VirtualMemorySeam::VirtualMemorySeam(
        Ram& ram,
        uint32_t satp,
        AtomicMemory& atomic_memory)
        : ram_(ram),
        mmu_(ram),
        satp_(satp),
        memory_mutex_(&atomic_memory.mutex()),
        atomic_memory_(&atomic_memory) {}
// Temporary physical-memory implementation.
// The full MMU translation will be added later.
InstructionReadResult PhysicalMemorySeam::read_instruction(
    uint32_t address) {

    InstructionReadResult result;

    // RISC-V instructions must be aligned to four bytes
    // for the RV32IMA instruction set used in this project.
    if ((address & 0x3u) != 0) {
        result.fault = MemoryFault::AccessFault;
        return result;
    }

    // Make sure all four instruction bytes fit in RAM.
    if (!ram_.in_bounds(address, 4)) {
        result.fault = MemoryFault::AccessFault;
        return result;
    }

    // Protect instruction fetching from concurrent memory writes.
    std::unique_lock<std::mutex> lock;
    
    if (memory_mutex_ != nullptr) {
        lock = std::unique_lock<std::mutex>(*memory_mutex_);
    }

// read_word() combines bytes in little-endian order.
result.instruction = ram_.read_word(address);
    result.fault = MemoryFault::None;

    return result;
}

//
// Virtual-memory instruction fetching using the Sv32 MMU.
//
InstructionReadResult VirtualMemorySeam::read_instruction(
    uint32_t virtual_address) {

    InstructionReadResult result;

    // RV32IMA instructions are 4 bytes and must be aligned.
    if ((virtual_address & 0x3u) != 0) {
        result.fault = MemoryFault::AccessFault;
        return result;
    }
        // RV32IMA instructions are 4 bytes and must be aligned.
    if ((virtual_address & 0x3u) != 0) {
        result.fault = MemoryFault::AccessFault;
        return result;
    }

    // Protect page-table translation and instruction fetch
    // using the shared memory mutex.
    std::unique_lock<std::mutex> lock;

    if (memory_mutex_ != nullptr) {
        lock = std::unique_lock<std::mutex>(*memory_mutex_);
    }

    // Translate the virtual PC into a physical address.
    uint64_t physical_address = 0;

    MemoryFault fault = mmu_.translate_instruction(
        virtual_address,
        satp_,
        physical_address
    );

    // Report a translation or memory access fault.
    if (fault != MemoryFault::None) {
        result.fault = fault;
        return result;
    }

    // Make sure the physical instruction fits in RAM.
    if (!ram_.in_bounds(physical_address, 4)) {
        result.fault = MemoryFault::AccessFault;
        return result;
    }

    // Fetch the 32-bit instruction in little-endian order.
    result.instruction = ram_.read_word(physical_address);
    result.fault = MemoryFault::None;

    return result;
}

MemoryFault PhysicalMemorySeam::write_data(
    uint32_t address,
    uint32_t size_bytes,
    uint32_t value) {

    if (size_bytes != 1 && size_bytes != 2 && size_bytes != 4) {
        return MemoryFault::AccessFault;
    }

    if ((address % size_bytes) != 0 ||
        !ram_.in_bounds(address, size_bytes)) {
        return MemoryFault::AccessFault;
    }

    // Protect ordinary stores using the same shared mutex
    // as atomic read-modify-write operations.
    
    std::unique_lock<std::mutex> lock;
    
    if (memory_mutex_ != nullptr) {
        lock = std::unique_lock<std::mutex>(*memory_mutex_);
    }
    // Write through the cache hierarchy when attached.
    if (cache_hierarchy_ != nullptr) {
        for (uint32_t i = 0; i < size_bytes; ++i) {
            const uint8_t byte =
            static_cast<uint8_t>((value >> (8 * i)) & 0xFFu);
            
            if (!cache_hierarchy_->write_byte_for_hart(
        0, address + i, byte)) {
                return MemoryFault::AccessFault;
            }
        }
        
        if (atomic_memory_ != nullptr) {
            atomic_memory_->invalidate_reservations(
                address,
                size_bytes
            );
        }
        
        return MemoryFault::None;
    }

    switch (size_bytes) {
        case 1:
            ram_.write_byte(address, static_cast<uint8_t>(value));
            break;

        case 2:
            ram_.write_halfword(address, static_cast<uint16_t>(value));
            break;

        case 4:
            ram_.write_word(address, value);
            break;
    }
    // Invalidate overlapping LR/SC reservations after a successful store.
    if (atomic_memory_ != nullptr) {
        atomic_memory_->invalidate_reservations(
            address,
            size_bytes
        );
    }

    return MemoryFault::None;
}

// Read data through virtual memory.
DataReadResult VirtualMemorySeam::read_data(
    uint32_t virtual_address,
    uint32_t size_bytes) {

    DataReadResult result;

    if (size_bytes != 1 && size_bytes != 2 && size_bytes != 4) {
        result.fault = MemoryFault::AccessFault;
        return result;
    }

        // Protect Sv32 translation and the RAM read together.
    std::unique_lock<std::mutex> lock;

    if (memory_mutex_ != nullptr) {
        lock = std::unique_lock<std::mutex>(*memory_mutex_);
    }

    uint64_t physical_address = 0;

    result.fault = mmu_.translate_data(
        virtual_address,
        satp_,
        MemoryAccessType::Load,
        size_bytes,
        physical_address
    );

    if (result.fault != MemoryFault::None) {
        return result;
    }

    if (!ram_.in_bounds(physical_address, size_bytes)) {
        result.fault = MemoryFault::AccessFault;
        return result;
    }
    if (cache_hierarchy_ != nullptr) {
        result.value = 0;
        
        for (uint32_t i = 0; i < size_bytes; ++i) {
            uint8_t byte = 0;
            
            if (!cache_hierarchy_->read_byte_for_hart(
        0,
        physical_address + i,
        byte)) {
                    result.fault = MemoryFault::AccessFault;
                    return result;
                }
                result.value |= static_cast<uint32_t>(byte) << (8 * i);
            }
            } else {
                switch (size_bytes) {
                    case 1:
                    result.value = ram_.read_byte(physical_address);
                    break;
                    case 2:
                    result.value = ram_.read_halfword(physical_address);
                    break;
                    case 4:
                    result.value = ram_.read_word(physical_address);
                    break;
                }
            }

    return result;
}
// Read virtual memory through the requesting HART's L1 cache.
DataReadResult VirtualMemorySeam::read_data_for_hart(
    uint32_t hart_id,
    uint32_t virtual_address,
    uint32_t size_bytes
) {
    if (cache_hierarchy_ == nullptr) {
        return read_data(virtual_address, size_bytes);
    }

    DataReadResult result;

    if (size_bytes != 1 &&
        size_bytes != 2 &&
        size_bytes != 4) {
        result.fault = MemoryFault::AccessFault;
        return result;
    }

    // Protect translation and memory access together.
    std::unique_lock<std::mutex> lock;

    if (memory_mutex_ != nullptr) {
        lock = std::unique_lock<std::mutex>(*memory_mutex_);
    }

    uint64_t physical_address = 0;
    mmu_.set_hart_id(hart_id);

    // Translate the virtual address using Sv32.
    result.fault = mmu_.translate_data(
        virtual_address,
        satp_,
        MemoryAccessType::Load,
        size_bytes,
        physical_address
    );

    if (result.fault != MemoryFault::None) {
        return result;
    }

    if (!ram_.in_bounds(physical_address, size_bytes)) {
        result.fault = MemoryFault::AccessFault;
        return result;
    }

    // Read from the requesting HART's L1 cache.
    result.value = 0;

    for (uint32_t i = 0; i < size_bytes; ++i) {
        uint8_t byte = 0;

        if (!cache_hierarchy_->read_byte_for_hart(
                hart_id,
                physical_address + i,
                byte)) {
            result.fault = MemoryFault::AccessFault;
            return result;
        }

        result.value |=
            static_cast<uint32_t>(byte) << (8 * i);
    }

    result.fault = MemoryFault::None;
    return result;
}
// Write data through virtual memory.
MemoryFault VirtualMemorySeam::write_data(
    uint32_t virtual_address,
    uint32_t size_bytes,
    uint32_t value) {

    if (size_bytes != 1 && size_bytes != 2 && size_bytes != 4) {
        return MemoryFault::AccessFault;
    }
    // Protect Sv32 translation, RAM write, and reservation invalidation.
    std::unique_lock<std::mutex> lock;

    if (memory_mutex_ != nullptr) {
        lock = std::unique_lock<std::mutex>(*memory_mutex_);
    }

    uint64_t physical_address = 0;

    MemoryFault fault = mmu_.translate_data(
        virtual_address,
        satp_,
        MemoryAccessType::Store,
        size_bytes,
        physical_address
    );

    if (fault != MemoryFault::None) {
        return fault;
    }
    if (!ram_.in_bounds(physical_address, size_bytes)) {
        return MemoryFault::AccessFault;
    }
    if (cache_hierarchy_ != nullptr) {
    // Write each byte through the cache hierarchy.
    for (uint32_t i = 0; i < size_bytes; ++i) {
        uint8_t byte =
        static_cast<uint8_t>(value >> (8 * i));
if (!cache_hierarchy_->write_byte_for_hart(
    0,
    physical_address + i,
    byte)) {
    return MemoryFault::AccessFault;
}
    }
    } else {
        // Preserve the original RAM behavior.
        switch (size_bytes) {
            case 1:
            ram_.write_byte(
                physical_address,
                static_cast<uint8_t>(value));
                break;
                
            case 2:
            ram_.write_halfword(
                physical_address,
                static_cast<uint16_t>(value));
                break;
                
            case 4:
            ram_.write_word(physical_address, value);
            break;
    }
}
    // Invalidate reservations overlapping this physical write.
    if (atomic_memory_ != nullptr) {
        atomic_memory_->invalidate_reservations(
            static_cast<uint32_t>(physical_address),
            size_bytes
        );
    }

    return MemoryFault::None;
}
// Estimate additional cycles for a virtual-memory access.
// Translate the address without performing the actual data access.
uint32_t VirtualMemorySeam::memory_access_delay(
    uint32_t hart_id,
    uint32_t virtual_address,
    uint32_t size_bytes,
    bool is_write
) {
    // Preserve zero-delay behavior without caching.
    if (cache_hierarchy_ == nullptr) {
        return 0;
    }

    // Leave invalid accesses to the Memory stage.
    if ((size_bytes != 1 &&
         size_bytes != 2 &&
         size_bytes != 4) ||
        (virtual_address % size_bytes) != 0) {
        return 0;
    }

    // Protect translation while checking cache latency.
    std::unique_lock<std::mutex> lock;

    if (memory_mutex_ != nullptr) {
        lock = std::unique_lock<std::mutex>(*memory_mutex_);
    }

    uint64_t physical_address = 0;
    mmu_.set_hart_id(hart_id);

    const MemoryFault fault = mmu_.translate_data(
        virtual_address,
        satp_,
        is_write ? MemoryAccessType::Store
                 : MemoryAccessType::Load,
        size_bytes,
        physical_address
    );

    // Fault handling remains the responsibility of MemoryStage.
    if (fault != MemoryFault::None ||
        !ram_.in_bounds(physical_address, size_bytes)) {
        return 0;
    }

    // Calculate latency based on the deepest cache miss.
uint32_t delay = 0;

for (uint32_t i = 0; i < size_bytes; ++i) {
    const uint32_t byte_delay =
        cache_hierarchy_->hart_access_delay(
            hart_id, physical_address + i
        );

    if (byte_delay > delay) {
        delay = byte_delay;
    }
}

return delay;
}
// Write virtual memory through the requesting HART's L1 cache.
MemoryFault VirtualMemorySeam::write_data_for_hart(
    uint32_t hart_id,
    uint32_t virtual_address,
    uint32_t size_bytes,
    uint32_t value
) {
    // Preserve existing behavior when no cache is attached.
    if (cache_hierarchy_ == nullptr) {
        return write_data(virtual_address, size_bytes, value);
    }

    // Validate the access size.
    if (size_bytes != 1 &&
        size_bytes != 2 &&
        size_bytes != 4) {
        return MemoryFault::AccessFault;
    }

    // Protect translation, memory writes, and reservations.
    std::unique_lock<std::mutex> lock;

    if (memory_mutex_ != nullptr) {
        lock = std::unique_lock<std::mutex>(*memory_mutex_);
    }

    uint64_t physical_address = 0;
    mmu_.set_hart_id(hart_id);

    // Translate the virtual address using Sv32.
    MemoryFault fault = mmu_.translate_data(
        virtual_address,
        satp_,
        MemoryAccessType::Store,
        size_bytes,
        physical_address
    );

    if (fault != MemoryFault::None) {
        return fault;
    }

    if (!ram_.in_bounds(physical_address, size_bytes)) {
        return MemoryFault::AccessFault;
    }

    // Write through this HART's L1 cache.
    for (uint32_t i = 0; i < size_bytes; ++i) {
        const uint8_t byte =
            static_cast<uint8_t>((value >> (8 * i)) & 0xFFu);

        if (!cache_hierarchy_->write_byte_for_hart(
                hart_id,
                physical_address + i,
                byte)) {
            return MemoryFault::AccessFault;
        }
    }

    // Invalidate overlapping LR/SC reservations.
    if (atomic_memory_ != nullptr) {
        atomic_memory_->invalidate_reservations(
            static_cast<uint32_t>(physical_address),
            size_bytes
        );
    }

    return MemoryFault::None;
}
// Read 1, 2, or 4 bytes from physical RAM.
DataReadResult PhysicalMemorySeam::read_data(
    uint32_t address,
    uint32_t size_bytes) {

    DataReadResult result;

    // Validate the access size.
    if (size_bytes != 1 &&
        size_bytes != 2 &&
        size_bytes != 4) {
        result.fault = MemoryFault::AccessFault;
        return result;
    }

    // Check alignment and memory bounds.
    if ((address % size_bytes) != 0 ||
        !ram_.in_bounds(address, size_bytes)) {
        result.fault = MemoryFault::AccessFault;
        return result;
    }    // Use the shared mutex when one is provided.
    std::unique_lock<std::mutex> lock;

    if (memory_mutex_ != nullptr) {
        lock = std::unique_lock<std::mutex>(*memory_mutex_);
    }
    // Use the cache hierarchy when one is attached.
    if (cache_hierarchy_ != nullptr) {
        uint32_t value = 0;
        
        for (uint32_t i = 0; i < size_bytes; ++i) {
            uint8_t byte = 0;
            
            if (!cache_hierarchy_->read_byte_for_hart(
        0, address + i, byte)) {
                result.fault = MemoryFault::AccessFault;
                return result;
            }
            value |= static_cast<uint32_t>(byte) << (8 * i);
        }
        result.value = value;
        result.fault = MemoryFault::None;
        return result;
    }
    // Read the requested number of bytes.
    switch (size_bytes) {
        case 1:
            result.value = ram_.read_byte(address);
            break;

        case 2:
            result.value = ram_.read_halfword(address);
            break;

        case 4:
            result.value = ram_.read_word(address);
            break;
    }

    result.fault = MemoryFault::None;
    return result;
}
// Estimate additional cycles for a physical memory access.
// Do not perform the actual memory operation here.
uint32_t PhysicalMemorySeam::memory_access_delay(
    uint32_t hart_id,
    uint32_t address,
    uint32_t size_bytes,
    bool is_write
) {
    (void)is_write;

    // Preserve existing behavior when no cache is attached.
    if (cache_hierarchy_ == nullptr) {
        return 0;
    }

    // Invalid accesses are handled by the Memory stage.
    if ((size_bytes != 1 &&
         size_bytes != 2 &&
         size_bytes != 4) ||
        (address % size_bytes) != 0 ||
        !ram_.in_bounds(address, size_bytes)) {
        return 0;
    }
    // Protect the cache lookup with the shared memory mutex.
std::unique_lock<std::mutex> lock;

if (memory_mutex_ != nullptr) {
    lock = std::unique_lock<std::mutex>(*memory_mutex_);
}

// Calculate latency based on the deepest cache miss.
uint32_t delay = 0;

for (uint32_t i = 0; i < size_bytes; ++i) {
    const uint32_t byte_delay =
        cache_hierarchy_->hart_access_delay(
            hart_id, address + i
        );

    if (byte_delay > delay) {
        delay = byte_delay;
    }
}

return delay;
}
// Read data through the requesting HART's L1 cache.
DataReadResult PhysicalMemorySeam::read_data_for_hart(
    uint32_t hart_id,
    uint32_t address,
    uint32_t size_bytes
) {
    // Preserve existing behavior when no cache is attached.
    if (cache_hierarchy_ == nullptr) {
        return read_data(address, size_bytes);
    }

    DataReadResult result;

    // Validate access size, alignment, and physical bounds.
    if ((size_bytes != 1 &&
         size_bytes != 2 &&
         size_bytes != 4) ||
        (address % size_bytes) != 0 ||
        !ram_.in_bounds(address, size_bytes)) {

        result.fault = MemoryFault::AccessFault;
        return result;
    }

    // Protect the memory operation with the shared mutex.
    std::unique_lock<std::mutex> lock;

    if (memory_mutex_ != nullptr) {
        lock = std::unique_lock<std::mutex>(*memory_mutex_);
    }

    // Read bytes through this HART's L1 cache.
    result.value = 0;

    for (uint32_t i = 0; i < size_bytes; ++i) {
        uint8_t byte = 0;

        if (!cache_hierarchy_->read_byte_for_hart(
                hart_id, address + i, byte)) {

            result.fault = MemoryFault::AccessFault;
            return result;
        }

        result.value |=
            static_cast<uint32_t>(byte) << (8 * i);
    }

    result.fault = MemoryFault::None;
    return result;
}
// Write data through the requesting HART's L1 cache.
MemoryFault PhysicalMemorySeam::write_data_for_hart(
    uint32_t hart_id,
    uint32_t address,
    uint32_t size_bytes,
    uint32_t value
) {
    // Preserve existing behavior when no cache is attached.
    if (cache_hierarchy_ == nullptr) {
        return write_data(address, size_bytes, value);
    }

    // Validate access size, alignment, and physical bounds.
    if ((size_bytes != 1 &&
         size_bytes != 2 &&
         size_bytes != 4) ||
        (address % size_bytes) != 0 ||
        !ram_.in_bounds(address, size_bytes)) {

        return MemoryFault::AccessFault;
    }

    // Protect the write using the shared memory mutex.
    std::unique_lock<std::mutex> lock;

    if (memory_mutex_ != nullptr) {
        lock = std::unique_lock<std::mutex>(*memory_mutex_);
    }

    // Write each byte through the requesting HART's L1 cache.
    for (uint32_t i = 0; i < size_bytes; ++i) {
        const uint8_t byte =
            static_cast<uint8_t>((value >> (8 * i)) & 0xFFu);

        if (!cache_hierarchy_->write_byte_for_hart(
                hart_id, address + i, byte)) {

            return MemoryFault::AccessFault;
        }
    }

    // Invalidate overlapping LR/SC reservations.
    if (atomic_memory_ != nullptr) {
        atomic_memory_->invalidate_reservations(
            address,
            size_bytes
        );
    }

    return MemoryFault::None;
}
AtomicResult PhysicalMemorySeam::atomic_word(
    uint32_t address,
    AtomicOp operation,
    uint32_t value) {

    return atomic_word_for_hart(0, address, operation, value);
}

AtomicResult PhysicalMemorySeam::atomic_word_for_hart(
    uint32_t hart_id,
    uint32_t address,
    AtomicOp operation,
    uint32_t value) {

    AtomicResult result;

    // Atomic word operations require 4-byte alignment.
    if ((address & 0x3u) != 0 ||
        !ram_.in_bounds(address, 4)) {
        result.fault = MemoryFault::AccessFault;
        return result;
    }

    // Use the shared mutex when one is provided.
    std::unique_lock<std::mutex> lock;

    if (memory_mutex_ != nullptr) {
        lock = std::unique_lock<std::mutex>(*memory_mutex_);
    }
    // Read the original value through the cache when attached.
    if (cache_hierarchy_ != nullptr) {
        result.old_value = 0;
        
        for (uint32_t i = 0; i < 4; ++i) {
            uint8_t byte = 0;
            
            if (!cache_hierarchy_->read_byte_for_hart(
        hart_id, address + i, byte)) {
                result.fault = MemoryFault::AccessFault;
                return result;
            }
            
            result.old_value |=
            static_cast<uint32_t>(byte) << (8 * i);
        }
        } else {
            result.old_value = ram_.read_word(address);
    }

    // Calculate the replacement value.
    uint32_t new_value = calculate_atomic_value(
        operation,
        result.old_value,
        value
    );
    // Write the replacement through the cache when attached.
    // The shared mutex is already held.
    if (cache_hierarchy_ != nullptr) {
        for (uint32_t i = 0; i < 4; ++i) {
            const uint8_t byte =
            static_cast<uint8_t>((new_value >> (8 * i)) & 0xFFu);
            
            if (!cache_hierarchy_->write_byte_for_hart(
        hart_id, address + i, byte)) {
                result.fault = MemoryFault::AccessFault;
                return result;
            }
        }
    } else {
        ram_.write_word(address, new_value);
    }
    // Invalidate reservations overlapping this atomic write.
    // The shared mutex is already held.
    if (atomic_memory_ != nullptr) {
        atomic_memory_->invalidate_reservations(
            address,
            4
        );
    }

    result.fault = MemoryFault::None;
    return result;
}
LoadReservedResult PhysicalMemorySeam::load_reserved(
    Hart& hart,
    uint32_t address) {

    LoadReservedResult result;

    // LR.W requires a 4-byte aligned, valid address.
    if ((address & 0x3u) != 0 ||
        !ram_.in_bounds(address, 4)) {

        result.fault = MemoryFault::AccessFault;
        return result;
    }

    // Synchronize the load and reservation creation.
    std::unique_lock<std::mutex> lock;

    if (memory_mutex_ != nullptr) {
        lock = std::unique_lock<std::mutex>(*memory_mutex_);
    }

    // Read the reserved word through the cache when attached.
    if (cache_hierarchy_ != nullptr) {
        result.value = 0;
        
        for (uint32_t i = 0; i < 4; ++i) {
            uint8_t byte = 0;
            
            if (!cache_hierarchy_->read_byte_for_hart(
        hart.id, address + i, byte)) {
                result.fault = MemoryFault::AccessFault;
                return result;
            }
            result.value |=
            static_cast<uint32_t>(byte) << (8 * i);
        }
    } else {
        result.value = ram_.read_word(address);
    }

    hart.reservation_address = address;
    hart.reservation_valid = true;

    result.fault = MemoryFault::None;
    return result;
}
StoreConditionalResult PhysicalMemorySeam::store_conditional(
    Hart& hart,
    uint32_t address,
    uint32_t value) {

    StoreConditionalResult result;
    // Protect the entire SC.W operation, including fault handling.
    std::unique_lock<std::mutex> lock;
    
    if (memory_mutex_ != nullptr) {
        lock = std::unique_lock<std::mutex>(*memory_mutex_);
    }

    // SC.W requires a valid, 4-byte-aligned address.
    if ((address & 0x3u) != 0 ||
        !ram_.in_bounds(address, 4)) {

        hart.reservation_valid = false;
        result.fault = MemoryFault::AccessFault;
        return result;
    }

    const bool reservation_matches =
        hart.reservation_valid &&
        hart.reservation_address == address;

    // Every SC.W attempt clears its reservation.
    hart.reservation_valid = false;

    if (!reservation_matches) {
        result.success = false;
        return result;
    }
    // Successful SC.W writes through the cache when attached.
    // The shared mutex is already held.
    if (cache_hierarchy_ != nullptr) {
        for (uint32_t i = 0; i < 4; ++i) {
            const uint8_t byte =
            static_cast<uint8_t>((value >> (8 * i)) & 0xFFu);
            
            if (!cache_hierarchy_->write_byte_for_hart(
        hart.id, address + i, byte)) {
                result.fault = MemoryFault::AccessFault;
                return result;
            }
        }
    } else {
        ram_.write_word(address, value);
    }

    // Invalidate overlapping reservations in other HARTs.
    if (atomic_memory_ != nullptr) {
        atomic_memory_->invalidate_reservations(address, 4);
    }

    result.success = true;
    return result;
}
AtomicResult VirtualMemorySeam::atomic_word(
    uint32_t virtual_address,
    AtomicOp operation,
    uint32_t value) {

    return atomic_word_for_hart(
        0, virtual_address, operation, value
    );
}

AtomicResult VirtualMemorySeam::atomic_word_for_hart(
    uint32_t hart_id,
    uint32_t virtual_address,
    AtomicOp operation,
    uint32_t value) {

    AtomicResult result;

    // Atomic word operations require 4-byte alignment.
    if ((virtual_address & 0x3u) != 0) {
        result.fault = MemoryFault::AccessFault;
        return result;
    }
    // Protect address translation and the atomic operation together.
    std::unique_lock<std::mutex> lock;
    if (memory_mutex_ != nullptr) {
        lock = std::unique_lock<std::mutex>(*memory_mutex_);
    }
    // Translate the virtual address for an AMO.
    uint64_t physical_address = 0;
    mmu_.set_hart_id(hart_id);

    result.fault = mmu_.translate_data(
        virtual_address,
        satp_,
        MemoryAccessType::Amo,
        4,
        physical_address
    );

    if (result.fault != MemoryFault::None) {
        return result;
    }

    // Check physical RAM bounds.
    if (!ram_.in_bounds(physical_address, 4)) {
        result.fault = MemoryFault::AccessFault;
        return result;
    }
    // Read the old value through the cache when available.
    if (cache_hierarchy_ != nullptr) {
        result.old_value = 0;
        
        for (uint32_t i = 0; i < 4; ++i) {
            uint8_t byte = 0;
            
            if (!cache_hierarchy_->read_byte_for_hart(
        hart_id,
        physical_address + i,
        byte)) {
                    result.fault = MemoryFault::AccessFault;
                    return result;
                }
                
                result.old_value |=
                static_cast<uint32_t>(byte) << (8 * i);
        }
        
    } else {
        // Preserve existing behavior without a cache.
        result.old_value = ram_.read_word(physical_address);
    }

    // Calculate the replacement value.
    uint32_t new_value = calculate_atomic_value(
        operation,
        result.old_value,
        value
    );
    // Invalidate reservations overlapping the written address.
    if (atomic_memory_ != nullptr) {
        atomic_memory_->invalidate_reservations(
            static_cast<uint32_t>(physical_address),
            4
        );
    }

    // Write the updated value through the cache when available.
    if (cache_hierarchy_ != nullptr) {
        for (uint32_t i = 0; i < 4; ++i) {
            uint8_t byte =
            static_cast<uint8_t>(new_value >> (8 * i));
            if (!cache_hierarchy_->write_byte_for_hart(
                 hart_id,
        physical_address + i,
        byte)) {
                    result.fault = MemoryFault::AccessFault;
                    return result;
                }
            }
    } else {
        // Preserve the original RAM behavior.
        ram_.write_word(physical_address, new_value);
    }

    result.fault = MemoryFault::None;
    return result;
}
// LR.W - Load Reserved
LoadReservedResult VirtualMemorySeam::load_reserved(
    Hart& hart,
    uint32_t virtual_address) {

    LoadReservedResult result;

    // LR.W requires a 4-byte-aligned address.
    if ((virtual_address & 0x3u) != 0) {
        result.fault = MemoryFault::AccessFault;
        return result;
    }
    // Protect Sv32 translation, memory read, and reservation creation.
    std::unique_lock<std::mutex> lock;
    if (memory_mutex_ != nullptr) {
        lock = std::unique_lock<std::mutex>(*memory_mutex_);
    }

    uint64_t physical_address = 0;
    mmu_.set_hart_id(hart.id);

    // Translate using load permissions.
    result.fault = mmu_.translate_data(
        virtual_address,
        satp_,
        MemoryAccessType::Load,
        4,
        physical_address
    );

    if (result.fault != MemoryFault::None) {
        return result;
    }

    if (!ram_.in_bounds(physical_address, 4)) {
        result.fault = MemoryFault::AccessFault;
        return result;
    }

    // Read the reserved value through the cache when available.
    if (cache_hierarchy_ != nullptr) {
        result.value = 0;
        
        for (uint32_t i = 0; i < 4; ++i) {
            uint8_t byte = 0;
            
            if (!cache_hierarchy_->read_byte_for_hart(hart.id,physical_address + i,byte)) {
                    result.fault = MemoryFault::AccessFault;
                    return result;
                }
                result.value |=
                static_cast<uint32_t>(byte) << (8 * i);
        }
        } else {
            // Preserve the original RAM behavior.
            result.value = ram_.read_word(physical_address);
        }

    // Reservations track physical addresses.
    hart.reservation_address =
        static_cast<uint32_t>(physical_address);

    hart.reservation_valid = true;

    return result;
}

// SC.W - Store Conditional
StoreConditionalResult VirtualMemorySeam::store_conditional(
    Hart& hart,
    uint32_t virtual_address,
    uint32_t value) {

    StoreConditionalResult result;

    // Protect translation, reservation state, and memory writes.
    std::unique_lock<std::mutex> lock;

    if (memory_mutex_ != nullptr) {
        lock = std::unique_lock<std::mutex>(*memory_mutex_);
    }

    // SC.W clears the reservation on every attempt.
    const bool had_reservation = hart.reservation_valid;
    const uint32_t reserved_address = hart.reservation_address;

    hart.reservation_valid = false;

    // Require 4-byte alignment.
    if ((virtual_address & 0x3u) != 0) {
        result.fault = MemoryFault::AccessFault;
        return result;
    }

    uint64_t physical_address = 0;
    mmu_.set_hart_id(hart.id);


    // Translate using store permissions.
    result.fault = mmu_.translate_data(
        virtual_address,
        satp_,
        MemoryAccessType::Store,
        4,
        physical_address
    );

    if (result.fault != MemoryFault::None) {
        return result;
    }

    // Verify the physical address is valid.
    if (!ram_.in_bounds(physical_address, 4)) {
        result.fault = MemoryFault::AccessFault;
        return result;
    }

    // SC.W succeeds only with a matching physical reservation.
    if (!had_reservation ||
        reserved_address != physical_address) {

        result.success = false;
        return result;
    }
    // Successful SC.W updates memory through the cache.
    if (cache_hierarchy_ != nullptr) {
        for (uint32_t i = 0; i < 4; ++i) {
            uint8_t byte =
            static_cast<uint8_t>(value >> (8 * i));

        if (!cache_hierarchy_->write_byte_for_hart(
        hart.id,
        physical_address + i,
        byte)) {
                result.fault = MemoryFault::AccessFault;
                return result;
            }
        }
    } else {
        // Preserve the original RAM behavior.
        ram_.write_word(physical_address, value);
    }

    // Invalidate overlapping reservations while holding the lock.
    if (atomic_memory_ != nullptr) {
        atomic_memory_->invalidate_reservations(
            static_cast<uint32_t>(physical_address),
            4
        );
    }

    result.success = true;
    return result;
}