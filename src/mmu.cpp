#include "mmu.hpp"
#include "memory_seam.hpp"
#include "cache_hierarchy.hpp"
#include <algorithm>
// Preserve the existing Fetch-stage interface.
MemoryFault Mmu::translate_instruction(
    uint32_t virtual_address,
    uint32_t satp,
    uint64_t& physical_address) const {

    return translate(
        virtual_address,
        satp,
        MemoryAccessType::Instruction,
        4,
        physical_address
    );
}

// Translate an address for LOAD, STORE, or AMO.
MemoryFault Mmu::translate_data(
    uint32_t virtual_address,
    uint32_t satp,
    MemoryAccessType access,
    uint32_t size_bytes,
    uint64_t& physical_address) const {

    if (access == MemoryAccessType::Instruction) {
        return MemoryFault::AccessFault;
    }

    return translate(
        virtual_address,
        satp,
        access,
        size_bytes,
        physical_address
    );
}

// Shared Sv32 address translation.
MemoryFault Mmu::translate(
    uint32_t virtual_address,
    uint32_t satp,
    MemoryAccessType access,
    uint32_t size_bytes,
    uint64_t& physical_address) const {

    if (size_bytes != 1 &&
        size_bytes != 2 &&
        size_bytes != 4) {
        return MemoryFault::AccessFault;
    }

    // Require naturally aligned memory accesses.
    if ((virtual_address % size_bytes) != 0) {
        return MemoryFault::AccessFault;
    }

    // SATP.MODE = 0: paging disabled.
    if ((satp & 0x80000000u) == 0) {
        physical_address = virtual_address;

        if (!ram_.in_bounds(physical_address, size_bytes)) {
            return MemoryFault::AccessFault;
        }

        return MemoryFault::None;
    }

    // Sv32 address components.
    constexpr uint32_t PAGE_OFFSET_MASK = 0xFFFu;
    constexpr uint32_t VPN_MASK = 0x3FFu;
    constexpr uint32_t PPN_MASK = 0x003FFFFFu;
    // Check the TLB before walking the page tables.
if (tlb_capacity_ > 0) {
    for (auto& entry : tlb_) {
        if (!entry.valid || entry.satp != satp) {
            continue;
        }

        // Match a cached 4 KiB page.
        if (entry.virtual_page != (virtual_address >> 12)) {
            continue;
        }

        // Recheck permissions for the current access.
        bool permitted = false;

        switch (access) {
            case MemoryAccessType::Instruction:
                permitted = entry.executable;
                break;

            case MemoryAccessType::Load:
                permitted = entry.readable;
                break;

            case MemoryAccessType::Store:
                permitted = entry.writable && entry.dirty;
                break;

            case MemoryAccessType::Amo:
                permitted = entry.readable &&
                            entry.writable &&
                            entry.dirty;
                break;
        }

        if (!permitted || !entry.accessed) {
            return MemoryFault::PageFault;
        }

        const uint64_t candidate =
            entry.physical_page |
            (virtual_address & PAGE_OFFSET_MASK);

        if (!ram_.in_bounds(candidate, size_bytes)) {
            return MemoryFault::AccessFault;
        }

        physical_address = candidate;
        entry.last_used_at = ++tlb_counter_;
        ++entry.hit_count;

        return MemoryFault::None;
    }
}

    const uint32_t vpn[2] = {
        (virtual_address >> 12) & VPN_MASK,
        (virtual_address >> 22) & VPN_MASK
    };

    // Root page table from SATP.PPN.
    uint64_t table_address =
        static_cast<uint64_t>(satp & PPN_MASK) << 12;

    // Walk level 1, then level 0.
    for (int level = 1; level >= 0; --level) {

        const uint64_t pte_address =
            table_address +
            static_cast<uint64_t>(vpn[level]) * 4;

        if (!ram_.in_bounds(pte_address, 4)) {
            return MemoryFault::AccessFault;
        }

        uint32_t pte = 0;

if (cache_hierarchy_ != nullptr) {
    // Read the physical page table entry through
    // the requesting HART's cache hierarchy.
    for (uint32_t i = 0; i < 4; ++i) {
        uint8_t byte = 0;

        if (!cache_hierarchy_->read_byte_for_hart(
                hart_id_,
                pte_address + i,
                byte)) {
            return MemoryFault::AccessFault;
        }

        pte |= static_cast<uint32_t>(byte) << (8u * i);
    }
} else {
    // Preserve direct RAM access when no cache is attached.
    pte = ram_.read_word(pte_address);
}

        const bool valid = (pte & 0x1u) != 0;
        const bool readable = (pte & 0x2u) != 0;
        const bool writable = (pte & 0x4u) != 0;
        const bool executable = (pte & 0x8u) != 0;

        // Invalid PTE or reserved W=1, R=0.
        if (!valid || (!readable && writable)) {
            return MemoryFault::PageFault;
        }

        // Leaf PTE.
        if (readable || executable) {

            // Check permissions for the access type.
            switch (access) {
                case MemoryAccessType::Instruction:
                    if (!executable) {
                        return MemoryFault::PageFault;
                    }
                    break;

                case MemoryAccessType::Load:
                    if (!readable) {
                        return MemoryFault::PageFault;
                    }
                    break;

                case MemoryAccessType::Store:
                    if (!writable) {
                        return MemoryFault::PageFault;
                    }
                    break;

                case MemoryAccessType::Amo:
                    if (!readable || !writable) {
                        return MemoryFault::PageFault;
                    }
                    break;
            }

            // Sv32 accessed and dirty bits.
            const bool accessed = (pte & 0x40u) != 0;
            const bool dirty = (pte & 0x80u) != 0;

            if (!accessed) {
                return MemoryFault::PageFault;
            }

            if ((access == MemoryAccessType::Store ||
                 access == MemoryAccessType::Amo) &&
                !dirty) {
                return MemoryFault::PageFault;
            }

            const uint32_t ppn =
                (pte >> 10) & PPN_MASK;

            if (level == 1) {

                // Superpage PPN[0] must be zero.
                if ((ppn & VPN_MASK) != 0) {
                    return MemoryFault::PageFault;
                }

                physical_address =
                    (static_cast<uint64_t>(ppn >> 10) << 22) |
                    (static_cast<uint64_t>(vpn[0]) << 12) |
                    (virtual_address & PAGE_OFFSET_MASK);

            } else {

                physical_address =
                    (static_cast<uint64_t>(ppn) << 12) |
                    (virtual_address & PAGE_OFFSET_MASK);
            }

            // Verify the complete access fits in RAM.
            if (!ram_.in_bounds(physical_address, size_bytes)) {
                return MemoryFault::AccessFault;
            }
            // Cache successful Sv32 translations.
if (tlb_capacity_ > 0) {
    TlbEntry entry;

    entry.virtual_page = virtual_address >> 12;
    entry.satp = satp;
    entry.physical_page = physical_address & ~uint64_t{0xFFF};

    entry.readable = readable;
    entry.writable = writable;
    entry.executable = executable;
    entry.accessed = accessed;
    entry.dirty = dirty;

    entry.valid = true;
    entry.inserted_at = ++tlb_counter_;
    entry.last_used_at = tlb_counter_;
    entry.hit_count = 1;

    if (tlb_.size() < tlb_capacity_) {
        tlb_.push_back(entry);
    } else {
        // Choose the oldest insertion for FIFO,
        // or least recently used entry for LRU.
        auto victim = std::min_element(
            tlb_.begin(),
            tlb_.end(),
            [this](const TlbEntry& a, const TlbEntry& b) {
    if (tlb_policy_ == EvictionPolicy::FIFO) {
        return a.inserted_at < b.inserted_at;
    }

    if (tlb_policy_ == EvictionPolicy::LFU) {
        if (a.hit_count != b.hit_count) {
            return a.hit_count < b.hit_count;
        }
        return a.last_used_at < b.last_used_at;
    }

    return a.last_used_at < b.last_used_at;
}
        );

        *victim = entry;
    }
}

            return MemoryFault::None;
        }

        // Non-leaf PTE at the last level is invalid.
        if (level == 0) {
            return MemoryFault::PageFault;
        }

        // Reserved non-leaf U, A, or D bits.
        if ((pte & 0xD0u) != 0) {
            return MemoryFault::PageFault;
        }

        table_address =
            static_cast<uint64_t>((pte >> 10) & PPN_MASK) << 12;
    }

    return MemoryFault::PageFault;
}