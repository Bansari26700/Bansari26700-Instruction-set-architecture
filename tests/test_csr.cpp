#include "writeback_stage.hpp"
#include "machine.hpp"
#include "fetch_stage.hpp"
#include "memory_seam.hpp"

#include <cassert>
#include <cstdint>
#include <iostream>

// Encode a RISC-V CSR instruction.
static uint32_t encode_csr(
    uint32_t csr,
    uint32_t funct3,
    uint32_t rd,
    uint32_t rs1
) {
    return (csr << 20) |
           (rs1 << 15) |
           (funct3 << 12) |
           (rd << 7) |
           0x73u;
}

// Send a CSR instruction directly to Writeback.
static void execute_csr(
    Hart& hart,
    Machine& machine,
    WritebackStage& writeback,
    uint32_t instruction
) {
    Instruction wb{};
    wb.valid = true;
    wb.inst = instruction;
    wb.pc = 0x100;

    hart.memory_writeback.current = wb;
    writeback.process(hart, machine);
}

int main() {
    Config config{};
    config.harts = 2;
    config.mem_bytes = 4096;
    config.mmu = OnOff::On;

    Machine machine(config);
    Hart& hart = machine.hart(0);
    WritebackStage writeback;

    constexpr uint32_t SATP = 0x180u;

    // Test 1: CSRRW
    {
        hart.csr.set_satp(10);
        hart.regs.write(6, 20);

        execute_csr(
            hart, machine, writeback,
            encode_csr(SATP, 1, 5, 6)
        );

        assert(hart.regs.read(5) == 10);
        assert(hart.csr.satp() == 20);
        assert(!hart.parked);

        std::cout << "CSRRW test passed!\n";
    }

    // Test 2: CSRRS
    {
        hart.csr.set_satp(0x0A);
        hart.regs.write(6, 0x05);

        execute_csr(
            hart, machine, writeback,
            encode_csr(SATP, 2, 5, 6)
        );

        assert(hart.regs.read(5) == 0x0A);
        assert(hart.csr.satp() == 0x0F);
        assert(!hart.parked);

        std::cout << "CSRRS test passed!\n";
    }

    // Test 3: CSRRC
    {
        hart.csr.set_satp(0x0F);
        hart.regs.write(6, 0x05);

        execute_csr(
            hart, machine, writeback,
            encode_csr(SATP, 3, 5, 6)
        );

        assert(hart.regs.read(5) == 0x0F);
        assert(hart.csr.satp() == 0x0A);
        assert(!hart.parked);

        std::cout << "CSRRC test passed!\n";
    }

    // Test 4: CSRRWI
    {
        hart.csr.set_satp(10);

        execute_csr(
            hart, machine, writeback,
            encode_csr(SATP, 5, 5, 21)
        );

        assert(hart.regs.read(5) == 10);
        assert(hart.csr.satp() == 21);
        assert(!hart.parked);

        std::cout << "CSRRWI test passed!\n";
    }

    // Test 5: CSRRSI
    {
        hart.csr.set_satp(0x0A);

        execute_csr(
            hart, machine, writeback,
            encode_csr(SATP, 6, 5, 5)
        );

        assert(hart.regs.read(5) == 0x0A);
        assert(hart.csr.satp() == 0x0F);
        assert(!hart.parked);

        std::cout << "CSRRSI test passed!\n";
    }

    // Test 6: CSRRCI
    {
        hart.csr.set_satp(0x0F);

        execute_csr(
            hart, machine, writeback,
            encode_csr(SATP, 7, 5, 5)
        );

        assert(hart.regs.read(5) == 0x0F);
        assert(hart.csr.satp() == 0x0A);
        assert(!hart.parked);

        std::cout << "CSRRCI test passed!\n";
    }
    // Test 7: Read the current HART ID.
{
    constexpr uint32_t MHARTID = 0xF14u;

    for (int i = 0; i < machine.hart_count(); ++i) {
        Hart& target = machine.hart(i);

        execute_csr(
            target, machine, writeback,
            encode_csr(MHARTID, 2, 5, 0)
        );

        assert(target.regs.read(5) ==
               static_cast<uint32_t>(i));

        assert(!target.parked);
    }

    std::cout << "MHARTID identification test passed!\n";
}
// Test 8: Reject writes to read-only CSRs.
{
    const uint32_t read_only_csrs[] = {
        0xF14u, // mhartid
        0xC00u, // cycle
        0xC80u, // cycleh
        0xC01u, // time
        0xC81u, // timeh
        0xC02u, // instret
        0xC82u  // instreth
    };

    for (uint32_t csr_num : read_only_csrs) {
        hart.unpark();
        hart.clear_pipeline();

        hart.regs.write(5, 123);
        hart.regs.write(6, 99);

        execute_csr(
            hart, machine, writeback,
            encode_csr(csr_num, 1, 5, 6)
        );

        assert(hart.parked);

        assert(hart.park_reason ==
               Hart::ParkReason::IllegalInstruction);

        // An illegal instruction must not modify rd.
        assert(hart.regs.read(5) == 123);
    }

    hart.unpark();
    hart.clear_pipeline();

    std::cout << "Read-only CSR protection test passed!\n";
}

// Test 9: Reject an unknown CSR.
{
    hart.regs.write(5, 123);

    execute_csr(
        hart, machine, writeback,
        encode_csr(0x999u, 2, 5, 0)
    );

    assert(hart.parked);

    assert(hart.park_reason ==
           Hart::ParkReason::IllegalInstruction);

    assert(hart.regs.read(5) == 123);

    hart.unpark();
    hart.clear_pipeline();

    std::cout << "Unknown CSR protection test passed!\n";
}

// Test 10: A nonzero rs1 containing zero still
// attempts a write to a read-only CSR.
{
    hart.regs.write(6, 0);

    execute_csr(
        hart, machine, writeback,
        encode_csr(0xF14u, 2, 5, 6)
    );

    assert(hart.parked);

    assert(hart.park_reason ==
           Hart::ParkReason::IllegalInstruction);

    hart.unpark();
    hart.clear_pipeline();

    std::cout << "CSR zero-source protection test passed!\n";
}
// Test 11: SATP must remain zero when MMU is disabled.
{
    Config disabled_config = config;
    disabled_config.mmu = OnOff::Off;

    Machine disabled_machine(disabled_config);
    Hart& disabled_hart = disabled_machine.hart(0);

    disabled_hart.regs.write(6, 0x80000001u);

    execute_csr(
        disabled_hart, disabled_machine, writeback,
        encode_csr(SATP, 1, 5, 6)
    );

    assert(disabled_hart.csr.satp() == 0);
    assert(disabled_hart.regs.read(5) == 0);
    assert(!disabled_hart.parked);

    std::cout << "MMU-disabled SATP test passed!\n";
}

// Test 12: START_HART must respect disabled MMU.
{
    Config disabled_config = config;
    disabled_config.mmu = OnOff::Off;

    Machine disabled_machine(disabled_config);
    Hart& target = disabled_machine.hart(1);

    target.park(Hart::ParkReason::Stopped);

    assert(disabled_machine.queue_hart_start(
        1, 0x80000001u, 0x200u, 42u
    ));

    disabled_machine.apply_pending_hart_starts();

    assert(target.csr.satp() == 0);
    assert(target.regs.pc() == 0x200u);
    assert(target.regs.read(13) == 42u);
    assert(!target.parked);

    std::cout << "MMU-disabled START_HART test passed!\n";
}
// Test 13: Changing SATP must flush the pipeline
// and restore the correct next PC.
{
    hart.unpark();
    hart.clear_pipeline();

    hart.csr.set_satp(0);
    hart.regs.set_pc(0x108u);
    hart.regs.write(6, 0x80000001u);

    // Simulate an instruction fetched using old SATP.
    hart.fetch_decode.current.valid = true;
    hart.fetch_decode.current.pc = 0x104u;
    hart.fetch_decode.current.inst = 0x00000013u;

    execute_csr(
        hart, machine, writeback,
        encode_csr(SATP, 1, 5, 6)
    );

    assert(hart.csr.satp() == 0x80000001u);
    assert(hart.regs.read(5) == 0);

    // Verify that stale instructions were discarded.
    assert(!hart.fetch_decode.current.valid);
    assert(!hart.decode_execute.current.valid);
    assert(!hart.execute_memory.current.valid);
    assert(!hart.memory_writeback.current.valid);

    // Resume immediately after the CSR instruction.
    assert(hart.regs.pc() == 0x104u);
    assert(!hart.parked);

    std::cout << "SATP pipeline synchronization test passed!\n";
}

// Test 14: CSR instructions must preserve x0.
{
    hart.clear_pipeline();
    hart.csr.set_satp(10);
    hart.regs.write(6, 20);

    execute_csr(
        hart, machine, writeback,
        encode_csr(SATP, 1, 0, 6)
    );

    assert(hart.csr.satp() == 20);
    assert(hart.regs.read(0) == 0);
    assert(!hart.parked);

    std::cout << "CSR hardwired x0 test passed!\n";
}
// Test 15: CSR counter initialization and increment.
{
    CsrFile counters(0);
    uint32_t value = 0;

    assert(counters.read(0xC00u, value));
    assert(value == 0);

    assert(counters.read(0xC02u, value));
    assert(value == 0);

    counters.tick_cycle();
    counters.tick_cycle();
    counters.tick_cycle();

    counters.retire_instruction();
    counters.retire_instruction();

    assert(counters.read(0xC00u, value));
    assert(value == 3);

    assert(counters.read(0xC02u, value));
    assert(value == 2);

    // High 32-bit halves should remain zero.
    assert(counters.read(0xC80u, value));
    assert(value == 0);

    assert(counters.read(0xC82u, value));
    assert(value == 0);

    std::cout << "CSR counter increment test passed!\n";
}

// Test 16: Stalled and parked HART counters.
{
    Ram ram(4096);
    ram.write_word(0x100u, 0x00000013u);
    ram.write_word(0x104u, 0x00000013u);

    Hart counter_hart(0);
    counter_hart.regs.set_pc(0x100u);

    FetchStage fetch(config);
    PhysicalMemorySeam memory(ram);

    // Successfully fetch one instruction.
    assert(fetch.fetch(counter_hart, memory) ==
           FetchResult::Success);

    uint32_t cycles = 0;
    uint32_t instructions = 0;

    assert(counter_hart.csr.read(0xC00u, cycles));
    assert(counter_hart.csr.read(0xC02u, instructions));

    assert(cycles == 1);
    assert(instructions == 1);

    // Stall the HART.
    counter_hart.load_use_stall = true;

    assert(fetch.fetch(counter_hart, memory) ==
           FetchResult::Success);

    assert(counter_hart.regs.pc() == 0x104u);

    assert(counter_hart.csr.read(0xC00u, cycles));
    assert(counter_hart.csr.read(0xC02u, instructions));

    assert(cycles == 1);
    assert(instructions == 1);

    // Park the HART.
    counter_hart.load_use_stall = false;
    counter_hart.park(Hart::ParkReason::Stopped);

    assert(fetch.fetch(counter_hart, memory) ==
           FetchResult::AccessFault);

    assert(counter_hart.csr.read(0xC00u, cycles));
    assert(counter_hart.csr.read(0xC02u, instructions));

    assert(cycles == 1);
    assert(instructions == 1);

    // Restart and fetch the next instruction.
    counter_hart.unpark();

    assert(fetch.fetch(counter_hart, memory) ==
           FetchResult::Success);

    assert(counter_hart.csr.read(0xC00u, cycles));
    assert(counter_hart.csr.read(0xC02u, instructions));

    assert(cycles == 2);
    assert(instructions == 2);

    std::cout << "Stalled and parked HART counter test passed!\n";
}
// Test 17: SFENCE.VMA pipeline synchronization.
{
    hart.unpark();
    hart.clear_pipeline();

    hart.csr.set_satp(0x80000001u);
    hart.regs.set_pc(0x108u);
    hart.regs.write(5, 123u);
    hart.regs.write(6, 456u);

    // Simulate a younger instruction.
    hart.fetch_decode.current.valid = true;
    hart.fetch_decode.current.pc = 0x104u;
    hart.fetch_decode.current.inst = 0x00000013u;

    // Execute SFENCE.VMA x0, x0.
    execute_csr(
        hart, machine, writeback,
        0x12000073u
    );

    // Verify pipeline synchronization.
    assert(!hart.fetch_decode.current.valid);
    assert(!hart.decode_execute.current.valid);
    assert(!hart.execute_memory.current.valid);
    assert(!hart.memory_writeback.current.valid);

    // Verify PC and register preservation.
    assert(hart.regs.pc() == 0x104u);
    assert(hart.regs.read(5) == 123u);
    assert(hart.regs.read(6) == 456u);
    assert(hart.regs.read(0) == 0u);
    assert(hart.csr.satp() == 0x80000001u);
    assert(!hart.parked);

    std::cout << "SFENCE.VMA writeback test passed!\n";
}
    std::cout << "\nAll CSR tests passed!\n";

    return 0;
}