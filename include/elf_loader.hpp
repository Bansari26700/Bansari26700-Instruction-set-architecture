// elf_loader.hpp
//
// Part II: Executable and Linkable Format (ELF)
//
// Reads a 32-bit little-endian RISC-V ELF executable and loads its
// PT_LOAD program segments into RAM, per the spec's exact reading
// sequence:
//
//   1. Validate e_ident (magic), e_type (must be executable), e_machine
//      (must be RISC-V = 243), e_bitsize (must be 32-bit = 1).
//   2. Seek to the program header table at e_phoff; there are e_phnum
//      headers, each 32 bytes.
//   3. For each program header with p_type == PT_LOAD (1): copy exactly
//      p_filesz bytes from the file (starting at p_offset) into RAM
//      starting at p_vaddr. If p_memsz > p_filesz, zero-fill the
//      remaining (p_memsz - p_filesz) bytes immediately after (this is
//      how .bss is created). Never copy p_memsz bytes from the file —
//      only p_filesz; the rest comes from zeroing, not the file.
//   4. Set the initial program counter to e_entry.
//
// Per the spec, this loader is submitted as its own standalone file
// (elf_loader.hpp/.cpp) — it does not depend on any other project file
// besides Ram, and defines its own ELF header/program-header structure
// layout rather than relying on a system <elf.h>, keeping it free of
// external dependencies.

#pragma once

#include <cstdint>
#include <string>

#include "ram.hpp"

struct ElfLoadResult {
    bool success = false;
    uint32_t entry_point = 0; // e_entry, valid only if success == true
    std::string error;        // human-readable reason, valid only if !success
};

// Loads `path` into `ram` per the PT_LOAD-segment algorithm described
// above. Returns success=false with a descriptive error for: file not
// found/unreadable, bad magic, wrong e_type (not executable), wrong
// e_machine (not RISC-V), wrong e_bitsize (not 32-bit), or any segment
// that doesn't fit within the configured RAM size.
ElfLoadResult load_elf(const std::string& path, Ram& ram);
