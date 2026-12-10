// elf_loader.cpp
//
// Part II implementation. Field layout below mirrors Table 3 (ELF
// Header) and Table 4 (ELF Program Header) from the spec exactly,
// including the spec's own field names (e_bitsize, e_endian, e_filever,
// e_abiver, etc.) rather than the more familiar real-world ELF names, so
// this is easy to cross-reference against the assignment doc directly.

#include "elf_loader.hpp"

#include <cstring>
#include <fstream>
#include <vector>

namespace {

// --- ELF Header (Table 3): 52 bytes total -------------------------------
struct ElfHeader {
    uint8_t  e_ident[4];   // offset 0, size 4: 0x7F 'E' 'L' 'F'
    uint8_t  e_bitsize;    // offset 4, size 1: 0=none, 1=32-bit, 2=64-bit
    uint8_t  e_endian;     // offset 5, size 1: 0=none, 1=little, 2=big
    uint8_t  e_filever;    // offset 6, size 1: ignore
    uint8_t  e_osabi;      // offset 7, size 1: must be 0
    uint8_t  e_abiver;     // offset 8, size 1: ignore
    // offset 9, size 7: e_padding (nothing, aligns e_type to offset 16)
    uint16_t e_type;       // offset 16, size 2
    uint16_t e_machine;    // offset 18, size 2: 243 = RISC-V
    uint32_t e_version;    // offset 20, size 4: must be 1
    uint32_t e_entry;      // offset 24, size 4
    uint32_t e_phoff;      // offset 28, size 4
    uint32_t e_shoff;      // offset 32, size 4
    uint32_t e_flags;      // offset 36, size 4
    uint16_t e_ehsize;     // offset 40, size 2
    uint16_t e_phentsize;  // offset 42, size 2
    uint16_t e_phnum;      // offset 44, size 2
    uint16_t e_shentsize;  // offset 46, size 2
    uint16_t e_shnum;      // offset 48, size 2
    uint16_t e_shstrndx;   // offset 50, size 2
};
constexpr size_t kElfHeaderSize = 52;

// --- ELF Program Header (Table 4): 32 bytes each ------------------------
struct ProgramHeader {
    uint32_t p_type;    // offset 0
    uint32_t p_offset;  // offset 4
    uint32_t p_vaddr;   // offset 8
    uint32_t p_paddr;   // offset 12 (ignored)
    uint32_t p_filesz;  // offset 16
    uint32_t p_memsz;   // offset 20
    uint32_t p_flags;   // offset 24
    uint32_t p_align;   // offset 28
};
constexpr size_t kProgramHeaderSize = 32;

constexpr uint32_t kPtLoad = 1;

constexpr uint8_t  kBitsize32 = 1;
constexpr uint8_t  kEndianLittle = 1;
constexpr uint16_t kTypeExecutable = 2;
constexpr uint16_t kMachineRiscV = 243;

// Little-endian field readers, used since we can't just memcpy the
// struct directly on every platform (padding/alignment could differ),
// and to keep byte order explicit regardless of host endianness.
uint16_t read_u16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}
uint32_t read_u32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

ElfHeader parse_header(const uint8_t* buf) {
    ElfHeader h{};
    h.e_ident[0] = buf[0]; h.e_ident[1] = buf[1]; h.e_ident[2] = buf[2]; h.e_ident[3] = buf[3];
    h.e_bitsize  = buf[4];
    h.e_endian   = buf[5];
    h.e_filever  = buf[6];
    h.e_osabi    = buf[7];
    h.e_abiver   = buf[8];
    // bytes 9-15 are padding, deliberately skipped
    h.e_type       = read_u16(buf + 16);
    h.e_machine    = read_u16(buf + 18);
    h.e_version    = read_u32(buf + 20);
    h.e_entry      = read_u32(buf + 24);
    h.e_phoff      = read_u32(buf + 28);
    h.e_shoff      = read_u32(buf + 32);
    h.e_flags      = read_u32(buf + 36);
    h.e_ehsize     = read_u16(buf + 40);
    h.e_phentsize  = read_u16(buf + 42);
    h.e_phnum      = read_u16(buf + 44);
    h.e_shentsize  = read_u16(buf + 46);
    h.e_shnum      = read_u16(buf + 48);
    h.e_shstrndx   = read_u16(buf + 50);
    return h;
}

ProgramHeader parse_program_header(const uint8_t* buf) {
    ProgramHeader ph{};
    ph.p_type   = read_u32(buf + 0);
    ph.p_offset = read_u32(buf + 4);
    ph.p_vaddr  = read_u32(buf + 8);
    ph.p_paddr  = read_u32(buf + 12);
    ph.p_filesz = read_u32(buf + 16);
    ph.p_memsz  = read_u32(buf + 20);
    ph.p_flags  = read_u32(buf + 24);
    ph.p_align  = read_u32(buf + 28);
    return ph;
}

} // namespace

ElfLoadResult load_elf(const std::string& path, Ram& ram) {
    ElfLoadResult result;

    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) {
        result.error = "could not open ELF file: " + path;
        return result;
    }

    std::vector<uint8_t> buffer((std::istreambuf_iterator<char>(file)),
                                 std::istreambuf_iterator<char>());
    if (buffer.size() < kElfHeaderSize) {
        result.error = "file too small to contain a valid ELF header: " + path;
        return result;
    }

    ElfHeader header = parse_header(buffer.data());

    // --- Check Sequence, per spec, in the order listed -----------------

    // e_ident: verify it is actually an ELF file.
    if (header.e_ident[0] != 0x7F || header.e_ident[1] != 'E' ||
        header.e_ident[2] != 'L' || header.e_ident[3] != 'F') {
        result.error = "not an ELF file (bad e_ident magic): " + path;
        return result;
    }

    // e_type: must be an executable.
    if (header.e_type != kTypeExecutable) {
        result.error = "ELF file is not an executable (e_type != 2): " + path;
        return result;
    }

    // e_machine: must target RISC-V.
    if (header.e_machine != kMachineRiscV) {
        result.error = "ELF file does not target RISC-V (e_machine != 243): " + path;
        return result;
    }

    // e_bitsize: must be 32-bit.
    if (header.e_bitsize != kBitsize32) {
        result.error = "ELF file is not 32-bit (e_bitsize != 1): " + path;
        return result;
    }

    // Not explicitly listed in the "Check Sequence" but stated as a hard
    // requirement in Table 3's field descriptions, so validated too:
    // endianness must be little-endian (matches the VM/host).
    if (header.e_endian != kEndianLittle) {
        result.error = "ELF file is not little-endian (e_endian != 1): " + path;
        return result;
    }
    if (header.e_osabi != 0) {
    result.error = "ELF file has unsupported OS ABI (e_osabi != 0): " + path;
    return result;
    }
    
    if (header.e_version != 1) {
    result.error = "ELF file has invalid version (e_version != 1): " + path;
    return result;
    }
    if (header.e_phentsize != kProgramHeaderSize) {
    result.error = "ELF program header entry size must be 32 bytes";
    return result;
    }

    // --- Walk the program header table, loading PT_LOAD segments -------

    if (header.e_phnum == 0) {
        result.error = "ELF file has no program headers: " + path;
        return result;
    }

    uint64_t phtab_end = static_cast<uint64_t>(header.e_phoff) +
                          static_cast<uint64_t>(kProgramHeaderSize) * header.e_phnum;
    if (phtab_end > buffer.size()) {
        result.error = "program header table extends past end of file: " + path;
        return result;
    }

    for (uint16_t i = 0; i < header.e_phnum; ++i) {
        uint64_t ph_off = static_cast<uint64_t>(header.e_phoff) +
                            static_cast<uint64_t>(i) * kProgramHeaderSize;
        ProgramHeader ph = parse_program_header(buffer.data() + ph_off);

        if (ph.p_type != kPtLoad) {
            continue; // skip non-loadable segments
        }
        if (ph.p_filesz > ph.p_memsz) {
            result.error = "PT_LOAD segment #" + std::to_string(i) +
                           " has p_filesz greater than p_memsz";
    return result;
}

        if (!ram.in_bounds(ph.p_vaddr, ph.p_memsz)) {
            result.error = "PT_LOAD segment #" + std::to_string(i) +
                            " (vaddr=0x" + std::to_string(ph.p_vaddr) +
                            ", memsz=" + std::to_string(ph.p_memsz) +
                            ") does not fit in configured RAM (size=" +
                            std::to_string(ram.size()) + " bytes)";
            return result;
        }

        if (static_cast<uint64_t>(ph.p_offset) + ph.p_filesz > buffer.size()) {
            result.error = "PT_LOAD segment #" + std::to_string(i) +
                            " extends past end of file: " + path;
            return result;
        }

        // Copy exactly p_filesz bytes from the file — never p_memsz, per
        // spec's explicit warning about corrupting memory by reading
        // past the segment's on-disk data.
        for (uint32_t b = 0; b < ph.p_filesz; ++b) {
            ram.write_byte(ph.p_vaddr + b, buffer[ph.p_offset + b]);
        }

        // Zero-fill the remainder if p_memsz > p_filesz (this is how
        // .bss is created).
        for (uint32_t b = ph.p_filesz; b < ph.p_memsz; ++b) {
            ram.write_byte(ph.p_vaddr + b, 0);
        }
        // Track the highest ending address of loaded segments.
        uint32_t segment_end = ph.p_vaddr + ph.p_memsz;
        if (segment_end > result.loaded_end) {
            result.loaded_end = segment_end;
        }
        // Track the end of executable segments only.
        if ((ph.p_flags & 0x1u) != 0 &&
        segment_end > result.executable_end) {
            result.executable_end = segment_end;
        }
    }

    result.success = true;
    result.entry_point = header.e_entry;
    return result;
}
