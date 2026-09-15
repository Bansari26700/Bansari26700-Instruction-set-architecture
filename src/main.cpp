// main.cpp
//
// Entry point. For now this just parses the configuration and prints a
// summary so the config system can be verified end-to-end. The actual
// machine (registers, RAM, pipeline, caches, MMU) gets wired in here as
// each subsequent part of the project is built.

#include <cassert>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <vector>

#include "bits.hpp"
#include "config.hpp"
#include "csr.hpp"
#include "elf_loader.hpp"
#include "hart.hpp"
#include "machine.hpp"
#include "ram.hpp"
#include "registers.hpp"

namespace {

// --- Synthetic ELF builder, used only by the self-test below -----------
// Hand-assembles a minimal valid 32-bit little-endian ELF file in memory
// (52-byte header + program header table + PT_LOAD segment bytes) so the
// loader can be exercised without needing an actual RISC-V toolchain
// available in this environment. Field layout mirrors Table 3 (ELF
// Header) and Table 4 (Program Header) from the Part II spec exactly.

void append_u16(std::vector<uint8_t>& buf, uint16_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}
void append_u32(std::vector<uint8_t>& buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
}

// Builds a synthetic ELF with exactly two PT_LOAD segments:
//   segment 0: `filesz` bytes of real data at `seg0_addr` (e.g. .text)
//   segment 1: `filesz` bytes of real data followed by (memsz - filesz)
//              zero-filled bytes at `seg1_addr` (models .data + .bss:
//              some real bytes, then a zero-filled tail)
std::vector<uint8_t> build_synthetic_elf(uint32_t seg0_addr, uint32_t seg1_addr,
                                          uint32_t seg1_memsz, uint32_t entry,
                                          uint16_t e_type = 2, uint16_t e_machine = 243,
                                          uint8_t e_bitsize = 1, uint8_t e_endian = 1) {
    std::vector<uint8_t> seg0_bytes = {0x13, 0x00, 0x00, 0x00, 0x13, 0x00, 0x00, 0x00}; // 2x NOP
    std::vector<uint8_t> seg1_bytes = {0xDD, 0xCC, 0xBB, 0xAA}; // 0xAABBCCDD, real portion

    constexpr uint32_t kHeaderSize = 52;
    constexpr uint32_t kPhEntSize = 32;
    constexpr uint32_t kPhNum = 2;

    uint32_t phoff = kHeaderSize;
    uint32_t seg0_offset = phoff + kPhEntSize * kPhNum;
    uint32_t seg1_offset = seg0_offset + static_cast<uint32_t>(seg0_bytes.size());

    std::vector<uint8_t> buf;

    // --- ELF Header (Table 3), 52 bytes --------------------------------
    buf.push_back(0x7F); buf.push_back('E'); buf.push_back('L'); buf.push_back('F'); // e_ident
    buf.push_back(e_bitsize); // e_bitsize
    buf.push_back(e_endian);  // e_endian
    buf.push_back(1);         // e_filever (ignored)
    buf.push_back(0);         // e_osabi (must be 0)
    buf.push_back(0);         // e_abiver (ignored)
    for (int i = 0; i < 7; ++i) buf.push_back(0); // e_padding, aligns e_type to offset 16

    append_u16(buf, e_type);      // e_type
    append_u16(buf, e_machine);   // e_machine
    append_u32(buf, 1);           // e_version
    append_u32(buf, entry);       // e_entry
    append_u32(buf, phoff);       // e_phoff
    append_u32(buf, 0);           // e_shoff (unused by this loader)
    append_u32(buf, 0);           // e_flags
    append_u16(buf, kHeaderSize); // e_ehsize
    append_u16(buf, static_cast<uint16_t>(kPhEntSize)); // e_phentsize
    append_u16(buf, static_cast<uint16_t>(kPhNum));     // e_phnum
    append_u16(buf, 0);           // e_shentsize
    append_u16(buf, 0);           // e_shnum
    append_u16(buf, 0);           // e_shstrndx

    // --- Program Header Table (Table 4), 32 bytes each -----------------
    constexpr uint32_t kPtLoad = 1;
    auto append_phdr = [&](uint32_t vaddr, uint32_t offset, uint32_t filesz, uint32_t memsz) {
        append_u32(buf, kPtLoad); // p_type
        append_u32(buf, offset);  // p_offset
        append_u32(buf, vaddr);   // p_vaddr
        append_u32(buf, vaddr);   // p_paddr (ignored by loader)
        append_u32(buf, filesz);  // p_filesz
        append_u32(buf, memsz);   // p_memsz
        append_u32(buf, 0);       // p_flags
        append_u32(buf, 4);       // p_align
    };
    append_phdr(seg0_addr, seg0_offset, static_cast<uint32_t>(seg0_bytes.size()),
                static_cast<uint32_t>(seg0_bytes.size())); // memsz == filesz, no zero-fill
    append_phdr(seg1_addr, seg1_offset, static_cast<uint32_t>(seg1_bytes.size()), seg1_memsz);

    // --- Segment bytes ---------------------------------------------------
    buf.insert(buf.end(), seg0_bytes.begin(), seg0_bytes.end());
    buf.insert(buf.end(), seg1_bytes.begin(), seg1_bytes.end());

    return buf;
}

} // namespace

namespace {

const char* on_off_str(OnOff v) { return v == OnOff::On ? "on" : "off"; }

const char* eviction_str(EvictionPolicy p) {
    switch (p) {
        case EvictionPolicy::FIFO: return "fifo";
        case EvictionPolicy::LRU: return "lru";
        case EvictionPolicy::LFU: return "lfu";
    }
    return "?";
}

void print_summary(const Config& cfg) {
    std::cout << "== RISC-V VM Configuration ==\n";
    std::cout << "input elf   : " << cfg.input_elf << "\n";
    std::cout << "output      : " << cfg.output_file << "\n";
    std::cout << "RV32M       : " << on_off_str(cfg.rv32m) << "\n";
    std::cout << "RV32A       : " << on_off_str(cfg.rv32a) << "\n";
    std::cout << "mem (bytes) : " << cfg.mem_bytes << "\n";
    std::cout << "harts       : " << cfg.harts << "\n";
    std::cout << "hz          : " << cfg.hz << "\n";
    std::cout << "cache levels: " << cfg.cache_levels << "\n";
    std::cout << "mmu         : " << on_off_str(cfg.mmu) << "\n";
    std::cout << "tlb slots   : " << cfg.tlb_slots << " (" << eviction_str(cfg.tlb_eviction) << ")\n";
    std::cout << "bp slots    : " << cfg.bp_slots << " (default=" << cfg.bp_default << ")\n";
}

// Self-tests for the register file, RAM, and sign-extension pieces built
// so far. These aren't a real test framework yet, just cheap sanity
// checks run at startup so regressions are caught immediately. A proper
// test setup can replace this later.
void run_self_tests() {
    // --- Register file -------------------------------------------------
    RegisterFile rf;
    assert(rf.read(0) == 0 && "x0 must read as 0 before any write");
    rf.write(0, 0xDEADBEEF);
    assert(rf.read(0) == 0 && "writes to x0 must be discarded");

    // Per TA clarification: x0, satp, mhartid are explicitly initialized;
    // x2 (SP) is deliberately left uninitialized; everything else zeroed.
    assert(rf.read(1) == 0 && "x1 should be zero-initialized");
    assert(rf.read(3) == 0 && "x3 should be zero-initialized");
    assert(rf.read(31) == 0 && "x31 should be zero-initialized");
    // x2 (SP) is intentionally NOT checked for a specific value here —
    // its whole point is that it's indeterminate. We only verify it's
    // still independently writable/readable like a normal register.
    rf.write(RegisterFile::kStackPointerIndex, 0xABCD1234);
    assert(rf.read(RegisterFile::kStackPointerIndex) == 0xABCD1234 &&
           "x2 (SP) must still behave as a normal read/write register");

    rf.write(5, 42);
    assert(rf.read(5) == 42 && "normal register write/read round-trip");

    assert(rf.pc() == 0 && "PC starts at 0 before ELF entry point is set");
    rf.set_pc(0x1000);
    assert(rf.pc() == 0x1000);
    rf.advance_pc();
    assert(rf.pc() == 0x1004 && "PC advances by 4 (one instruction word)");

    // --- RAM -------------------------------------------------------------
    Ram ram(1024);
    assert(ram.size() == 1024);
    assert(ram.in_bounds(0, 4));
    assert(ram.in_bounds(1020, 4));
    assert(!ram.in_bounds(1021, 4) && "access straddling the end is out of bounds");
    assert(!ram.in_bounds(1024, 1) && "one past the end is out of bounds");

    ram.write_word(100, 0x11223344);
    assert(ram.read_word(100) == 0x11223344 && "word round-trip");
    assert(ram.read_byte(100) == 0x44 && "little-endian: low byte first");
    assert(ram.read_byte(103) == 0x11 && "little-endian: high byte last");

    ram.write_halfword(200, 0xABCD);
    assert(ram.read_halfword(200) == 0xABCD && "halfword round-trip");

    // --- Sign extension --------------------------------------------------
    // I-type immediate: sign bit at index 11. 0x800 = bit 11 set -> negative.
    assert(sign_extend(0x800, 11) == static_cast<int32_t>(0xFFFFF800));
    // Same width, sign bit clear -> stays positive/unchanged.
    assert(sign_extend(0x7FF, 11) == 0x7FF);
    // 16-bit short: sign bit at index 15.
    assert(sign_extend(0x8000, 15) == static_cast<int32_t>(0xFFFF8000));
    assert(sign_extend(0x7FFF, 15) == 0x7FFF);
    // Full 32-bit value: sign bit at index 31 (no-op case, should pass
    // through unchanged either way).
    assert(sign_extend(0xFFFFFFFFu, 31) == static_cast<int32_t>(0xFFFFFFFFu));

    // extract_bits sanity check, used by the future instruction decoder.
    assert(extract_bits(0b11010110, 7, 4) == 0b1101);
    assert(extract_bits(0xFFFFFFFFu, 31, 0) == 0xFFFFFFFFu);

    // --- CSRs --------------------------------------------------------------
    CsrFile csr(3); // HART id 3, e.g. the 4th HART in a 4-HART machine

    uint32_t val = 0;
    assert(csr.read(0xF14, val) && val == 3 && "mhartid reads back the HART id");

    // mhartid is READ-ONLY per TA clarification (Discord, 9/4/26) — the
    // write-up's table originally said RW, but this was corrected.
    assert(!csr.write(0xF14, 7) && "mhartid write must fail (read-only)");
    assert(csr.read(0xF14, val) && val == 3 && "mhartid must be unchanged after a rejected write");

    // satp starts cleared to 0, is RW.
    assert(csr.read(0x180, val) && val == 0 && "satp starts cleared to 0");
    assert(csr.write(0x180, 0x80000000));
    assert(csr.read(0x180, val) && val == 0x80000000);
    assert(csr.satp() == 0x80000000);

    // cycle/instret start at 0 and only move via tick_cycle()/retire_instruction().
    assert(csr.read(0xC00, val) && val == 0 && "cycle low starts at 0");
    assert(csr.read(0xC80, val) && val == 0 && "cycle high starts at 0");
    csr.tick_cycle();
    csr.tick_cycle();
    csr.tick_cycle();
    assert(csr.read(0xC00, val) && val == 3 && "cycle low reflects 3 ticks");

    assert(csr.read(0xC02, val) && val == 0 && "instret low starts at 0");
    csr.retire_instruction();
    assert(csr.read(0xC02, val) && val == 1 && "instret low reflects 1 retirement");

    // time/timeh are real UNIX time; just sanity-check it's plausibly
    // "now" (after 2020-01-01) rather than asserting an exact value.
    uint32_t time_low = 0, time_high = 0;
    assert(csr.read(0xC01, time_low));
    assert(csr.read(0xC81, time_high));
    uint64_t now = (static_cast<uint64_t>(time_high) << 32) | time_low;
    assert(now > 1577836800ull && "time CSR should read a plausible UNIX timestamp");

    // Read-only CSRs must reject writes (illegal instruction / park HART,
    // handled by the caller when write() returns false).
    assert(!csr.write(0xC00, 123) && "writing cycle (RO) must fail");
    assert(!csr.write(0xC80, 123) && "writing cycleh (RO) must fail");
    assert(!csr.write(0xC01, 123) && "writing time (RO) must fail");
    assert(!csr.write(0xC81, 123) && "writing timeh (RO) must fail");
    assert(!csr.write(0xC02, 123) && "writing instret (RO) must fail");
    assert(!csr.write(0xC82, 123) && "writing instreth (RO) must fail");

    // Unrecognized CSR numbers must fail on both read and write.
    assert(!csr.read(0x999, val) && "unknown CSR read must fail");
    assert(!csr.write(0x999, val) && "unknown CSR write must fail");

    // --- ELF loader (Part II: program-header / PT_LOAD based) ----------
    {
        auto write_temp_elf = [](const std::string& path, const std::vector<uint8_t>& bytes) {
            std::ofstream out(path, std::ios::binary);
            out.write(reinterpret_cast<const char*>(bytes.data()),
                       static_cast<std::streamsize>(bytes.size()));
        };

        const uint32_t seg0_addr   = 0x1000; // models .text: exact-size PT_LOAD segment
        const uint32_t seg1_addr   = 0x2000; // models .data+.bss: partial-fill PT_LOAD segment
        const uint32_t seg1_memsz  = 16;     // bigger than the 4 real bytes -> 12 bytes zero-filled
        const uint32_t entry       = 0x1000;
        const std::string tmp_path = "/tmp/riscv_vm_self_test.elf";

        // --- Happy path: valid ELF loads correctly --------------------
        {
            std::vector<uint8_t> elf_bytes =
                build_synthetic_elf(seg0_addr, seg1_addr, seg1_memsz, entry);
            write_temp_elf(tmp_path, elf_bytes);

            Ram elf_ram(0x4000);
            // Poison the zero-fill destination range first, so the test
            // actually proves the loader zero-fills it rather than it
            // happening to already be 0 from RAM's uninitialized state.
            for (uint32_t i = 0; i < seg1_memsz; ++i) {
                elf_ram.write_byte(seg1_addr + i, 0xFF);
            }

            ElfLoadResult load_result = load_elf(tmp_path, elf_ram);
            assert(load_result.success && "valid synthetic ELF should load successfully");
            assert(load_result.entry_point == entry && "e_entry should be read correctly");

            // Segment 0 (.text-like): two NOP instructions, little-endian.
            assert(elf_ram.read_word(seg0_addr) == 0x00000013u);
            assert(elf_ram.read_word(seg0_addr + 4) == 0x00000013u);

            // Segment 1: first 4 bytes are real file data (0xAABBCCDD LE)...
            assert(elf_ram.read_word(seg1_addr) == 0xAABBCCDDu);
            // ...and the remaining (memsz - filesz) = 12 bytes must be
            // zero-filled by the loader (this is how .bss is created),
            // not left as our 0xFF poison.
            for (uint32_t i = 4; i < seg1_memsz; ++i) {
                assert(elf_ram.read_byte(seg1_addr + i) == 0 &&
                       "bytes beyond p_filesz up to p_memsz must be zero-filled");
            }

            std::remove(tmp_path.c_str());
        }

        // --- Missing file fails cleanly ---------------------------------
        {
            Ram elf_ram(0x4000);
            ElfLoadResult missing = load_elf("/tmp/this_file_does_not_exist.elf", elf_ram);
            assert(!missing.success && !missing.error.empty());
        }

        // --- Validation: wrong e_type (not executable) must be rejected --
        {
            std::vector<uint8_t> bad = build_synthetic_elf(
                seg0_addr, seg1_addr, seg1_memsz, entry, /*e_type=*/1 /* relocatable */);
            write_temp_elf(tmp_path, bad);
            Ram elf_ram(0x4000);
            ElfLoadResult r = load_elf(tmp_path, elf_ram);
            assert(!r.success && "non-executable e_type must be rejected");
            std::remove(tmp_path.c_str());
        }

        // --- Validation: wrong e_machine (not RISC-V) must be rejected ---
        {
            std::vector<uint8_t> bad = build_synthetic_elf(
                seg0_addr, seg1_addr, seg1_memsz, entry, 2, /*e_machine=*/0x3E /* x86-64 */);
            write_temp_elf(tmp_path, bad);
            Ram elf_ram(0x4000);
            ElfLoadResult r = load_elf(tmp_path, elf_ram);
            assert(!r.success && "wrong e_machine must be rejected");
            std::remove(tmp_path.c_str());
        }

        // --- Validation: wrong e_bitsize (not 32-bit) must be rejected ---
        {
            std::vector<uint8_t> bad = build_synthetic_elf(
                seg0_addr, seg1_addr, seg1_memsz, entry, 2, 243, /*e_bitsize=*/2 /* 64-bit */);
            write_temp_elf(tmp_path, bad);
            Ram elf_ram(0x4000);
            ElfLoadResult r = load_elf(tmp_path, elf_ram);
            assert(!r.success && "non-32-bit e_bitsize must be rejected");
            std::remove(tmp_path.c_str());
        }

        // --- Validation: bad magic must be rejected -----------------------
        {
            std::vector<uint8_t> bad = build_synthetic_elf(seg0_addr, seg1_addr, seg1_memsz, entry);
            bad[0] = 0x00; // corrupt the magic number
            write_temp_elf(tmp_path, bad);
            Ram elf_ram(0x4000);
            ElfLoadResult r = load_elf(tmp_path, elf_ram);
            assert(!r.success && "bad e_ident magic must be rejected");
            std::remove(tmp_path.c_str());
        }
    }

    // --- Machine: per-HART wiring ---------------------------------------
    // Proves that N HARTs (per cfg.harts) actually get independent
    // register files and CSR files, not just that the classes work in
    // isolation. Uses a small standalone Config here rather than one
    // parsed from argv, since this runs before parse_args() in main().
    {
        Config cfg;
        cfg.mem_bytes = 4096;
        cfg.harts = 4;

        Machine machine(cfg);
        assert(machine.hart_count() == 4 && "Machine should create exactly cfg.harts HARTs");

        // mhartid must be numbered 0 to num_harts - 1, per spec.
        uint32_t mhartid_val = 0;
        for (int i = 0; i < machine.hart_count(); ++i) {
            assert(machine.hart(i).csr.read(0xF14, mhartid_val));
            assert(mhartid_val == static_cast<uint32_t>(i) &&
                   "mhartid should match this HART's index");
            assert(machine.hart(i).id == static_cast<uint32_t>(i));
        }

        // Writing to HART 0's register file must NOT affect HART 1's —
        // they need to be genuinely independent objects, not shared
        // state or copies of the same underlying array.
        machine.hart(0).regs.write(5, 111);
        machine.hart(1).regs.write(5, 222);
        assert(machine.hart(0).regs.read(5) == 111);
        assert(machine.hart(1).regs.read(5) == 222);
        assert(machine.hart(0).regs.read(5) != machine.hart(1).regs.read(5));

        // Same independence check for CSRs (satp is RW, convenient to test).
        machine.hart(0).csr.write(0x180, 0xAAAA0000);
        machine.hart(1).csr.write(0x180, 0xBBBB0000);
        assert(machine.hart(0).csr.satp() == 0xAAAA0000);
        assert(machine.hart(1).csr.satp() == 0xBBBB0000);

        // All HARTs share the same single RAM instance (RAM is global,
        // not per-HART, per spec).
        machine.ram().write_word(0, 0xCAFEBABE);
        assert(machine.ram().read_word(0) == 0xCAFEBABE);
        assert(machine.ram().size() == cfg.mem_bytes);
    }

    std::cout << "All self-tests passed.\n";
}

} // namespace

int main(int argc, char** argv) {
    run_self_tests();

    Config cfg = parse_args(argc, argv);
    print_summary(cfg);

    Machine machine(cfg);
    std::cout << "Machine constructed with " << machine.hart_count() << " HART(s), "
              << machine.ram().size() << " bytes of RAM.\n";

    // Load the ELF file into RAM (Part II). This mirrors the "viewelf"
    // testing workflow described in the spec: report which segments
    // loaded and the resulting entry point, so the output can be
    // eyeballed/diffed against the professor's own tool's output.
    ElfLoadResult elf_result = load_elf(cfg.input_elf, machine.ram());
    if (!elf_result.success) {
        std::cerr << "fatal error: " << elf_result.error << "\n";
        return 1;
    }

    // Per spec: "the entry point address (e_entry in the ELF header)
    // needs to be set in the program counter register." Set it on HART 0
    // for now (multi-HART entry semantics come later with the pipeline).
    machine.hart(0).regs.set_pc(elf_result.entry_point);

    std::cout << "Program counter should be set to 0x"
              << std::hex << std::setw(8) << std::setfill('0')
              << elf_result.entry_point << std::dec << ".\n";

    // -o support: dump the entire RAM contents to a flat binary file so
    // it can be diffed against the professor's own memdump.bin output,
    // per the spec's recommended testing approach ("store the memory
    // back into a binary file... check the difference between the
    // memory dump and the flat binary"). "-" (the default) means don't
    // dump anything.
    if (cfg.output_file != "-") {
        std::ofstream out(cfg.output_file, std::ios::binary);
        if (!out.is_open()) {
            std::cerr << "fatal error: could not open output file: " << cfg.output_file << "\n";
            return 1;
        }
        out.write(reinterpret_cast<const char*>(machine.ram().raw_data()),
                   static_cast<std::streamsize>(machine.ram().size()));
        std::cout << "Wrote " << machine.ram().size() << " bytes to '" << cfg.output_file << "'.\n";
    }

    // TODO: start pipeline threads.
    return 0;
}
