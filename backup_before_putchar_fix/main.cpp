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
#include <thread>
#include <atomic>

#include "bits.hpp"
#include "config.hpp"
#include "csr.hpp"
#include "fetch_stage.hpp"
#include "memory_seam.hpp"
#include "elf_loader.hpp"
#include "hart.hpp"
#include "machine.hpp"
#include "ram.hpp"
#include "registers.hpp"
#include "decode_stage.hpp"
#include "execute_stage.hpp"
#include "memory_stage.hpp"
#include "atomic_memory.hpp"
#include "cache_hierarchy.hpp"
#include "writeback_stage.hpp"
#include "pipeline_clock.hpp"
#include "pipeline_worker.hpp"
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
    std::cerr << "== RISC-V VM Configuration ==\n";
    std::cerr << "input elf   : " << cfg.input_elf << "\n";
    std::cerr << "output      : " << cfg.output_file << "\n";
    std::cerr << "RV32M       : " << on_off_str(cfg.rv32m) << "\n";
    std::cerr << "RV32A       : " << on_off_str(cfg.rv32a) << "\n";
    std::cerr << "mem (bytes) : " << cfg.mem_bytes << "\n";
    std::cerr << "harts       : " << cfg.harts << "\n";
    std::cerr << "hz          : " << cfg.hz << "\n";
    std::cerr << "cache levels: " << cfg.cache_levels << "\n";
    std::cerr << "mmu         : " << on_off_str(cfg.mmu) << "\n";
    std::cerr << "tlb slots   : " << cfg.tlb_slots << " (" << eviction_str(cfg.tlb_eviction) << ")\n";
    std::cerr << "bp slots    : " << cfg.bp_slots << " (default=" << cfg.bp_default << ")\n";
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

    std::cerr << "All self-tests passed.\n";
}

} // namespace

int main(int argc, char** argv) {
    run_self_tests();

    Config cfg = parse_args(argc, argv);
    print_summary(cfg);

    Machine machine(cfg);
    CacheHierarchy cache_hierarchy(cfg, machine.ram());
    std::cerr << "Machine constructed with " << machine.hart_count() << " HART(s), "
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
    // Temporary multi-HART test: start every HART at the ELF entry point.
    // Start only HART 0.
// Other HARTs remain parked until start_hart is called.
machine.hart(0).regs.set_pc(elf_result.entry_point);

for (int i = 1; i < machine.hart_count(); ++i) {
    machine.hart(i).park(Hart::ParkReason::Stopped);
}
    std::cerr << "ELF entry point: 0x"
          << std::hex << elf_result.entry_point << "\n";
    std::cerr << "Executable end: 0x"
          << std::hex << elf_result.executable_end
          << std::dec << "\n";

    std::cerr << "Program counter should be set to 0x"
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
        std::cerr << "Wrote " << machine.ram().size() << " bytes to '" << cfg.output_file << "'.\n";
    }

    // Test the two-phase pipeline register.
    Hart pipeline_hart(2);

    // Initially, current contains a NOP.
    assert(pipeline_hart.fetch_decode.current.inst == 0x00000013);

    // Write a new instruction into next.
    pipeline_hart.fetch_decode.next.inst = 0x00500093;

    // Current should not change until commit.
    assert(pipeline_hart.fetch_decode.current.inst == 0x00000013);

    // Transfer next to current.
    pipeline_hart.fetch_decode.commit();

    assert(pipeline_hart.fetch_decode.current.inst == 0x00500093);

    // Insert a NOP bubble.
    pipeline_hart.fetch_decode.insert_bubble();
    pipeline_hart.fetch_decode.commit();

    assert(pipeline_hart.fetch_decode.current.inst == 0x00000013);

    std::cerr << "Pipeline register test passed!" << std::endl;
    // Create independent Fetch and Decode stages for every HART.
    std::vector<FetchStage> fetch_stages;
    std::vector<DecodeStage> decode_stages;
    
    fetch_stages.reserve(machine.hart_count());
    decode_stages.reserve(machine.hart_count());
    
    for (int i = 0; i < machine.hart_count(); ++i) {
        fetch_stages.emplace_back(cfg);
        decode_stages.emplace_back(cfg);
    }
    
    ExecuteStage execute_stage;
    MemoryStage memory_stage;
    WritebackStage writeback_stage;

    AtomicMemory atomic_memory(machine);
    
    
    PhysicalMemorySeam memory(
        machine.ram(),
        atomic_memory
    );
    memory.set_cache_hierarchy(cache_hierarchy);
    // Virtual-memory interface for Sv32 translation.
VirtualMemorySeam virtual_memory(
    machine.ram(),
    0,
    atomic_memory
);

// Configure TLB capacity.
virtual_memory.configure_tlb(
    cfg.tlb_slots,
    cfg.tlb_eviction
);

// Connect the cache hierarchy.
virtual_memory.set_cache_hierarchy(cache_hierarchy);
// Select the memory interface based on the MMU setting.
MemorySeam& active_memory =
    (cfg.mmu == OnOff::On)
        ? static_cast<MemorySeam&>(virtual_memory)
        : static_cast<MemorySeam&>(memory);
    const int max_cycles = 10000;
bool pipeline_finished = false;

// Track whether any HART requested machine termination.
bool machine_exit_requested = false;
int machine_exit_code = 0;
    // Track completion independently for every HART.
    std::vector<bool> hart_finished(
        machine.hart_count(),
        false
    );
    // Synchronize the main scheduler and Writeback worker.
PipelineClock pipeline_clock(2);
// Dedicated worker for the Memory stage.
PipelineWorker memory_worker;
PipelineWorker execute_worker;
PipelineWorker decode_worker;
PipelineWorker fetch_worker;

// Dedicated Writeback worker thread.
std::thread writeback_worker([&]() {
    while (true) {
    // Wait for the falling edge before register writes.
    pipeline_clock.wait_falling_edge();

    if (pipeline_clock.stop_requested()) {
        pipeline_clock.wait_rising_edge();
        break;
    }

        // Writeback runs in ascending HART ID order.
        for (int hart_id = 0;
             hart_id < machine.hart_count();
             ++hart_id) {

            Hart& hart = machine.hart(hart_id);

            if (hart.parked || hart_finished[hart_id]) {
                continue;
            }

            writeback_stage.process(hart, machine);

            // Handle a HART stopping itself.
            if (hart.parked) {
                hart.clear_pipeline();
                hart_finished[hart_id] = false;
                continue;
            }

            // EXIT terminates the entire machine.
            if (hart.exit_requested) {
                machine_exit_code = hart.exit_code;
                machine_exit_requested = true;

                hart.clear_pipeline();
                hart_finished[hart_id] = true;
                break;
            }
        }

       if (!machine_exit_requested) {

    // Reset completion status for dormant HARTs
    // so they can execute again after a restart.
    for (int hart_id = 0;
         hart_id < machine.hart_count();
         ++hart_id) {

        if (machine.hart(hart_id).parked) {
            hart_finished[hart_id] = false;
        }
    }

    // Activate queued HART start requests.
    machine.apply_pending_hart_starts();
}

        // Register updates and HART activation are complete.
        pipeline_clock.wait_rising_edge();
    }
});

// Release and join the Writeback worker on shutdown.
auto shutdown_writeback = [&]() {
    pipeline_clock.request_stop();
    pipeline_clock.wait_falling_edge();
    pipeline_clock.wait_rising_edge();
    writeback_worker.join();
};
// Ensure the worker is joined on every scope exit,
// including early returns caused by pipeline errors.
struct WritebackShutdownGuard {
    decltype(shutdown_writeback)& shutdown;

    ~WritebackShutdownGuard() {
        shutdown();
    }
};

WritebackShutdownGuard writeback_guard{shutdown_writeback};
    for (int cycle = 1; cycle <= max_cycles; ++cycle) {
        std::cerr << "\n===== Cycle " << cycle << " =====\n";
// Falling edge: perform register writeback and ECALL handling.
pipeline_clock.wait_falling_edge();

// Rising edge: writeback is complete.
// Decode and other pipeline stages can now execute safely.
pipeline_clock.wait_rising_edge();

// Do not execute younger instructions after machine exit.
if (machine_exit_requested) {
    pipeline_finished = true;
    break;
}
// Next rising edge: process the remaining pipeline stages.
        
        for (int hart_id = 0; hart_id < machine.hart_count(); ++hart_id) {
            if (machine.hart(hart_id).parked) {
                continue;
            }

            if (hart_finished[hart_id]) {
                continue;
            }
            
            // Get this HART's state and pipeline stages.
            Hart& current_hart = machine.hart(hart_id);
            FetchStage& current_fetch = fetch_stages[hart_id];
            DecodeStage& current_decode = decode_stages[hart_id];
            
            // Use them in the existing pipeline.
            Hart& hart = current_hart;
            FetchStage& fetch = current_fetch;
            DecodeStage& decode_stage = current_decode;
            // Keep the virtual-memory interface synchronized
// with the current HART's SATP register.
if (cfg.mmu == OnOff::On) {
    virtual_memory.set_satp(hart.csr.satp());
}
        
        std::cerr << "Executing HART "
              << current_hart.id
              << " at cycle "
              << cycle << "\n";
        
// Handle a pending multi-cycle memory operation.
if (hart.memory_stall) {
    if (hart.memory_stall_cycles > 0) {
        --hart.memory_stall_cycles;
    }

    // The memory operation is still waiting.
    if (hart.memory_stall_cycles > 0) {
        hart.memory_writeback.insert_bubble();
        hart.commit_pipeline();
        continue;
    }
    // The waiting period has finished.
    hart.memory_stall = false;

// The instruction waiting in Decode/Execute may have
// outdated operands because older instructions retired
// while the pipeline was frozen.
hart.memory_operands_need_refresh = true;
}

// The pending memory operation can now complete.
if (hart.memory_stall && hart.memory_stall_cycles == 0) {
    hart.memory_stall = false;
}
// Identify memory instructions entering the Memory stage.
const Instruction& memory_instruction =
    hart.execute_memory.current;

const uint32_t memory_opcode =
    memory_instruction.inst & 0x7Fu;

const bool is_memory_instruction =
    memory_instruction.valid &&
    (memory_opcode == 0x03u ||  // LOAD
     memory_opcode == 0x23u ||  // STORE
     memory_opcode == 0x2Fu);   // ATOMIC
// Check latency once for each memory instruction.
if (is_memory_instruction && !hart.memory_delay_completed) {

    // Determine the memory access size.
    const uint32_t funct3 =
        (memory_instruction.inst >> 12) & 0x7u;

    uint32_t size_bytes = 4;

    if (memory_opcode != 0x2Fu) {
        switch (funct3) {
            case 0x0:
            case 0x4:
                size_bytes = 1;
                break;
            case 0x1:
            case 0x5:
                size_bytes = 2;
                break;
            default:
                size_bytes = 4;
                break;
        }
    }

    const bool is_write =
        memory_opcode == 0x23u ||
        memory_opcode == 0x2Fu;

    const uint32_t delay =
        active_memory.memory_access_delay(
            hart.id,
            memory_instruction.result,
            size_bytes,
            is_write
        );

    // Remember that this instruction has been checked.
    hart.memory_delay_completed = true;

    if (delay > 0) {
        hart.memory_stall = true;
        hart.memory_stall_cycles = delay;
        std::cerr << "Memory stall: HART " << hart.id
          << ", cycle " << cycle
          << ", delay " << delay
          << ", address 0x" << std::hex
          << memory_instruction.result << std::dec
          << "\n";

        // Prevent the memory instruction from advancing.
        hart.memory_writeback.insert_bubble();
        hart.commit_pipeline();
        continue;
    }
}
// Stage 4: Memory
memory_worker.run([&]() {
    memory_stage.process(hart, active_memory);
});

hart.memory_delay_completed = false;
        // Remember whether this cycle is resuming after a memory stall.
const bool refresh_after_stall = hart.memory_operands_need_refresh;
        // Stage 3: Execute
ExecuteResult execute_result = ExecuteResult::Success;

execute_worker.run([&]() {
    execute_result = execute_stage.execute(hart, &fetch);
});

if (execute_result != ExecuteResult::Success) {
    std::cerr << "Execute failed\n";
    return 1;
}
        // The resumed Execute stage has consumed the refreshed operands.
        if (refresh_after_stall) {
            hart.memory_operands_need_refresh = false;
        }
        // Detect control-flow mispredictions in Execute.
const Instruction& executed = hart.execute_memory.next;

// Redirect only when the predicted next PC was incorrect.
const bool control_redirected =
    executed.valid &&
    executed.control_mispredicted;
    // Stage 2: Decode

// Check whether an older ECALL is still in the pipeline.
const bool ecall_in_execute =
    hart.decode_execute.current.valid &&
    hart.decode_execute.current.inst == 0x00000073u;

const bool ecall_in_memory =
    hart.execute_memory.current.valid &&
    hart.execute_memory.current.inst == 0x00000073u;

const bool ecall_pending =
    ecall_in_execute || ecall_in_memory;

if (control_redirected) {
    // Discard the younger instruction on the wrong path.
    hart.decode_execute.insert_bubble();
    hart.load_use_stall = false;

} else if (ecall_pending) {
    // Wait until ECALL completes Writeback before
    // decoding any younger instruction.
    hart.decode_execute.insert_bubble();

    // Freeze Fetch/Decode and prevent the PC from advancing.
    hart.load_use_stall = true;

    std::cerr << "ECALL stall detected in cycle "
              << cycle << "\n";

} else {
    DecodeResult decode_result = DecodeResult::Success;

decode_worker.run([&]() {
    decode_result = decode_stage.decode(hart);
});

if (decode_result != DecodeResult::Success) {
    std::cerr << "Decode failed\n";
    return 1;
}
}
        // Display a message whenever Decode detects a load-use hazard.
        if (hart.load_use_stall) {
            std::cerr << "Load-use stall detected in cycle "
            << cycle << "\n";
        }

        // Stage 1: Fetch instructions unless the pipeline is stalled.
        if (!hart.exit_requested &&
        hart.regs.pc() < elf_result.executable_end) {
            if (!hart.load_use_stall) {
                FetchResult fetch_result = FetchResult::Success;

fetch_worker.run([&]() {
    fetch_result = fetch.fetch(hart, active_memory);
});

if (fetch_result != FetchResult::Success) {
    std::cerr << "Fetch failed\n";
    return 1;
}
                std::cerr << "Fetch completed\n";
            } else {
                std::cerr << "Load-use stall: Fetch paused\n";
            }
        } else {
            // No more instructions to fetch.
            hart.fetch_decode.insert_bubble();
        }
        // Advance all pipeline registers together.
        hart.commit_pipeline();
        std::cerr << "Pipeline registers committed\n";
        // Stop when Fetch is finished and the pipeline is empty.
        bool fetch_finished =
        hart.exit_requested ||
        hart.regs.pc() >= elf_result.executable_end;
        
        bool pipeline_empty =
        !hart.fetch_decode.current.valid &&
        !hart.decode_execute.current.valid &&
        !hart.execute_memory.current.valid &&
        !hart.memory_writeback.current.valid;

        if (fetch_finished && pipeline_empty) {
            std::cerr << "HART " << hart_id
            << " finished at cycle "
            << cycle << "\n";
            
            hart_finished[hart_id] = true;
        }
        
        } // End of per-HART loop        
        // Check whether every scheduled HART has finished.
        // Check whether every active HART has finished.
// Parked HARTs do not prevent the machine from finishing.
bool all_harts_finished = true;

for (int i = 0; i < machine.hart_count(); ++i) {
    const Hart& h = machine.hart(i);

    if (!h.parked && !hart_finished[i]) {
        all_harts_finished = false;
        break;
    }
}

if (all_harts_finished) {
    pipeline_finished = true;
    break;
}
        } // End of outer cycle loop
        
        if (!pipeline_finished) {
            std::cerr << "Error: Pipeline did not finish within "
            << max_cycles << " cycles.\n";
            return 1;
        }

        for (int i = 0; i < machine.hart_count(); ++i) {
            Hart& h = machine.hart(i);
            
            std::cerr << "\nHART " << i << " final registers:\n";
            std::cerr << "x1 = " << h.regs.read(1) << "\n";
            std::cerr << "x3 = " << h.regs.read(3) << "\n";
            std::cerr << "x4 = " << h.regs.read(4) << "\n";
            std::cerr << "x5 (mhartid) = " << h.regs.read(5) << "\n";
            std::cerr << "x6 (address) = " << h.regs.read(6) << "\n";
            std::cerr << "x7 (value) = " << h.regs.read(7) << "\n";
        }

    return machine_exit_requested ? machine_exit_code : 0;

}
