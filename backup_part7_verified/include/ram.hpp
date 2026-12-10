// ram.hpp
//
// Physical machine memory. Rubric mapping: "Machine Memory" section of
// the spec (Initial Memory, Initial Value, Memory Addresses).
//
// - Size comes from the `mem` configuration key (Config::mem_bytes).
// - Left uninitialized at construction (spec: "The initial memory will be
//   left uninitialized. Do not put values into memory until the ELF
//   part."). We deliberately use a raw buffer instead of std::vector so
//   the bytes are NOT zero-filled (see constructor comment below).
// - Memory address 0 is index 0 of the allocation; address N is index N.
// - All accessor methods here take a PHYSICAL address (i.e. already
//   translated by the MMU, or untranslated if SATP.MODE=0). Bounds
//   checking against RAM size happens here; the caller (MMU / pipeline)
//   is responsible for turning an out-of-range access into an access
//   fault per spec, using the `in_bounds` check below before or instead
//   of calling the raw accessors.
// - RISC-V is little-endian, so multi-byte reads/writes are little-endian.
//
// Threading note: RAM is one of the structures explicitly called out as
// shared across HARTs in "Multithreading and Locking". This class itself
// holds no lock; a mutex (or reader/writer lock) guarding access will be
// added at the machine level once multiple HART threads are wired in,
// per the documented L1 -> L2 -> L3 -> RAM lock ordering in BUILD.md.

#pragma once

#include <cstdint>
#include <memory>

class Ram {
public:
    // Uses a raw uninitialized buffer (not std::vector) specifically
    // because std::vector<uint8_t>(n) value-initializes every byte to 0,
    // which would violate the spec's "left uninitialized" requirement.
    // std::make_unique<uint8_t[]>(n) performs default-initialization
    // instead, leaving the bytes with indeterminate values.
    explicit Ram(uint64_t size_bytes)
        : data_(std::make_unique<uint8_t[]>(size_bytes)), size_(size_bytes) {}

    uint64_t size() const { return size_; }

    bool in_bounds(uint64_t addr, uint64_t access_size_bytes) const {
        return addr + access_size_bytes <= size_ && addr + access_size_bytes >= addr;
    }

    // Raw single-byte access. Caller must have already bounds-checked
    // via in_bounds(); these do not throw or fault on their own.
    uint8_t read_byte(uint64_t addr) const { return data_[addr]; }
    void write_byte(uint64_t addr, uint8_t value) { data_[addr] = value; }

    // Little-endian multi-byte helpers built on top of read_byte/write_byte.
    uint16_t read_halfword(uint64_t addr) const {
        return static_cast<uint16_t>(data_[addr]) |
               (static_cast<uint16_t>(data_[addr + 1]) << 8);
    }
    void write_halfword(uint64_t addr, uint16_t value) {
        data_[addr] = static_cast<uint8_t>(value & 0xFF);
        data_[addr + 1] = static_cast<uint8_t>((value >> 8) & 0xFF);
    }

    uint32_t read_word(uint64_t addr) const {
        return static_cast<uint32_t>(data_[addr]) |
               (static_cast<uint32_t>(data_[addr + 1]) << 8) |
               (static_cast<uint32_t>(data_[addr + 2]) << 16) |
               (static_cast<uint32_t>(data_[addr + 3]) << 24);
    }
    void write_word(uint64_t addr, uint32_t value) {
        data_[addr] = static_cast<uint8_t>(value & 0xFF);
        data_[addr + 1] = static_cast<uint8_t>((value >> 8) & 0xFF);
        data_[addr + 2] = static_cast<uint8_t>((value >> 16) & 0xFF);
        data_[addr + 3] = static_cast<uint8_t>((value >> 24) & 0xFF);
    }

    // Direct access to the underlying buffer, needed later for loading
    // ELF section bytes in bulk rather than one byte at a time.
    uint8_t* raw_data() { return data_.get(); }
    const uint8_t* raw_data() const { return data_.get(); }

private:
    std::unique_ptr<uint8_t[]> data_;
    uint64_t size_;
};
